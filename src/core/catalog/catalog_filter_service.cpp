#include "catalog_filter_service.h"

#include "catalog_genre_normalize.h"
#include "crash_log.h"
#include "install_kind.h"
#include "steam_tag_service.h"
#include "game_quality_service.h"

#include <QDate>
#include <QElapsedTimer>
#include <QHash>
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
{
    m_refilterTimer = new QTimer(this);
    m_refilterTimer->setSingleShot(true);
    m_refilterTimer->setInterval(120);
    connect(m_refilterTimer, &QTimer::timeout, this, [this]() { applyFilter(m_activeQuery); });
}

int CatalogFilterService::normalizePlayModeFilter(int filter)
{
    if (filter <= 0)
        return 0;
    if (filter == 1)
        return 1;
    return 2;
}

QString CatalogFilterService::normalizeTagFilter(const QString& filter)
{
    // The genre filter holds Steam tag ids ("1628,1667"); older settings hold one curated
    // genre name ("RPG"), which maps to its Steam tag.
    QStringList ids;
    for (const QString& part : filter.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString token = part.trimmed();
        if (token == QLatin1String("quality")) {
            if (!ids.contains(token))
                ids.append(token);
            continue;
        }
        bool numeric = false;
        int id = token.toInt(&numeric);
        if (!numeric) {
            const QString key = curatedGenreBit(token) ? token : canonicalizeGenreToken(token);
            id = steamTagIdForGenreKey(key);
        }
        if (id > 0 && !ids.contains(QString::number(id)))
            ids.append(QString::number(id));
    }
    return ids.join(QLatin1Char(','));
}

void CatalogFilterService::setTagCounts(QVector<QPair<int, int>> counts)
{
    m_tagCounts = std::move(counts);
    refreshAvailableGenres();
}

quint8 CatalogFilterService::internSourceSlot(const QString& sourceId)
{
    for (int i = 0; i < m_sourceIdsBySlot.size(); ++i) {
        if (m_sourceIdsBySlot.at(i) == sourceId)
            return static_cast<quint8>(i);
    }
    if (m_sourceIdsBySlot.size() >= 32)
        return 31;
    m_sourceIdsBySlot.append(sourceId);
    return static_cast<quint8>(m_sourceIdsBySlot.size() - 1);
}

