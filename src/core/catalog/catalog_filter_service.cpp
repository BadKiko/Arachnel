#include "catalog_filter_service.h"

#include "catalog_genre_normalize.h"
#include "crash_log.h"
#include "install_kind.h"

#include <QCoreApplication>
#include <QDate>
#include <QElapsedTimer>
#include <QHash>
#include <QPointer>
#include <QReadLocker>
#include <QThreadPool>
#include <QTimer>
#include <QWriteLocker>
#include <QtConcurrent>
#include <QThread>

#include <algorithm>
#include <limits>
#include <numeric>

namespace arachnel::core {

CatalogFilterService::CatalogFilterService(CatalogModel* model, QObject* parent)
    : QObject(parent)
    , m_model(model)
    , m_soa(std::make_shared<const FilterSoA>())
    , m_filterGeneration(std::make_shared<std::atomic<quint64>>(0))
{
    m_refilterTimer = new QTimer(this);
    m_refilterTimer->setSingleShot(true);
    m_refilterTimer->setInterval(120);
    connect(m_refilterTimer, &QTimer::timeout, this, [this]() { applyFilter(m_activeQuery); });
}

CatalogFilterService::~CatalogFilterService()
{
    if (m_filterGeneration)
        ++(*m_filterGeneration);
}

int CatalogFilterService::normalizePlayModeFilter(int filter)
{
    if (filter <= 0)
        return 0;
    if (filter == 1)
        return 1;
    return 2;
}

quint32 CatalogFilterService::genreBitForFilter(const QString& genre) const
{
    const QString trimmed = genre.trimmed();
    if (trimmed.isEmpty())
        return 0;
    quint32 bit = curatedGenreBit(trimmed);
    if (bit)
        return bit;
    return curatedGenreBit(canonicalizeGenreToken(trimmed));
}

quint8 CatalogFilterService::internSourceSlot(QStringList& sourceIdsBySlot, const QString& sourceId)
{
    for (int i = 0; i < sourceIdsBySlot.size(); ++i) {
        if (sourceIdsBySlot.at(i) == sourceId)
            return static_cast<quint8>(i);
    }
    if (sourceIdsBySlot.size() >= 32)
        return 31;
    sourceIdsBySlot.append(sourceId);
    return static_cast<quint8>(sourceIdsBySlot.size() - 1);
}

void CatalogFilterService::refreshAvailableGenres()
{
    const quint32 bits = m_soa ? m_soa->presentGenreBits : 0;
    QStringList genres = curatedGenreKeysFromBits(bits);
    const QString current = m_genreFilter.trimmed();
    if (!current.isEmpty() && !genres.contains(current))
        genres.prepend(current);
    if (genres == m_availableGenres)
        return;
    m_availableGenres = std::move(genres);
    emit availableGenresChanged();
}

bool CatalogFilterService::rowMatches(const CatalogFilterRow& row, const FilterSnapshot& snap)
{
    if ((row.flags & kFilterFlagGame) == 0)
        return false;

    if (snap.checkSource && (snap.sourceMask & (quint32(1) << row.sourceSlot)) == 0)
        return false;

    if (snap.typeFilter >= 0) {
        const int kind = static_cast<int>(row.installKind);
        if (snap.typeFilter == 2) {
            if (kind != static_cast<int>(InstallKind::BundledFix)
                && kind != static_cast<int>(InstallKind::FixDownload))
                return false;
        } else if (kind != snap.typeFilter) {
            return false;
        }
    }

    if (snap.sizeFilter > 0 && row.sizeBytes > 0) {
        constexpr qint64 kGb = 1024LL * 1024 * 1024;
        switch (snap.sizeFilter) {
        case 1:
            if (row.sizeBytes >= kGb)
                return false;
            break;
        case 2:
            if (row.sizeBytes < kGb || row.sizeBytes >= 5 * kGb)
                return false;
            break;
        case 3:
            if (row.sizeBytes < 5 * kGb || row.sizeBytes >= 20 * kGb)
                return false;
            break;
        case 4:
            if (row.sizeBytes < 20 * kGb)
                return false;
            break;
        default:
            break;
        }
    }

    if (snap.recencyFilter > 0) {
        if (row.uploadDay <= 0 || row.uploadDay < snap.cutoffDay)
            return false;
    }

    if (snap.hasAddonsFilter && (row.flags & kFilterFlagHasAddons) == 0)
        return false;

    if (snap.hideAdult && (row.flags & kFilterFlagAdult) != 0)
        return false;

    if (snap.genreBit && (row.genreBits & snap.genreBit) == 0)
        return false;

    if (snap.playModeFilter == 1) {
        if ((row.playModeMask & kPlayModeSingle) == 0 && row.playModeMask != 0)
            return false;
    } else if (snap.playModeFilter == 2) {
        if ((row.playModeMask & kPlayModeTogether) == 0)
            return false;
    }

    return true;
}

namespace {

// No row cap: the catalog GridView is virtualized, so only the delegates on screen exist.
// The old caps (8192 browse / 4096 search) hid ~94% of a 125k catalog behind "Found: 8192".
// Huge replacements still go through CatalogModel's bulk path (view unbound while swapping).
constexpr int kMaxVisibleBrowse = std::numeric_limits<int>::max();
constexpr int kMaxVisibleSearch = std::numeric_limits<int>::max();

} // namespace

CatalogFilterService::FilterSoA CatalogFilterService::buildFilterSoA(
    const QVector<CatalogEntry>* cachePtr)
{
    CatalogFilterService::FilterSoA out;
    if (!cachePtr)
        return out;
    const int n = cachePtr->size();
    out.rows.resize(n);
    out.searchEntries.resize(n);
    out.sourceIdsBySlot.reserve(8);

    // Cheap sequential pass: source slots depend on first-seen order.
    QVector<quint8> sourceSlotByRow(n);
    QHash<QString, quint8> intern;
    intern.reserve(8);
    for (int i = 0; i < n; ++i) {
        const CatalogEntry& entry = cachePtr->at(i);
        quint8 slot = 0;
        const auto it = intern.constFind(entry.sourceId);
        if (it != intern.cend()) {
            slot = it.value();
        } else if (out.sourceIdsBySlot.size() < 32) {
            slot = static_cast<quint8>(out.sourceIdsBySlot.size());
            intern.insert(entry.sourceId, slot);
            out.sourceIdsBySlot.append(entry.sourceId);
        } else {
            slot = 31;
        }
        sourceSlotByRow[i] = slot;
        out.presentGenreBits |= entry.genreBits;
    }

    // Row + search-entry construction (tokenizing every title) is independent per entry.
    const CatalogEntry* entries = cachePtr->constData();
    CatalogFilterRow* rows = out.rows.data();
    CatalogSearchEntry* searchEntries = out.searchEntries.data();
    const auto buildRange = [&](int from, int to) {
        for (int i = from; i < to; ++i) {
            rows[i] = catalogFilterRowFromEntry(entries[i], sourceSlotByRow.at(i));
            searchEntries[i] = CatalogSearchEntry::fromEntry(entries[i]);
        }
    };
    constexpr int kMinParallelRows = 8192;
    const int threads = qBound(1, QThread::idealThreadCount(), 8);
    if (n < kMinParallelRows || threads == 1) {
        buildRange(0, n);
        return out;
    }
    QVector<QPair<int, int>> ranges;
    const int chunk = (n + threads - 1) / threads;
    for (int from = 0; from < n; from += chunk)
        ranges.append({from, qMin(n, from + chunk)});
    QtConcurrent::blockingMap(ranges, [&](QPair<int, int>& range) {
        buildRange(range.first, range.second);
    });
    return out;
}

void CatalogFilterService::rebuildFilterTable()
{
    std::shared_ptr<FilterSoA> built;
    if (m_cacheLock) {
        QWriteLocker locker(m_cacheLock);
        built = std::make_shared<FilterSoA>(buildFilterSoA(m_cache));
    } else {
        built = std::make_shared<FilterSoA>(buildFilterSoA(m_cache));
    }
    m_soa = std::move(built);
    m_builtEpoch = m_tableEpoch;
    m_sortedByMode.clear();
    m_sortedModeOrder.clear();
    ++m_sortEpoch;
    refreshAvailableGenres();
}

void CatalogFilterService::invalidateTable()
{
    ++m_tableEpoch;
    m_sortedByMode.clear();
    m_sortedModeOrder.clear();
    ++m_sortEpoch;
    if (!m_cache || m_cache->isEmpty())
        m_soa = std::make_shared<const FilterSoA>();
}

void CatalogFilterService::rebuildPresentGenresOnly()
{
    quint32 bits = 0;
    auto scan = [&](QVector<CatalogEntry>* cachePtr) {
        if (!cachePtr)
            return;
        for (const CatalogEntry& entry : std::as_const(*cachePtr))
            bits |= entry.genreBits;
    };
    if (m_cacheLock) {
        QReadLocker locker(m_cacheLock);
        scan(m_cache);
    } else {
        scan(m_cache);
    }
    const quint32 currentBits = m_soa ? m_soa->presentGenreBits : 0;
    if (bits == currentBits)
        return;
    std::shared_ptr<FilterSoA> next;
    if (m_soa && m_soa.use_count() == 1) {
        next = std::const_pointer_cast<FilterSoA>(m_soa);
    } else {
        next = m_soa ? std::make_shared<FilterSoA>(*m_soa) : std::make_shared<FilterSoA>();
    }
    next->presentGenreBits = bits;
    m_soa = std::move(next);
    refreshAvailableGenres();
}

void CatalogFilterService::syncFilterRow(int cacheIndex)
{
    if (!m_cache || cacheIndex < 0)
        return;
    std::shared_ptr<FilterSoA> next;
    auto prepareNext = [&]() -> FilterSoA* {
        if (!next) {
            if (m_soa && m_soa.use_count() == 1) {
                next = std::const_pointer_cast<FilterSoA>(m_soa);
            } else {
                next = m_soa ? std::make_shared<FilterSoA>(*m_soa) : std::make_shared<FilterSoA>();
            }
        }
        return next.get();
    };

    const int curRows = m_soa ? m_soa->rows.size() : 0;
    const int curSearch = m_soa ? m_soa->searchEntries.size() : 0;
    CatalogFilterRow row;
    CatalogSearchEntry searchEntry;
    quint32 bits = 0;
    QString sourceId;
    bool inRange = false;
    if (m_cacheLock) {
        QWriteLocker locker(m_cacheLock);
        if (cacheIndex >= m_cache->size())
            return;
        if (curRows != m_cache->size() || curSearch != m_cache->size()) {
            locker.unlock();
            // Huge catalogs: never rebuild SoA on the UI thread from enrich.
            scheduleRefilter();
            return;
        }
        const CatalogEntry& entry = m_cache->at(cacheIndex);
        sourceId = entry.sourceId;
        FilterSoA* writable = prepareNext();
        const quint8 slot = internSourceSlot(writable->sourceIdsBySlot, sourceId);
        row = catalogFilterRowFromEntry(entry, slot);
        searchEntry = CatalogSearchEntry::fromEntry(entry);
        bits = entry.genreBits;
        writable->rows[cacheIndex] = row;
        writable->searchEntries[cacheIndex] = std::move(searchEntry);
        inRange = true;
    } else {
        if (cacheIndex >= m_cache->size())
            return;
        if (curRows != m_cache->size() || curSearch != m_cache->size()) {
            scheduleRefilter();
            return;
        }
        const CatalogEntry& entry = m_cache->at(cacheIndex);
        sourceId = entry.sourceId;
        FilterSoA* writable = prepareNext();
        const quint8 slot = internSourceSlot(writable->sourceIdsBySlot, sourceId);
        row = catalogFilterRowFromEntry(entry, slot);
        searchEntry = CatalogSearchEntry::fromEntry(entry);
        writable->rows[cacheIndex] = row;
        writable->searchEntries[cacheIndex] = std::move(searchEntry);
        bits = entry.genreBits;
        inRange = true;
    }
    if (!inRange || !next)
        return;
    const quint32 before = next->presentGenreBits;
    next->presentGenreBits |= bits;
    m_soa = std::move(next);
    m_sortedByMode.clear();
    m_sortedModeOrder.clear();
    ++m_sortEpoch;
    if (m_soa->presentGenreBits != before)
        refreshAvailableGenres();
}

void CatalogFilterService::applyFilterResult(quint64 generation, QVector<int> indices,
                                             qint64 elapsedMs, int cacheSize, const QString& needle)
{
    if (generation != m_filterGeneration->load(std::memory_order_relaxed) || !m_model)
        return;
    if (m_cache && cacheSize != m_cache->size())
        return;
    m_model->setVisibleIndicesPresorted(std::move(indices));
    if (elapsedMs >= 16 || (!needle.isEmpty() && m_model->count() == 0)) {
        logDiagnostic(QStringLiteral("applyCatalogFilter: %1ms cache=%2 visible=%3 needle=\"%4\"")
                          .arg(elapsedMs)
                          .arg(cacheSize)
                          .arg(m_model->count())
                          .arg(needle));
    }
}

namespace {
/** Matches that make a search level good enough that the next, looser level is not tried. */
constexpr int kSearchEnough[] = {8, 5, 5, 0};
/** Score of a hit that has the query's words in the title (below: acronym, typo, sound-alike). */
constexpr int kStrongScore = 50000;
/** This many such hits are enough to hide the weaker kinds. */
constexpr int kStrongEnough = 3;
/** How far below the best fuzzy hit another fuzzy hit may score and still be shown. */
constexpr int kFuzzySpread = 4500;
} // namespace

void CatalogFilterService::applyFilter(const QString& query)
{
    if (!m_model || !m_cache)
        return;

    std::shared_ptr<const FilterSoA> soaSnap = m_soa;
    const int soaRows = soaSnap ? soaSnap->rows.size() : 0;
    const int soaSearch = soaSnap ? soaSnap->searchEntries.size() : 0;
    bool needRebuild = false;
    if (m_cacheLock) {
        QReadLocker locker(m_cacheLock);
        needRebuild = soaRows != m_cache->size() || soaSearch != m_cache->size();
    } else {
        needRebuild = soaRows != m_cache->size() || soaSearch != m_cache->size();
    }
    needRebuild = needRebuild || m_builtEpoch != m_tableEpoch;
    const quint64 tableEpoch = m_tableEpoch;
    const quint64 sortEpoch = m_sortEpoch;

    m_activeQuery = query;
    m_filterCutoffDay = 0;
    if (m_recencyFilter > 0) {
        const int days = m_recencyFilter == 1   ? 7
                         : m_recencyFilter == 2 ? 30
                         : m_recencyFilter == 3 ? 90
                                                 : 365;
        m_filterCutoffDay = QDate::currentDate().addDays(-days).toJulianDay();
    }

    const quint64 generation = ++(*m_filterGeneration);
    m_model->bindSource(m_cache);

    FilterSnapshot snap;
    snap.query = ParsedSearchQuery::parse(query);
    snap.cutoffDay = m_filterCutoffDay;
    snap.typeFilter = m_typeFilter;
    snap.sizeFilter = m_sizeFilter;
    snap.recencyFilter = m_recencyFilter;
    snap.hasAddonsFilter = m_hasAddonsFilter;
    snap.genreBit = genreBitForFilter(m_genreFilter);
    snap.playModeFilter = m_playModeFilter;
    snap.sortMode = m_model->sortMode();
    // Source mask is resolved on the worker after SoA slots are known.
    snap.sourceMask = 0;
    snap.checkSource = !m_hiddenSourceIds.isEmpty();
    snap.hideAdult = m_hideAdult;
    snap.anySideFilter = m_typeFilter >= 0 || m_sizeFilter > 0 || m_recencyFilter > 0
        || m_hasAddonsFilter || snap.genreBit != 0 || m_playModeFilter > 0 || snap.checkSource
        || snap.hideAdult;

    std::shared_ptr<const QVector<int>> preSorted;
    if (snap.query.isEmpty && !needRebuild) {
        preSorted = m_sortedByMode.value(snap.sortMode);
        if (preSorted) {
            m_sortedModeOrder.removeAll(snap.sortMode);
            m_sortedModeOrder.append(snap.sortMode);
        }
    }

    QVector<CatalogEntry>* cachePtr = m_cache;
    QReadWriteLock* lock = m_cacheLock;
    const QStringList hiddenIds = m_hiddenSourceIds;
    std::shared_ptr<std::atomic<quint64>> gen = m_filterGeneration;
    QPointer<CatalogFilterService> self(this);

    QThreadPool::globalInstance()->start(
        [self, gen, generation, snap, cachePtr, lock, needRebuild, hiddenIds, tableEpoch,
         sortEpoch, soaSnap, preSorted]() {
            QElapsedTimer timer;
            timer.start();

            std::shared_ptr<const FilterSoA> activeSoa;
            std::shared_ptr<const FilterSoA> rebuilt;
            bool builtFresh = false;
            auto loadSoA = [&]() -> bool {
                if (!cachePtr)
                    return false;
                if (needRebuild || !soaSnap || soaSnap->rows.size() != cachePtr->size()
                    || soaSnap->searchEntries.size() != cachePtr->size()) {
                    rebuilt = std::make_shared<FilterSoA>(buildFilterSoA(cachePtr));
                    activeSoa = rebuilt;
                    builtFresh = true;
                } else {
                    activeSoa = soaSnap;
                }
                return activeSoa != nullptr;
            };

            if (needRebuild || !soaSnap) {
                if (lock) {
                    QReadLocker locker(lock);
                    if (!loadSoA())
                        return;
                } else {
                    if (!loadSoA())
                        return;
                }
            } else {
                activeSoa = soaSnap;
            }

            if (generation != gen->load(std::memory_order_relaxed))
                return;

            const QVector<CatalogFilterRow>* rowsPtr = &activeSoa->rows;
            const QVector<CatalogSearchEntry>* searchPtr = &activeSoa->searchEntries;
            const QStringList& sourceIds = activeSoa->sourceIdsBySlot;

            FilterSnapshot localSnap = snap;
            if (localSnap.checkSource) {
                quint32 sourceMask = 0;
                for (int i = 0; i < sourceIds.size(); ++i) {
                    if (!hiddenIds.contains(sourceIds.at(i)))
                        sourceMask |= (quint32(1) << i);
                }
                localSnap.sourceMask = sourceMask;
                if (sourceMask == 0) {
                    // all hidden
                } else {
                    quint32 all = 0;
                    for (int i = 0; i < sourceIds.size(); ++i)
                        all |= (quint32(1) << i);
                    if (sourceMask == all)
                        localSnap.checkSource = false;
                }
                localSnap.anySideFilter = localSnap.typeFilter >= 0 || localSnap.sizeFilter > 0
                    || localSnap.recencyFilter > 0 || localSnap.hasAddonsFilter
                    || localSnap.genreBit != 0 || localSnap.playModeFilter > 0
                    || localSnap.checkSource || localSnap.hideAdult;
            }

            struct ScoredIndex {
                int index = 0;
                int score = 0;
            };
            QVector<ScoredIndex> scoredMatches;
            QVector<int> indices;
            std::shared_ptr<const QVector<int>> newPreSorted;
            int cacheSize = 0;
            const CatalogModel::SortMode mode = static_cast<CatalogModel::SortMode>(localSnap.sortMode);
            const bool hasSearch = !localSnap.query.isEmpty;
            const bool usePreSorted = !hasSearch && !builtFresh && preSorted
                && preSorted->size() == rowsPtr->size();

            if (usePreSorted) {
                cacheSize = rowsPtr->size();
                if (!localSnap.anySideFilter) {
                    indices = *preSorted;
                } else {
                    indices.reserve(qMin(cacheSize, kMaxVisibleBrowse));
                    for (int i = 0; i < cacheSize; ++i) {
                        if ((i & 0x3FF) == 0
                            && generation != gen->load(std::memory_order_relaxed)) {
                            return;
                        }
                        const int idx = preSorted->at(i);
                        if (rowMatches(rowsPtr->at(idx), localSnap))
                            indices.append(idx);
                    }
                }
            } else if (!hasSearch) {
                cacheSize = rowsPtr->size();
                auto fullOrder = std::make_shared<QVector<int>>();
                fullOrder->resize(cacheSize);
                std::iota(fullOrder->begin(), fullOrder->end(), 0);
                auto cmp = [cachePtr, mode](int ai, int bi) {
                    return catalogEntryLess(cachePtr->at(ai), cachePtr->at(bi), mode);
                };
                if (!cachePtr)
                    return;
                if (lock) {
                    QReadLocker locker(lock);
                    if (cacheSize != cachePtr->size())
                        return;
                    std::stable_sort(fullOrder->begin(), fullOrder->end(), cmp);
                } else {
                    std::stable_sort(fullOrder->begin(), fullOrder->end(), cmp);
                }
                if (generation != gen->load(std::memory_order_relaxed))
                    return;
                newPreSorted = fullOrder;
                if (!localSnap.anySideFilter) {
                    indices = *fullOrder;
                } else {
                    indices.reserve(qMin(cacheSize, kMaxVisibleBrowse));
                    for (int i = 0; i < cacheSize; ++i) {
                        if ((i & 0x3FF) == 0
                            && generation != gen->load(std::memory_order_relaxed)) {
                            return;
                        }
                        const int idx = fullOrder->at(i);
                        if (rowMatches(rowsPtr->at(idx), localSnap))
                            indices.append(idx);
                    }
                }
            } else {
                auto scanSearch = [&]() -> bool {
                    if (!cachePtr || !rowsPtr || !searchPtr)
                        return false;
                    cacheSize = cachePtr->size();
                    if (rowsPtr->size() != cacheSize || searchPtr->size() != cacheSize)
                        return false;

                    // Whole words first. Only when that finds too little is the query widened to an
                    // unfinished last word, then typos, then sound-alikes across scripts, so a
                    // precise query never gets noise from the looser levels.
                    scoredMatches.reserve(qMin(cacheSize, 1024));
                    const ParsedSearchQuery baseQuery = localSnap.query;
                    for (int level = 0; level < 4; ++level) {
                        scoredMatches.clear();
                        const ParsedSearchQuery levelQuery = baseQuery.withLevel(level);
                        for (int i = 0; i < cacheSize; ++i) {
                            if ((i & 0x3FF) == 0
                                && generation
                                       != gen->load(std::memory_order_relaxed)) {
                                return false;
                            }
                            if (!rowMatches(rowsPtr->at(i), localSnap))
                                continue;

                            const int score = scoreCatalogMatch(searchPtr->at(i), cachePtr->at(i),
                                                                levelQuery);
                            if (score <= 0)
                                continue;

                            scoredMatches.append({i, score});
                        }
                        if (scoredMatches.size() >= kSearchEnough[level])
                            break;
                    }

                    // Fuzzy hits are only worth showing when they are close to the best fuzzy hit:
                    // a typo in a whole word beats "sort of looks like the start of another word".
                    // With real word matches on screen, acronym / typo / sound-alike hits are noise.
                    int strong = 0;
                    for (const ScoredIndex& sm : scoredMatches)
                        strong += sm.score >= kStrongScore ? 1 : 0;
                    if (strong >= kStrongEnough) {
                        scoredMatches.erase(
                            std::remove_if(scoredMatches.begin(), scoredMatches.end(),
                                           [](const ScoredIndex& sm) {
                                               return sm.score < kStrongScore;
                                           }),
                            scoredMatches.end());
                    }

                    constexpr int kFuzzyCeiling = 40000;
                    int bestFuzzy = 0;
                    for (const ScoredIndex& sm : scoredMatches) {
                        if (sm.score < kFuzzyCeiling)
                            bestFuzzy = qMax(bestFuzzy, sm.score);
                    }
                    if (bestFuzzy > 0) {
                        scoredMatches.erase(
                            std::remove_if(scoredMatches.begin(), scoredMatches.end(),
                                           [&](const ScoredIndex& sm) {
                                               return sm.score < kFuzzyCeiling
                                                      && sm.score < bestFuzzy - kFuzzySpread;
                                           }),
                            scoredMatches.end());
                    }
                    return true;
                };

                if (lock) {
                    QReadLocker locker(lock);
                    if (!scanSearch())
                        return;
                } else {
                    if (!scanSearch())
                        return;
                }

                if (generation != gen->load(std::memory_order_relaxed))
                    return;

                auto sortScored = [&](const ScoredIndex& a, const ScoredIndex& b) {
                    if (a.score != b.score)
                        return a.score > b.score;
                    if (cachePtr)
                        return catalogEntryLess(cachePtr->at(a.index), cachePtr->at(b.index), mode);
                    return a.index < b.index;
                };

                if (lock && cachePtr) {
                    QReadLocker locker(lock);
                    if (cacheSize != cachePtr->size())
                        return;
                    std::stable_sort(scoredMatches.begin(), scoredMatches.end(), sortScored);
                } else {
                    std::stable_sort(scoredMatches.begin(), scoredMatches.end(), sortScored);
                }

                indices.reserve(scoredMatches.size());
                for (const ScoredIndex& sm : scoredMatches)
                    indices.append(sm.index);
            }

            if (generation != gen->load(std::memory_order_relaxed))
                return;

            // GridView + required-property delegates Abort around ~100k inserts.
            const int cap = hasSearch ? kMaxVisibleSearch : kMaxVisibleBrowse;
            if (indices.size() > cap)
                indices.resize(cap);

            QObject* app = QCoreApplication::instance();
            if (!app)
                return;
            const qint64 ms = timer.elapsed();
            const QString queryStr = localSnap.query.rawQuery;
            const bool commitSoA = builtFresh;
            const int sortModeKey = localSnap.sortMode;
            QTimer::singleShot(
                0, app,
                [self, gen, generation, indices = std::move(indices), ms, cacheSize, queryStr,
                 commitSoA, rebuilt = std::move(rebuilt), newPreSorted = std::move(newPreSorted),
                 sortModeKey, tableEpoch, sortEpoch]() mutable {
                    if (!self)
                        return;
                    if (generation != gen->load(std::memory_order_relaxed))
                        return;
                    const bool sortValid = (sortEpoch == self->m_sortEpoch);
                    if (commitSoA && tableEpoch == self->m_tableEpoch) {
                        self->m_soa = std::move(rebuilt);
                        self->m_builtEpoch = tableEpoch;
                        self->m_sortedByMode.clear();
                        self->m_sortedModeOrder.clear();
                        ++self->m_sortEpoch;
                        self->refreshAvailableGenres();
                    }
                    if (newPreSorted && tableEpoch == self->m_tableEpoch
                        && sortValid
                        && (!self->m_cache || cacheSize == self->m_cache->size())) {
                        constexpr int kMaxCachedSortModes = 2;
                        self->m_sortedModeOrder.removeAll(sortModeKey);
                        while (self->m_sortedModeOrder.size() >= kMaxCachedSortModes)
                            self->m_sortedByMode.remove(self->m_sortedModeOrder.takeFirst());
                        self->m_sortedByMode.insert(sortModeKey, std::move(newPreSorted));
                        self->m_sortedModeOrder.append(sortModeKey);
                    }
                    self->applyFilterResult(generation, std::move(indices), ms, cacheSize, queryStr);
                });
        });
}

void CatalogFilterService::scheduleRefilter()
{
    if (m_refilterTimer)
        m_refilterTimer->start();
}

void CatalogFilterService::notifyFiltersChanged()
{
    emit filtersChanged();
    applyFilter(m_activeQuery);
}

void CatalogFilterService::setTypeFilter(int filter)
{
    const int next = (filter < -1 || filter > 2) ? -1 : filter;
    if (m_typeFilter == next)
        return;
    m_typeFilter = next;
    notifyFiltersChanged();
}

void CatalogFilterService::setSizeFilter(int filter)
{
    const int next = qBound(0, filter, 4);
    if (m_sizeFilter == next)
        return;
    m_sizeFilter = next;
    notifyFiltersChanged();
}

void CatalogFilterService::setRecencyFilter(int filter)
{
    const int next = qBound(0, filter, 4);
    if (m_recencyFilter == next)
        return;
    m_recencyFilter = next;
    notifyFiltersChanged();
}

void CatalogFilterService::setHasAddonsFilter(bool enabled)
{
    if (m_hasAddonsFilter == enabled)
        return;
    m_hasAddonsFilter = enabled;
    notifyFiltersChanged();
}

void CatalogFilterService::setGenreFilter(const QString& genre)
{
    QString next = genre.trimmed();
    if (!next.isEmpty() && genreBitForFilter(next) == 0)
        next.clear();
    if (m_genreFilter == next)
        return;
    m_genreFilter = next;
    notifyFiltersChanged();
}

void CatalogFilterService::setPlayModeFilter(int filter)
{
    const int next = normalizePlayModeFilter(filter);
    if (m_playModeFilter == next)
        return;
    m_playModeFilter = next;
    notifyFiltersChanged();
}

void CatalogFilterService::setHideAdult(bool hide)
{
    if (m_hideAdult == hide)
        return;
    m_hideAdult = hide;
    notifyFiltersChanged();
}

void CatalogFilterService::setHiddenSourceIds(QStringList ids)
{
    ids.removeAll(QString());
    ids.removeDuplicates();
    if (ids == m_hiddenSourceIds)
        return;
    m_hiddenSourceIds = std::move(ids);
    notifyFiltersChanged();
}

void CatalogFilterService::setSourceHidden(const QString& sourceId, bool hidden)
{
    const QString id = sourceId.trimmed();
    if (id.isEmpty())
        return;
    const int at = m_hiddenSourceIds.indexOf(id);
    if (hidden) {
        if (at >= 0)
            return;
        m_hiddenSourceIds.append(id);
    } else {
        if (at < 0)
            return;
        m_hiddenSourceIds.removeAt(at);
    }
    notifyFiltersChanged();
}

int CatalogFilterService::activeFilterCount() const
{
    int count = 0;
    if (m_typeFilter >= 0)
        ++count;
    if (m_sizeFilter > 0)
        ++count;
    if (m_recencyFilter > 0)
        ++count;
    if (m_hasAddonsFilter)
        ++count;
    if (!m_genreFilter.isEmpty())
        ++count;
    if (m_playModeFilter > 0)
        ++count;
    count += m_hiddenSourceIds.size();
    return count;
}

void CatalogFilterService::clearFilters()
{
    const bool hiddenChanged = !m_hiddenSourceIds.isEmpty();
    m_hiddenSourceIds.clear();
    setFilters(-1, 0, 0, false, {}, 0);
    if (hiddenChanged && m_typeFilter == -1 && m_sizeFilter == 0 && m_recencyFilter == 0
        && !m_hasAddonsFilter && m_genreFilter.isEmpty() && m_playModeFilter == 0) {
        // setFilters no-op'd because side filters were already clear.
        notifyFiltersChanged();
    }
}

void CatalogFilterService::setFilters(int typeFilter, int sizeFilter, int recencyFilter,
                                      bool hasAddonsFilter, const QString& genreFilter,
                                      int playModeFilter)
{
    const int nextType = (typeFilter < -1 || typeFilter > 2) ? -1 : typeFilter;
    const int nextSize = qBound(0, sizeFilter, 4);
    const int nextRecency = qBound(0, recencyFilter, 4);
    QString nextGenre = genreFilter.trimmed();
    if (!nextGenre.isEmpty() && genreBitForFilter(nextGenre) == 0)
        nextGenre.clear();
    const int nextPlay = normalizePlayModeFilter(playModeFilter);
    if (m_typeFilter == nextType && m_sizeFilter == nextSize && m_recencyFilter == nextRecency
        && m_hasAddonsFilter == hasAddonsFilter && m_genreFilter == nextGenre
        && m_playModeFilter == nextPlay)
        return;

    m_typeFilter = nextType;
    m_sizeFilter = nextSize;
    m_recencyFilter = nextRecency;
    m_hasAddonsFilter = hasAddonsFilter;
    m_genreFilter = nextGenre;
    m_playModeFilter = nextPlay;
    notifyFiltersChanged();
}

void CatalogFilterService::applyPresentation(int sortMode, int typeFilter, int sizeFilter,
                                             int recencyFilter, bool hasAddonsFilter,
                                             const QString& genreFilter, int playModeFilter)
{
    if (m_model)
        m_model->setSortModeQuiet(sortMode);

    const int nextType = (typeFilter < -1 || typeFilter > 2) ? -1 : typeFilter;
    const int nextSize = qBound(0, sizeFilter, 4);
    const int nextRecency = qBound(0, recencyFilter, 4);
    QString nextGenre = genreFilter.trimmed();
    if (!nextGenre.isEmpty() && genreBitForFilter(nextGenre) == 0)
        nextGenre.clear();
    const int nextPlay = normalizePlayModeFilter(playModeFilter);
    const bool changed = m_typeFilter != nextType || m_sizeFilter != nextSize
        || m_recencyFilter != nextRecency || m_hasAddonsFilter != hasAddonsFilter
        || m_genreFilter != nextGenre || m_playModeFilter != nextPlay;

    m_typeFilter = nextType;
    m_sizeFilter = nextSize;
    m_recencyFilter = nextRecency;
    m_hasAddonsFilter = hasAddonsFilter;
    m_genreFilter = nextGenre;
    m_playModeFilter = nextPlay;

    if (changed)
        emit filtersChanged();
    applyFilter(m_activeQuery);
}

} // namespace arachnel::core