void CatalogFilterService::refreshAvailableGenres()
{
    // Steam tags by game count, then curated genres that only came from source genres.
    QStringList genres;
    for (const auto& [tagId, count] : std::as_const(m_tagCounts))
        genres.append(QString::number(tagId));
    for (const QString& key : curatedGenreKeysFromBits(m_presentGenreBits)) {
        const QString id = QString::number(steamTagIdForGenreKey(key));
        if (id != QLatin1String("0") && !genres.contains(id))
            genres.append(id);
    }
    for (const QString& id : m_genreFilter.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        if (!genres.contains(id))
            genres.prepend(id);
    }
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

    for (const auto& tag : snap.tags) {
        if ((row.genreBits & tag.genreBit) == 0 && !tag.apps.contains(row.steamAppId))
            return false;
    }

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

struct FilterSoA {
    QVector<CatalogFilterRow> rows;
    QVector<CatalogSearchEntry> searchEntries;
    QStringList sourceIdsBySlot;
    quint64 presentGenreBits = 0;
};

FilterSoA buildFilterSoA(const QVector<CatalogEntry>* cachePtr)
{
    FilterSoA out;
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
        out.presentGenreBits |= catalogEntryGenreBits(entry);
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

} // namespace

void CatalogFilterService::rebuildFilterTable()
{
    FilterSoA built;
    if (m_cacheLock) {
        QWriteLocker locker(m_cacheLock);
        built = buildFilterSoA(m_cache);
    } else {
        built = buildFilterSoA(m_cache);
    }
    m_rows = std::move(built.rows);
    m_searchEntries = std::move(built.searchEntries);
    m_sourceIdsBySlot = std::move(built.sourceIdsBySlot);
    m_presentGenreBits = built.presentGenreBits;
    m_builtEpoch = m_tableEpoch;
    refreshAvailableGenres();
}

void CatalogFilterService::invalidateTable()
{
    ++m_tableEpoch;
}

void CatalogFilterService::rebuildPresentGenresOnly()
{
    quint64 bits = 0;
    auto scan = [&](QVector<CatalogEntry>* cachePtr) {
        if (!cachePtr)
            return;
        for (const CatalogEntry& entry : std::as_const(*cachePtr))
            bits |= catalogEntryGenreBits(entry);
    };
    if (m_cacheLock) {
        QReadLocker locker(m_cacheLock);
        scan(m_cache);
    } else {
        scan(m_cache);
    }
    if (bits == m_presentGenreBits)
        return;
    m_presentGenreBits = bits;
    refreshAvailableGenres();
}

void CatalogFilterService::syncFilterRow(int cacheIndex)
{
    if (!m_cache || cacheIndex < 0)
        return;
    CatalogFilterRow row;
    CatalogSearchEntry searchEntry;
    quint64 bits = 0;
    bool inRange = false;
    if (m_cacheLock) {
        QWriteLocker locker(m_cacheLock);
        if (cacheIndex >= m_cache->size())
            return;
        if (m_rows.size() != m_cache->size() || m_searchEntries.size() != m_cache->size()) {
            locker.unlock();
            // Huge catalogs: never rebuild SoA on the UI thread from enrich.
            scheduleRefilter();
            return;
        }
        const CatalogEntry& entry = m_cache->at(cacheIndex);
        const quint8 slot = internSourceSlot(entry.sourceId);
        row = catalogFilterRowFromEntry(entry, slot);
        searchEntry = CatalogSearchEntry::fromEntry(entry);
        bits = catalogEntryGenreBits(entry);
        m_rows[cacheIndex] = row;
        m_searchEntries[cacheIndex] = std::move(searchEntry);
        inRange = true;
    } else {
        if (cacheIndex >= m_cache->size())
            return;
        if (m_rows.size() != m_cache->size() || m_searchEntries.size() != m_cache->size()) {
            scheduleRefilter();
            return;
        }
        const CatalogEntry& entry = m_cache->at(cacheIndex);
        const quint8 slot = internSourceSlot(entry.sourceId);
        row = catalogFilterRowFromEntry(entry, slot);
        searchEntry = CatalogSearchEntry::fromEntry(entry);
        m_rows[cacheIndex] = row;
        m_searchEntries[cacheIndex] = std::move(searchEntry);
        bits = catalogEntryGenreBits(entry);
        inRange = true;
    }
    if (!inRange)
        return;
    const quint64 before = m_presentGenreBits;
    m_presentGenreBits |= bits;
    if (m_presentGenreBits != before)
        refreshAvailableGenres();
}

void CatalogFilterService::applyFilterResult(quint64 generation, QVector<int> indices,
                                             qint64 elapsedMs, int cacheSize, const QString& needle)
{
    if (generation != m_filterGeneration.load(std::memory_order_relaxed) || !m_model)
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

    bool needRebuild = false;
    if (m_cacheLock) {
        QReadLocker locker(m_cacheLock);
        needRebuild = m_rows.size() != m_cache->size() || m_searchEntries.size() != m_cache->size();
    } else {
        needRebuild = m_rows.size() != m_cache->size() || m_searchEntries.size() != m_cache->size();
    }
    needRebuild = needRebuild || m_builtEpoch != m_tableEpoch;
    const quint64 tableEpoch = m_tableEpoch;

    m_activeQuery = query;
    m_filterCutoffDay = 0;
    if (m_recencyFilter > 0) {
        const int days = m_recencyFilter == 1   ? 7
                         : m_recencyFilter == 2 ? 30
                         : m_recencyFilter == 3 ? 90
                                                 : 365;
        m_filterCutoffDay = QDate::currentDate().addDays(-days).toJulianDay();
    }

    const quint64 generation = ++m_filterGeneration;
    m_model->bindSource(m_cache);

    FilterSnapshot snap;
    snap.query = ParsedSearchQuery::parse(query);
    snap.cutoffDay = m_filterCutoffDay;
    snap.typeFilter = m_typeFilter;
    snap.sizeFilter = m_sizeFilter;
    snap.recencyFilter = m_recencyFilter;
    snap.hasAddonsFilter = m_hasAddonsFilter;
    for (const QString& id : m_genreFilter.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        FilterSnapshot::TagCondition tag;
        if (id == QLatin1String("quality")) {
            if (m_gameQuality)
                tag.apps = m_gameQuality->appsWithScoreAtLeast(GameQualityService::kQualityPickScore);
            snap.tags.append(std::move(tag));
            continue;
        }
        tag.genreBit = curatedGenreBit(genreKeyForSteamTagId(id.toInt()));
        if (m_steamTags)
            tag.apps = m_steamTags->appsWithTag(id.toInt());
        snap.tags.append(std::move(tag));
    }
    snap.playModeFilter = m_playModeFilter;
    snap.sortMode = m_model->sortMode();
    // Source mask is resolved on the worker after SoA slots are known.
    snap.sourceMask = 0;
    snap.checkSource = !m_hiddenSourceIds.isEmpty();
    snap.anySideFilter = m_typeFilter >= 0 || m_sizeFilter > 0 || m_recencyFilter > 0
        || m_hasAddonsFilter || !snap.tags.isEmpty() || m_playModeFilter > 0 || snap.checkSource;

    QVector<CatalogEntry>* cachePtr = m_cache;
    QReadWriteLock* lock = m_cacheLock;
    const QStringList hiddenIds = m_hiddenSourceIds;

    QThreadPool::globalInstance()->start(
        [this, generation, snap, cachePtr, lock, needRebuild, hiddenIds, tableEpoch]() {
            QElapsedTimer timer;
            timer.start();

            FilterSoA rebuilt;
            bool builtFresh = false;
            const QVector<CatalogFilterRow>* rowsPtr = nullptr;
            const QVector<CatalogSearchEntry>* searchPtr = nullptr;
            QStringList sourceIds;

            auto loadSoA = [&]() -> bool {
                if (!cachePtr)
                    return false;
                if (needRebuild || m_rows.size() != cachePtr->size()
                    || m_searchEntries.size() != cachePtr->size()) {
                    rebuilt = buildFilterSoA(cachePtr);
                    rowsPtr = &rebuilt.rows;
                    searchPtr = &rebuilt.searchEntries;
                    sourceIds = rebuilt.sourceIdsBySlot;
                    builtFresh = true;
                } else {
                    rowsPtr = &m_rows;
                    searchPtr = &m_searchEntries;
                    sourceIds = m_sourceIdsBySlot;
                }
                return rowsPtr && searchPtr;
            };

            if (lock) {
                QReadLocker locker(lock);
                if (!loadSoA())
                    return;
            } else {
                if (!loadSoA())
                    return;
            }

            if (generation != m_filterGeneration.load(std::memory_order_relaxed))
                return;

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
                    || !localSnap.tags.isEmpty() || localSnap.playModeFilter > 0
                    || localSnap.checkSource;
            }

            struct ScoredIndex {
                int index = 0;
                int score = 0;
            };
            QVector<ScoredIndex> scoredMatches;
            QVector<int> indices;
            int cacheSize = 0;
            CatalogModel::SortMode mode = CatalogModel::SortNewest;
            const bool hasSearch = !localSnap.query.isEmpty;

            auto scanCache = [&]() -> bool {
                if (!cachePtr || !rowsPtr || !searchPtr)
                    return false;
                cacheSize = cachePtr->size();
                if (rowsPtr->size() != cacheSize || searchPtr->size() != cacheSize)
                    return false;

                if (!hasSearch && !localSnap.anySideFilter) {
                    indices.resize(cacheSize);
                    std::iota(indices.begin(), indices.end(), 0);
                } else if (!hasSearch) {
                    indices.reserve(qMin(cacheSize, kMaxVisibleBrowse));
                    for (int i = 0; i < cacheSize; ++i) {
                        if ((i & 0x3FF) == 0
                            && generation != m_filterGeneration.load(std::memory_order_relaxed)) {
                            return false;
                        }
                        if (!rowMatches(rowsPtr->at(i), localSnap))
                            continue;
                        indices.append(i);
                    }
                } else {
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
                                       != m_filterGeneration.load(std::memory_order_relaxed)) {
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
                }
                mode = static_cast<CatalogModel::SortMode>(localSnap.sortMode);
                return true;
            };

            if (lock) {
                QReadLocker locker(lock);
                if (!scanCache())
                    return;
            } else {
                if (!scanCache())
                    return;
            }

            if (generation != m_filterGeneration.load(std::memory_order_relaxed))
                return;

            if (hasSearch) {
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
            } else {
                const int cap = kMaxVisibleBrowse;
                auto cmp = [cachePtr, mode](int ai, int bi) {
                    return catalogEntryLess(cachePtr->at(ai), cachePtr->at(bi), mode);
                };
                auto sortIndices = [&]() {
                    if (!cachePtr)
                        return;
                    if (indices.size() > cap) {
                        std::partial_sort(indices.begin(), indices.begin() + cap, indices.end(), cmp);
                        indices.resize(cap);
                    } else {
                        std::stable_sort(indices.begin(), indices.end(), cmp);
                    }
                };
                if (lock && cachePtr) {
                    QReadLocker locker(lock);
                    if (cacheSize != cachePtr->size())
                        return;
                    sortIndices();
                } else {
                    sortIndices();
                }
            }

            if (generation != m_filterGeneration.load(std::memory_order_relaxed))
                return;

            // GridView + required-property delegates Abort around ~100k inserts.
            const int cap = hasSearch ? kMaxVisibleSearch : kMaxVisibleBrowse;
            if (indices.size() > cap)
                indices.resize(cap);

            const qint64 ms = timer.elapsed();
            const QString queryStr = localSnap.query.rawQuery;
            const bool commitSoA = builtFresh;
            QTimer::singleShot(
                0, this,
                [this, generation, indices = std::move(indices), ms, cacheSize, queryStr, commitSoA,
                 rebuilt = std::move(rebuilt), tableEpoch]() mutable {
                    if (generation != m_filterGeneration.load(std::memory_order_relaxed))
                        return;
                    if (commitSoA) {
                        m_rows = std::move(rebuilt.rows);
                        m_searchEntries = std::move(rebuilt.searchEntries);
                        m_sourceIdsBySlot = std::move(rebuilt.sourceIdsBySlot);
                        m_presentGenreBits = rebuilt.presentGenreBits;
                        m_builtEpoch = tableEpoch;
                        refreshAvailableGenres();
                    }
                    applyFilterResult(generation, std::move(indices), ms, cacheSize, queryStr);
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
    const QString next = normalizeTagFilter(genre);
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
    const QString nextGenre = normalizeTagFilter(genreFilter);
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
    const QString nextGenre = normalizeTagFilter(genreFilter);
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
