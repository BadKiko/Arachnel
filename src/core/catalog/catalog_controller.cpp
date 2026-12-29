#include "catalog_controller.h"

#include "catalog_disk_cache.h"
#include "catalog_feed_loader.h"
#include "catalog_model.h"
#include "catalog_parser.h"
#include "catalog_search_utils.h"
#include "catalog_source_count.h"
#include "catalog_snapshot.h"
#include "crash_log.h"
#include "plugin_catalog_json.h"
#include "plugin_host.h"
#include "plugin_source_sync.h"
#include "source_plugin_model.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QReadLocker>
#include <QSet>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QWriteLocker>
#include <QtConcurrent>

#include <functional>
#include <optional>

namespace arachnel::core {
namespace {

// Normalizes ids and runs the per-entry prepare hook. Kept on one thread on purpose: with the
// per-token caches in prepareCatalogEntry the whole pass is ~150 ms for 125k rows, and splitting
// it across threads measured slower (each thread rebuilds its own caches and the cores are busy
// with startup).
void prepareCatalogRows(QVector<CatalogEntry>& entries, const QString& sourceId,
                        const std::function<void(CatalogEntry&)>& prepare)
{
    for (CatalogEntry& entry : entries) {
        entry.sourceId = sourceId;
        entry.id = repairCatalogEntryId(entry.id);
        if (prepare)
            prepare(entry);
        else
            prepareCatalogEntry(entry);
    }
}
struct PluginCatalogLoad {
    QVector<CatalogEntry> entries;
    QByteArray payloadSha;
};

// One plugin catalog load, shared by the first load and the background revalidation.
//  1. Plugins that export the catalog-source extension: the host downloads, caches and scans the
//     raw feed and the plugin only normalizes rows (see plugin_api.h).
//  2. Everything else, and any failure of (1): the plugin's catalog_json, exactly as before.
// Entries come back prepared; `entries` empty with `payloadSha == expectedSha` means unchanged.
PluginCatalogLoad loadPluginCatalogEntries(PluginHost* host, const QString& sourceId,
                                           const QByteArray& expectedSha,
                                           const std::function<void(CatalogEntry&)>& prepare,
                                           const PluginSourcePreview& onPreview = {})
{
    PluginCatalogLoad out;
    if (pluginCatalogSourceEnabled() && host->pluginHasCatalogSource(sourceId)) {
        PluginSourceSyncResult synced = syncPluginCatalogSource(*host, sourceId, expectedSha, false, onPreview);
        if (synced.status == PluginSourceSyncResult::Status::Unchanged) {
            out.payloadSha = synced.payloadKey;
            return out;
        }
        if (synced.status == PluginSourceSyncResult::Status::Loaded) {
            out.payloadSha = synced.payloadKey;
            out.entries = std::move(synced.entries);
            prepareCatalogRows(out.entries, sourceId, prepare);
            return out;
        }
        logDiagnostic(QStringLiteral("Plugin %1: catalog source failed (%2) - using catalog_json")
                          .arg(sourceId, synced.error));
    }

    QByteArray payload = host->loadPluginCatalogPayload(sourceId, &out.payloadSha, /*persist=*/false);
    if (payload.isEmpty())
        return out;
    if (!expectedSha.isEmpty() && out.payloadSha == expectedSha) {
        // Unchanged: only refreshes the cache stamps, nothing is rewritten.
        CatalogDiskCache::savePayload(sourceId, payload, {}, out.payloadSha);
        return out;
    }
    out.entries = parsePluginCatalogJson(payload, sourceId);
    // Snapshot first, then the payload/.meta key: the two never disagree, so the next
    // launch can use the snapshot.
    if (!out.entries.isEmpty() && !out.payloadSha.isEmpty())
        CatalogSnapshot::save(sourceId, out.payloadSha, out.entries);
    CatalogDiskCache::savePayload(sourceId, payload, {}, out.payloadSha);
    payload.clear();
    prepareCatalogRows(out.entries, sourceId, prepare);
    return out;
}

bool catalogCacheHasPollutedIds(const QVector<CatalogEntry>& entries)
{
    for (const CatalogEntry& entry : entries) {
        if (entry.id.startsWith(QStringLiteral("count:")))
            return true;
    }
    return false;
}

} // namespace

CatalogController::CatalogController(CatalogModel* catalog, SourcePluginModel* sources,
                                     PluginHost* pluginHost, QVector<CatalogEntry>* mergedCache,
                                     Hooks hooks, QObject* parent)
    : QObject(parent)
    , m_catalog(catalog)
    , m_sources(sources)
    , m_pluginHost(pluginHost)
    , m_mergedCache(mergedCache)
    , m_hooks(std::move(hooks))
    , m_loader(new CatalogFeedLoader(this))
    , m_probeLoader(new CatalogFeedLoader(this))
    , m_cacheTtlTimer(new QTimer(this))
{
    m_cacheTtlTimer->setInterval(60 * 1000);
    connect(m_cacheTtlTimer, &QTimer::timeout, this, &CatalogController::refreshStaleSources);
    m_cacheTtlTimer->start();

    connect(m_loader, &CatalogFeedLoader::feedLoaded, this,
            [this](const QString& sourceId, QVector<CatalogEntry> entries,
                   const QByteArray& payloadSha) {
                m_catalogHttpLoadActive = false;
                if (!payloadSha.isEmpty() && m_sourcePayloadSha.value(sourceId) == payloadSha
                    && m_catalogBySource.contains(sourceId)) {
                    m_sourceLoadedAtMs.insert(sourceId, QDateTime::currentMSecsSinceEpoch());
                    m_loadingSourceIds.remove(sourceId);
                    updateCatalogLoadingState();
                    processCatalogLoadQueue();
                    return;
                }
                if (!payloadSha.isEmpty())
                    m_sourcePayloadSha.insert(sourceId, payloadSha);

                // Prepare off the UI thread (same as disk/plugin paths).
                auto* watcher = new QFutureWatcher<QVector<CatalogEntry>>(this);
                m_inFlightPluginCatalogWatchers.append(watcher);
                const auto prepare = m_hooks.prepareEntry;
                connect(watcher, &QFutureWatcher<QVector<CatalogEntry>>::finished, this,
                        [this, watcher, sourceId]() {
                            m_inFlightPluginCatalogWatchers.removeAll(watcher);
                            // takeResult() moves the vector out of the future. result() would
                            // leave a second reference behind, and normalizing the entries
                            // below would then deep-copy the whole 125k-row catalog.
                            QVector<CatalogEntry> prepared = watcher->future().takeResult();
                            watcher->deleteLater();
                            storeCatalogForSource(sourceId, std::move(prepared),
                                                  /*prepareEntries=*/false);
                            processCatalogLoadQueue();
                        });
                watcher->setFuture(QtConcurrent::run(
                    [entries = std::move(entries), sourceId, prepare]() mutable {
                        prepareCatalogRows(entries, sourceId, prepare);
                        return entries;
                    }));
            });
    connect(m_loader, &CatalogFeedLoader::feedNotModified, this,
            [this](const QString& sourceId) {
                m_catalogHttpLoadActive = false;
                m_sourceLoadedAtMs.insert(sourceId, QDateTime::currentMSecsSinceEpoch());
                m_loadingSourceIds.remove(sourceId);
                updateCatalogLoadingState();
                processCatalogLoadQueue();
            });
    connect(m_loader, &CatalogFeedLoader::feedFailed, this,
            [this](const QString& sourceId, const QString& error) {
                m_catalogHttpLoadActive = false;
                m_loadingSourceIds.remove(sourceId);
                dropCatalogPreview();
                if (m_activeSourceIds.contains(sourceId) && !m_catalogBySource.contains(sourceId)) {
                    emit noticeRequested(
                        QCoreApplication::translate("Core", "Catalog error: %1").arg(error));
                }
                if (m_activeSourceIds.contains(sourceId))
                    rebuildMergedCatalog();
                else
                    updateCatalogLoadingState();
                processCatalogLoadQueue();
            });
    connect(m_probeLoader, &CatalogFeedLoader::feedCountLoaded, this,
            [this](const QString& tag, int count) {
                if (!tag.startsWith(QStringLiteral("count:")))
                    return;
                const QString sourceId = tag.mid(6);
                m_catalogCounts.insert(sourceId, count);
                emit catalogCountsChanged();
                if (m_activeSourceIds.contains(sourceId) && !m_catalogBySource.contains(sourceId))
                    requestCatalogLoad(sourceId);
                startNextCatalogPrefetch();
            });
    connect(m_probeLoader, &CatalogFeedLoader::feedFailed, this,
            [this](const QString& tag, const QString&) {
                if (!tag.startsWith(QStringLiteral("count:")))
                    return;
                m_catalogCounts.insert(tag.mid(6), -1);
                emit catalogCountsChanged();
                startNextCatalogPrefetch();
            });
}

bool CatalogController::catalogLoading() const
{
    // Prefetch count watchers share m_inFlightPluginCatalogWatchers but must not
    // keep the catalog chrome stuck on "Loading…" after games are already shown.
    return !m_loadingSourceIds.isEmpty() || m_catalogHttpLoadActive;
}
QString CatalogController::catalogStatus() const { return m_catalogStatus; }
QString CatalogController::activeCatalogSourceId() const { return m_activeSourceIds.value(0); }
QStringList CatalogController::activeCatalogSourceIds() const { return m_activeSourceIds; }
int CatalogController::catalogEntryCount(const QString& id) const
{
    // A single-source merge moves the rows out of m_catalogBySource. The saved
    // count remains the source total even while that vector is empty.
    return catalogSourceCount(id, m_catalogCounts, m_catalogBySource);
}
bool CatalogController::isCatalogSourceSelected(const QString& id) const
{
    return m_activeSourceIds.contains(id);
}
const QHash<QString, QVector<CatalogEntry>>& CatalogController::catalogsBySource() const
{
    return m_catalogBySource;
}

QString CatalogController::normalizeTitleKey(const QString& title)
{
    return compactSearchText(title);
}

QString CatalogController::offerGroupKey(const CatalogEntry& entry)
{
    if (!entry.steamAppId.trimmed().isEmpty())
        return QStringLiteral("steam:%1").arg(entry.steamAppId.trimmed());
    const QString titleKey = normalizeTitleKey(entry.title);
    if (!titleKey.isEmpty())
        return QStringLiteral("title:%1").arg(titleKey);
    return QStringLiteral("id:%1").arg(entry.id);
}

int CatalogController::showcaseScore(const CatalogEntry& entry)
{
    int score = 0;
    if (!entry.coverUrl.isEmpty() || !entry.remoteCoverUrl.isEmpty())
        score += 100;
    if (!entry.steamAppId.isEmpty())
        score += 50;
    if (!entry.description.isEmpty())
        score += 20;
    if (entry.sourceId.contains(QStringLiteral("steam"), Qt::CaseInsensitive))
        score += 10;
    if (entry.releaseDay > 0)
        score += qMin(30, int(entry.releaseDay / 30));
    if (entry.sizeBytes > 0)
        score += 5;
    return score;
}

bool CatalogController::isSourceCacheFresh(const QString& sourceId) const
{
    if (!m_catalogBySource.contains(sourceId))
        return false;
    if (catalogCacheHasPollutedIds(m_catalogBySource.value(sourceId)))
        return false;
    const qint64 loadedAt = m_sourceLoadedAtMs.value(sourceId, 0);
    if (loadedAt <= 0)
        return false;
    return (QDateTime::currentMSecsSinceEpoch() - loadedAt) < kCatalogCacheTtlMs;
}

void CatalogController::refreshStaleSources()
{
    for (const QString& sourceId : m_activeSourceIds) {
        if (!m_catalogBySource.contains(sourceId))
            continue;
        if (isSourceCacheFresh(sourceId))
            continue;
        if (m_loadingSourceIds.contains(sourceId))
            continue;
        // Soft revalidate — hard refresh freezes the UI on huge catalogs.
        revalidateCatalogSource(sourceId);
    }
}

void CatalogController::normalizeCatalogSourceIds(QVector<CatalogEntry>& entries,
                                                  const QString& sourceId)
{
    for (CatalogEntry& entry : entries) {
        entry.sourceId = sourceId;
        entry.id = repairCatalogEntryId(entry.id);
    }
}

void CatalogController::storeCatalogForSource(const QString& sourceId, QVector<CatalogEntry> entries,
                                              bool prepareEntries)
{
    arachnel::logBreadcrumb(QStringLiteral("catalog.store"),
                            QStringLiteral("%1 n=%2").arg(sourceId).arg(entries.size()));
    normalizeCatalogSourceIds(entries, sourceId);
    if (prepareEntries) {
        for (CatalogEntry& entry : entries) {
            // prepareEntry (metadata) calls prepareCatalogEntry; otherwise prepare once here.
            if (m_hooks.prepareEntry)
                m_hooks.prepareEntry(entry);
            else
                prepareCatalogEntry(entry);
        }
    }
    m_catalogBySource.insert(sourceId, std::move(entries));
    m_sourceLoadedAtMs.insert(sourceId, QDateTime::currentMSecsSinceEpoch());
    m_catalogCounts.insert(sourceId, m_catalogBySource.value(sourceId).size());
    emit catalogCountsChanged();
    m_loadingSourceIds.remove(sourceId);
    if (m_activeSourceIds.contains(sourceId))
        rebuildMergedCatalog();
    else
        updateCatalogLoadingState();
}

void CatalogController::commitCatalogLoad(const QString& sourceId, QVector<CatalogEntry> entries)
{
    storeCatalogForSource(sourceId, std::move(entries));
}

void CatalogController::ensureActiveSourceCatalogs()
{
    QStringList enabledActiveIds;
    enabledActiveIds.reserve(m_activeSourceIds.size());
    for (const QString& sourceId : m_activeSourceIds) {
        const SourcePluginInfo* source = m_sources->pluginById(sourceId);
        if (source && source->enabled)
            enabledActiveIds.append(sourceId);
    }

    if (enabledActiveIds.isEmpty()) {
        if (m_catalog && m_catalog->count() > 0)
            rebuildMergedCatalog();
        return;
    }

    const bool multiSource = enabledActiveIds.size() > 1;
    for (const QString& sourceId : enabledActiveIds) {
        const bool inBySource = m_catalogBySource.contains(sourceId);
        const bool bySourceEmpty = inBySource && m_catalogBySource.value(sourceId).isEmpty();
        // Single-source catalogs evacuate into m_mergedCache and leave an empty
        // bySource row. That's loaded, not missing.
        if (!inBySource) {
            if (!multiSource && m_mergedCache && !m_mergedCache->isEmpty()
                && m_sourceLoadedAtMs.contains(sourceId))
                continue;
            rebuildMergedCatalog();
            return;
        }
        if (multiSource && bySourceEmpty) {
            rebuildMergedCatalog();
            return;
        }
    }
}

void CatalogController::rebuildMergedCatalog()
{
    if (m_activeSourceIds.isEmpty()) {
        ++m_mergeGeneration;
        m_installOffers.clear();
        m_entryIdToOfferGroup.clear();
        if (m_mergedCacheLock) {
            QWriteLocker locker(m_mergedCacheLock);
            m_mergedCache->clear();
        } else {
            m_mergedCache->clear();
        }
        m_catalog->clear();
        if (m_hooks.rebuildIdIndex)
            m_hooks.rebuildIdIndex();
        if (m_hooks.rebuildGenres)
            m_hooks.rebuildGenres();
        setCatalogStatus({});
        updateCatalogLoadingState();
        return;
    }

    QStringList enabledActiveIds;
    enabledActiveIds.reserve(m_activeSourceIds.size());
    for (const QString& sourceId : m_activeSourceIds) {
        const SourcePluginInfo* source = m_sources->pluginById(sourceId);
        if (source && source->enabled)
            enabledActiveIds.append(sourceId);
    }
    const bool multiSource = enabledActiveIds.size() > 1;

    // Kick loads for missing sources on the UI thread; heavy merge runs off-thread.
    // Empty bySource rows after a single-source evacuate must reload when multi-source.
    for (const QString& sourceId : enabledActiveIds) {
        const bool missing = !m_catalogBySource.contains(sourceId);
        const bool evacuated =
            multiSource && m_catalogBySource.contains(sourceId)
            && m_catalogBySource.value(sourceId).isEmpty();
        if (evacuated) {
            m_catalogBySource.remove(sourceId);
            m_sourceLoadedAtMs.remove(sourceId);
        }
        if ((missing || evacuated) && !m_loadingSourceIds.contains(sourceId))
            requestCatalogLoad(sourceId);
    }

    QStringList loadedSourceIds;
    loadedSourceIds.reserve(enabledActiveIds.size());
    for (const QString& sourceId : enabledActiveIds) {
        if (!m_catalogBySource.contains(sourceId))
            continue;
        if (m_catalogBySource.value(sourceId).isEmpty())
            continue;
        loadedSourceIds.append(sourceId);
    }

    // Evacuate only when a single enabled source is configured. If another plugin is
    // still loading, moving the first catalog out of bySource drops it from later merges
    // and install offers stay single-source (Steam only, FreeTP gone).
    if (!multiSource && loadedSourceIds.size() == 1) {
        const QString sourceId = loadedSourceIds.first();
        QVector<CatalogEntry> local;
        {
            const auto it = m_catalogBySource.find(sourceId);
            if (it != m_catalogBySource.end() && !it.value().isEmpty()) {
                local = std::move(it.value());
                it.value() = QVector<CatalogEntry>();
            }
        }
        if (local.isEmpty()) {
            // Already evacuated into m_mergedCache — only refresh filter/status.
            if (m_mergedCache && !m_mergedCache->isEmpty()
                && m_sourceLoadedAtMs.contains(sourceId)) {
                ++m_mergeGeneration;
                if (m_hooks.rebuildGenres)
                    m_hooks.rebuildGenres();
                if (m_hooks.applyFilter)
                    m_hooks.applyFilter(m_activeQuery);
                const SourcePluginInfo* source = m_sources->pluginById(sourceId);
                const int catalogTotal =
                    m_mergedCache ? m_mergedCache->size() : (m_catalog ? m_catalog->count() : 0);
                setCatalogStatus(QCoreApplication::translate("Core", "%1 · %2 games")
                                     .arg(source ? source->name : sourceId)
                                     .arg(catalogTotal));
                updateCatalogLoadingState();
            }
            return;
        }
        const quint64 generation = ++m_mergeGeneration;
        applyMergedCatalogResult(generation, std::move(local), {}, {});
        return;
    }

    if (loadedSourceIds.isEmpty())
        return;

    struct MergeResult {
        QVector<CatalogEntry> merged;
        QHash<QString, QVector<CatalogEntry>> installOffers;
        QHash<QString, QString> entryIdToOfferGroup;
    };

    const quint64 generation = ++m_mergeGeneration;
    const QStringList activeSourceIds = m_activeSourceIds;
    QHash<QString, QVector<CatalogEntry>> bySource;
    bySource.reserve(loadedSourceIds.size());
    for (const QString& sourceId : loadedSourceIds)
        bySource.insert(sourceId, m_catalogBySource.value(sourceId));

    QSet<QString> enabledIds(loadedSourceIds.begin(), loadedSourceIds.end());

    auto* watcher = new QFutureWatcher<MergeResult>(this);
    connect(watcher, &QFutureWatcher<MergeResult>::finished, this,
            [this, watcher, generation]() {
                MergeResult result = watcher->future().takeResult();
                watcher->deleteLater();
                applyMergedCatalogResult(generation, std::move(result.merged),
                                         std::move(result.installOffers),
                                         std::move(result.entryIdToOfferGroup));
            });
    watcher->setFuture(QtConcurrent::run(
        [bySource = std::move(bySource), activeSourceIds, enabledIds]() -> MergeResult {
            MergeResult out;
            QHash<QString, QVector<CatalogEntry>> groups;
            QStringList groupOrder;

            // Steam rows key by app id; FreeTP often has no steamAppId yet and keys by title.
            // Map title → steam:* so "The Forest" from both sources becomes one card.
            QHash<QString, QString> titleToSteamKey;
            for (const QString& sourceId : activeSourceIds) {
                if (!enabledIds.contains(sourceId))
                    continue;
                const auto it = bySource.constFind(sourceId);
                if (it == bySource.cend())
                    continue;
                for (const CatalogEntry& entry : it.value()) {
                    const QString appId = entry.steamAppId.trimmed();
                    if (appId.isEmpty())
                        continue;
                    const QString titleKey = normalizeTitleKey(entry.title);
                    if (titleKey.isEmpty())
                        continue;
                    titleToSteamKey.insert(titleKey, QStringLiteral("steam:%1").arg(appId));
                }
            }

            for (const QString& sourceId : activeSourceIds) {
                if (!enabledIds.contains(sourceId))
                    continue;
                const auto it = bySource.constFind(sourceId);
                if (it == bySource.cend())
                    continue;
                for (const CatalogEntry& entry : it.value()) {
                    CatalogEntry copy = entry;
                    copy.id = repairCatalogEntryId(copy.id);
                    QString key = offerGroupKey(copy);
                    if (key.startsWith(QLatin1String("title:"))) {
                        const QString steamKey =
                            titleToSteamKey.value(normalizeTitleKey(copy.title));
                        if (!steamKey.isEmpty())
                            key = steamKey;
                    }
                    if (!groups.contains(key))
                        groupOrder.append(key);
                    groups[key].append(std::move(copy));
                }
            }

            out.merged.reserve(groups.size());
            for (const QString& key : groupOrder) {
                QVector<CatalogEntry> offers = groups.take(key);
                if (offers.isEmpty())
                    continue;

                QVector<CatalogEntry> uniqueOffers;
                QSet<QString> seenSources;
                for (CatalogEntry& offer : offers) {
                    if (seenSources.contains(offer.sourceId))
                        continue;
                    seenSources.insert(offer.sourceId);
                    uniqueOffers.append(std::move(offer));
                }
                offers = std::move(uniqueOffers);

                int bestIdx = 0;
                int bestScore = showcaseScore(offers.first());
                for (int i = 1; i < offers.size(); ++i) {
                    const int score = showcaseScore(offers.at(i));
                    if (score > bestScore) {
                        bestScore = score;
                        bestIdx = i;
                    }
                }
                CatalogEntry showcase = offers.at(bestIdx);
                // Keep showcase.id from the winning offer. Never swap in another offer's id -
                // that produced Frankenstein cards (Car Mechanic art + Undying Flower entryId).
                // Only fill missing fields from peers with the same normalized title.
                const QString showcaseTitleKey = normalizeTitleKey(showcase.title);
                for (const CatalogEntry& offer : offers) {
                    if (normalizeTitleKey(offer.title) != showcaseTitleKey)
                        continue;
                    if (showcase.remoteCoverUrl.isEmpty() && !offer.remoteCoverUrl.isEmpty())
                        showcase.remoteCoverUrl = offer.remoteCoverUrl;
                    if (showcase.coverUrl.isEmpty() && !offer.coverUrl.isEmpty())
                        showcase.coverUrl = offer.coverUrl;
                    if (showcase.steamAppId.isEmpty() && !offer.steamAppId.isEmpty())
                        showcase.steamAppId = offer.steamAppId;
                }

                out.entryIdToOfferGroup.insert(showcase.id, key);
                for (const CatalogEntry& offer : offers)
                    out.entryIdToOfferGroup.insert(offer.id, key);

                // Multi-source only — single-offer groups use the showcase row.
                if (offers.size() > 1)
                    out.installOffers.insert(key, std::move(offers));

                out.merged.append(std::move(showcase));
            }
            return out;
        }));
}

void CatalogController::applyMergedCatalogResult(
    quint64 generation, QVector<CatalogEntry> merged,
    QHash<QString, QVector<CatalogEntry>> installOffers,
    QHash<QString, QString> entryIdToOfferGroup, bool preview)
{
    if (generation != m_mergeGeneration)
        return;
    if (!preview && m_previewActive) {
        m_previewActive = false;
        emit catalogPartialChanged();
    }

    m_installOffers = std::move(installOffers);
    m_entryIdToOfferGroup = std::move(entryIdToOfferGroup);

    {
        if (m_mergedCacheLock) {
            QWriteLocker locker(m_mergedCacheLock);
            *m_mergedCache = std::move(merged);
        } else {
            *m_mergedCache = std::move(merged);
        }
    }
    if (m_hooks.cacheReplaced)
        m_hooks.cacheReplaced();

    int enabledActiveCount = 0;
    QString singleEnabledId;
    bool waitingOnPeer = false;
    for (const QString& sourceId : m_activeSourceIds) {
        const SourcePluginInfo* source = m_sources->pluginById(sourceId);
        if (!source || !source->enabled)
            continue;
        ++enabledActiveCount;
        if (singleEnabledId.isEmpty())
            singleEnabledId = sourceId;
        if (m_loadingSourceIds.contains(sourceId))
            waitingOnPeer = true;
    }

    // Another enabled source is still downloading - don't push a partial catalog into
    // QML (freetp 2k then steamidra 100k reset was crashing GridView / Qt6QmlMeta).
    if (waitingOnPeer && !preview) {
        // Cache already swapped above - drop stale visibles and rebuild the id index so
        // cover/metadata lookups don't use indices from the previous layout.
        if (m_catalog)
            m_catalog->setVisibleIndicesPresorted({});
        if (m_hooks.rebuildIdIndex)
            m_hooks.rebuildIdIndex();
        updateCatalogLoadingState();
        return;
    }

    // Drop stale visible rows before async filter - old indices point at the previous
    // cache layout and GridView can crash if it binds through a full model reset later.
    if (m_catalog)
        m_catalog->setVisibleIndicesPresorted({});

    if (m_hooks.mergedEntriesReady)
        m_hooks.mergedEntriesReady(*m_mergedCache, m_activeSourceIds, m_activeQuery);

    if (!preview && enabledActiveCount == 1 && !singleEnabledId.isEmpty()) {
        const auto it = m_catalogBySource.find(singleEnabledId);
        if (it != m_catalogBySource.end() && !it.value().isEmpty())
            it.value() = QVector<CatalogEntry>();
    }

    if (m_hooks.rebuildIdIndex)
        m_hooks.rebuildIdIndex();
    if (m_hooks.rebuildGenres)
        m_hooks.rebuildGenres();
    if (m_hooks.applyFilter)
        m_hooks.applyFilter(m_activeQuery);
    if (m_hooks.warmCovers)
        m_hooks.warmCovers();

    if (preview) {
        updateCatalogLoadingState();
        return;
    }

    const int catalogTotal = m_mergedCache ? m_mergedCache->size() : (m_catalog ? m_catalog->count() : 0);
    if (enabledActiveCount == 1) {
        const SourcePluginInfo* source = m_sources->pluginById(singleEnabledId);
        setCatalogStatus(QCoreApplication::translate("Core", "%1 · %2 games")
                             .arg(source ? source->name : singleEnabledId)
                             .arg(catalogTotal));
    } else {
        setCatalogStatus(QCoreApplication::translate("Core", "%1 sources · %2 games")
                             .arg(enabledActiveCount)
                             .arg(catalogTotal));
    }
    updateCatalogLoadingState();
    if (m_hooks.catalogReady)
        m_hooks.catalogReady();
}

void CatalogController::applyCatalogPreview(const QString& sourceId, QVector<CatalogEntry> entries)
{
    // Only while the first load is still running and nothing is on screen yet, and only for a
    // single active source (a multi-source merge needs every source).
    if (entries.isEmpty() || !m_loadingSourceIds.contains(sourceId)
        || m_catalogBySource.contains(sourceId) || !m_mergedCache || !m_mergedCache->isEmpty()) {
        return;
    }
    int enabledActive = 0;
    for (const QString& id : m_activeSourceIds) {
        const SourcePluginInfo* source = m_sources->pluginById(id);
        if (source && source->enabled)
            ++enabledActive;
    }
    if (enabledActive != 1 || !m_activeSourceIds.contains(sourceId))
        return;

    normalizeCatalogSourceIds(entries, sourceId);
    m_previewActive = true;
    const quint64 generation = ++m_mergeGeneration;
    applyMergedCatalogResult(generation, std::move(entries), {}, {}, /*preview=*/true);
    emit catalogPartialChanged();
}

void CatalogController::dropCatalogPreview()
{
    if (!m_previewActive)
        return;
    m_previewActive = false;
    ++m_mergeGeneration;
    if (m_mergedCacheLock) {
        QWriteLocker locker(m_mergedCacheLock);
        m_mergedCache->clear();
    } else {
        m_mergedCache->clear();
    }
    m_catalog->clear();
    if (m_hooks.rebuildIdIndex)
        m_hooks.rebuildIdIndex();
    if (m_hooks.rebuildGenres)
        m_hooks.rebuildGenres();
    emit catalogPartialChanged();
}

QVariantList CatalogController::installOffersForEntry(const QString& entryId) const
{
    QVariantList out;
    const auto appendOffer = [&](const CatalogEntry& offer) {
        QVariantMap row;
        row.insert(QStringLiteral("entryId"), offer.id);
        row.insert(QStringLiteral("sourceId"), offer.sourceId);
        row.insert(QStringLiteral("sourceName"), m_sources->nameForId(offer.sourceId));
        row.insert(QStringLiteral("title"), offer.title);
        row.insert(QStringLiteral("sizeBytes"), offer.sizeBytes);
        const QString sizeLabel =
            offer.sizeLabel.isEmpty() ? formatSizeLabelBytes(offer.sizeBytes) : offer.sizeLabel;
        row.insert(QStringLiteral("sizeLabel"), sizeLabel);
        out.append(row);
    };

    const QString groupKey = m_entryIdToOfferGroup.value(entryId);
    if (!groupKey.isEmpty()) {
        const QVector<CatalogEntry> offers = m_installOffers.value(groupKey);
        if (!offers.isEmpty()) {
            for (const CatalogEntry& offer : offers)
                appendOffer(offer);
            return out;
        }
    }

    // Single-offer: showcase row from merged cache.
    if (!m_mergedCache)
        return out;
    const auto findMerged = [&]() {
        for (const CatalogEntry& entry : *m_mergedCache) {
            if (entry.id == entryId) {
                appendOffer(entry);
                return;
            }
        }
    };
    if (m_mergedCacheLock) {
        QReadLocker locker(m_mergedCacheLock);
        findMerged();
    } else {
        findMerged();
    }
    return out;
}

std::optional<CatalogEntry> CatalogController::resolveInstallOffer(const QString& entryId,
                                                                   const QString& sourceId) const
{
    const QString groupKey = m_entryIdToOfferGroup.value(entryId);
    if (!groupKey.isEmpty()) {
        const QVector<CatalogEntry> offers = m_installOffers.value(groupKey);
        for (const CatalogEntry& offer : offers) {
            if (offer.sourceId == sourceId)
                return offer;
        }
        if (sourceId.isEmpty() && !offers.isEmpty())
            return offers.first();
    }

    if (!m_mergedCache)
        return std::nullopt;
    const auto findMerged = [&]() -> std::optional<CatalogEntry> {
        for (const CatalogEntry& entry : *m_mergedCache) {
            if (entry.id != entryId)
                continue;
            if (sourceId.isEmpty() || entry.sourceId == sourceId)
                return entry;
        }
        return std::nullopt;
    };
    if (m_mergedCacheLock) {
        QReadLocker locker(m_mergedCacheLock);
        return findMerged();
    }
    return findMerged();
}

const CatalogEntry* CatalogController::entryByIdDeep(const QString& entryId) const
{
    if (entryId.isEmpty())
        return nullptr;
    const QString resolved = repairCatalogEntryId(entryId);

    auto matchId = [&](const CatalogEntry& entry) {
        return entry.id == resolved || entry.id == entryId;
    };

    // Prefer install-offer snapshots: they keep FreeTP magnets/addons when steamidra is showcase.
    const QString groupKey = m_entryIdToOfferGroup.value(resolved);
    const QString groupKeyAlt =
        groupKey.isEmpty() && entryId != resolved ? m_entryIdToOfferGroup.value(entryId)
                                                  : QString();
    for (const QString& key : {groupKey, groupKeyAlt}) {
        if (key.isEmpty())
            continue;
        const auto offersIt = m_installOffers.constFind(key);
        if (offersIt == m_installOffers.cend())
            continue;
        for (const CatalogEntry& offer : offersIt.value()) {
            if (matchId(offer))
                return &offer;
        }
    }

    for (auto it = m_catalogBySource.cbegin(); it != m_catalogBySource.cend(); ++it) {
        for (const CatalogEntry& entry : it.value()) {
            if (matchId(entry))
                return &entry;
        }
    }
    return nullptr;
}

void CatalogController::requestCatalogLoad(const QString& sourceId)
{
    if (sourceId.isEmpty())
        return;
    if (m_catalogBySource.contains(sourceId)) {
        if (isSourceCacheFresh(sourceId))
            return;
        // Stale or polluted — drop and reload.
        m_catalogBySource.remove(sourceId);
        m_sourceLoadedAtMs.remove(sourceId);
    }
    if (m_loadingSourceIds.contains(sourceId)) {
        if (!m_catalogLoadQueue.contains(sourceId))
            m_catalogLoadQueue.append(sourceId);
        return;
    }

    m_loadingSourceIds.insert(sourceId);
    updateCatalogLoadingState();
    if (m_pluginHost && m_pluginHost->hasPlugin(sourceId)) {
        loadCatalogSourceNow(sourceId);
        return;
    }
    if (!m_catalogLoadQueue.contains(sourceId))
        m_catalogLoadQueue.append(sourceId);
    processCatalogLoadQueue();
}

void CatalogController::processCatalogLoadQueue()
{
    if (m_catalogHttpLoadActive)
        return;
    while (!m_catalogLoadQueue.isEmpty()) {
        const QString sourceId = m_catalogLoadQueue.takeFirst();
        if (isSourceCacheFresh(sourceId))
            continue;
        if (m_catalogBySource.contains(sourceId)) {
            m_catalogBySource.remove(sourceId);
            m_sourceLoadedAtMs.remove(sourceId);
        }
        if (m_loadingSourceIds.contains(sourceId) && m_pluginHost
            && m_pluginHost->hasPlugin(sourceId)) {
            return;
        }
        loadCatalogSourceNow(sourceId);
        return;
    }
    updateCatalogLoadingState();
}

void CatalogController::loadCatalogSourceNow(const QString& sourceId)
{
    struct DiskCatalogLoad {
        QVector<CatalogEntry> entries;
        QByteArray payloadSha;
        QByteArray etag;
        qint64 savedAtMs = 0; // when the disk cache was last written (0 = unknown)
        bool hadDiskPayload = false;
    };

    // Nothing on disk (first start): go straight to the network path. The disk worker below would
    // only report "nothing here" back to the UI thread, which may be busy loading QML.
    if (!m_catalogBySource.contains(sourceId) && !CatalogSnapshot::exists(sourceId)
        && !CatalogDiskCache::loadPayload(sourceId, nullptr, nullptr)) {
        loadCatalogSourceNowFromNetwork(sourceId);
        return;
    }

    // Fast path: read+parse disk cache on a worker (not the UI thread), then revalidate.
    if (!m_catalogBySource.contains(sourceId)) {
        auto* watcher = new QFutureWatcher<DiskCatalogLoad>(this);
        m_inFlightPluginCatalogWatchers.append(watcher);
        const auto prepare = m_hooks.prepareEntry;
        // Keys written by the catalog-source path end with the plugin version.
        const QByteArray expectedKeySuffix =
            m_pluginHost ? pluginCatalogSourceKeySuffix(*m_pluginHost, sourceId) : QByteArray();
        connect(watcher, &QFutureWatcher<DiskCatalogLoad>::finished, this,
                [this, watcher, sourceId]() {
                    m_inFlightPluginCatalogWatchers.removeAll(watcher);
                    DiskCatalogLoad loaded = watcher->future().takeResult();
                    watcher->deleteLater();
                    if (!loaded.hadDiskPayload) {
                        // Fall through to plugin/network on the UI thread.
                        loadCatalogSourceNowFromNetwork(sourceId);
                        return;
                    }
                    if (!loaded.entries.isEmpty()) {
                        if (!loaded.payloadSha.isEmpty())
                            m_sourcePayloadSha.insert(sourceId, loaded.payloadSha);
                        storeCatalogForSource(sourceId, std::move(loaded.entries),
                                              /*prepareEntries=*/false);
                        // The disk cache is shown immediately; if it is older than the TTL, fetch
                        // fresh data in the background (this used to happen as a side effect of
                        // the count prefetch, which parsed the whole catalog a second time).
                        const bool stale = loaded.savedAtMs <= 0
                            || QDateTime::currentMSecsSinceEpoch() - loaded.savedAtMs
                                >= kCatalogCacheTtlMs;
                        if (stale && !m_loadingSourceIds.contains(sourceId))
                            revalidateCatalogSource(sourceId, loaded.etag);
                    }
                });
        watcher->setFuture(QtConcurrent::run([sourceId, prepare, expectedKeySuffix]() -> DiskCatalogLoad {
            DiskCatalogLoad out;
            QByteArray etag;
            QVector<CatalogEntry> entries;

            // A key from another plugin build / loading path is still a correct snapshot of what
            // it was written for, so show it right away - but report it stale so the background
            // revalidation replaces it with the current plugin's output.
            const QByteArray earlyKey = CatalogDiskCache::storedPayloadKey(sourceId);
            const bool sourceKey = earlyKey.contains('|');
            const bool keyFromOtherBuild = !earlyKey.isEmpty()
                && (sourceKey != !expectedKeySuffix.isEmpty()
                    || (sourceKey && !earlyKey.endsWith(expectedKeySuffix)));

            // Warm start: a snapshot written for exactly this payload skips reading, hashing and
            // parsing ~70 MB of JSON. Any mismatch falls through to the JSON path below.
            const QByteArray storedKey = CatalogDiskCache::storedPayloadKey(sourceId);
            if (!storedKey.isEmpty()
                && CatalogSnapshot::load(sourceId, storedKey, &entries)) {
                CatalogDiskCache::loadPayload(sourceId, nullptr, &etag, &out.savedAtMs);
                out.hadDiskPayload = true;
                out.etag = etag;
                out.payloadSha = storedKey;
            } else {
                entries.clear();
                QByteArray payload;
                if (!CatalogDiskCache::loadPayload(sourceId, &payload, &etag, &out.savedAtMs)
                    || payload.isEmpty())
                    return out;
                out.hadDiskPayload = true;
                out.etag = etag;
                out.payloadSha = CatalogDiskCache::payloadFingerprint(payload);
                if (out.payloadSha != storedKey)
                    CatalogDiskCache::setStoredPayloadKey(sourceId, out.payloadSha);
                // Plugin JSON uses schema + entries[]; parseCatalogFeed treats "entries" as Ryuu
                // and used to drop FreeTP magnets. Prefer the plugin parser when schema matches.
                // Parsing a 70 MB feed just to read its "schema" field doubled the load time and
                // the peak memory. Object keys are written sorted, so the marker sits in the
                // first or last few KB; a false positive only costs the fallback chain below.
                constexpr qsizetype kSchemaProbe = 4096;
                const QByteArray marker("arachnel.plugin.catalog");
                if (payload.left(kSchemaProbe).contains(marker)
                    || payload.right(kSchemaProbe).contains(marker)) {
                    entries = parsePluginCatalogJson(payload, sourceId);
                }
                if (entries.isEmpty())
                    entries = parseCatalogFeed(payload, sourceId);
                if (entries.isEmpty())
                    entries = parsePluginCatalogJson(payload, sourceId);
                payload = QByteArray(); // release the raw feed before entries are post-processed
                // Snapshot the parser output (before the per-entry prepare below).
                if (!entries.isEmpty())
                    CatalogSnapshot::save(sourceId, out.payloadSha, entries);
            }
            prepareCatalogRows(entries, sourceId, prepare);
            out.entries = std::move(entries);
            if (keyFromOtherBuild)
                out.savedAtMs = 0;
            return out;
        }));
        return;
    }

    loadCatalogSourceNowFromNetwork(sourceId);
}

void CatalogController::loadCatalogSourceNowFromNetwork(const QString& sourceId)
{
    if (m_pluginHost) {
        if (m_pluginHost->hasPlugin(sourceId)) {
            auto* watcher = new QFutureWatcher<PluginCatalogLoad>(this);
            m_inFlightPluginCatalogWatchers.append(watcher);
            const auto prepare = m_hooks.prepareEntry;
            connect(watcher, &QFutureWatcher<PluginCatalogLoad>::finished, this,
                    [this, watcher, sourceId]() {
                        m_inFlightPluginCatalogWatchers.removeAll(watcher);
                        PluginCatalogLoad loaded = watcher->future().takeResult();
                        watcher->deleteLater();
                        if (!loaded.payloadSha.isEmpty()
                            && m_sourcePayloadSha.value(sourceId) == loaded.payloadSha
                            && loaded.entries.isEmpty()) {
                            m_sourceLoadedAtMs.insert(sourceId,
                                                      QDateTime::currentMSecsSinceEpoch());
                            m_loadingSourceIds.remove(sourceId);
                            updateCatalogLoadingState();
                            processCatalogLoadQueue();
                            return;
                        }
                        if (!loaded.entries.isEmpty()) {
                            if (!loaded.payloadSha.isEmpty()
                                && m_sourcePayloadSha.value(sourceId) == loaded.payloadSha
                                && m_catalogBySource.contains(sourceId)) {
                                m_sourceLoadedAtMs.insert(sourceId,
                                                          QDateTime::currentMSecsSinceEpoch());
                                m_loadingSourceIds.remove(sourceId);
                                updateCatalogLoadingState();
                                processCatalogLoadQueue();
                                return;
                            }
                            if (!loaded.payloadSha.isEmpty())
                                m_sourcePayloadSha.insert(sourceId, loaded.payloadSha);
                            storeCatalogForSource(sourceId, std::move(loaded.entries),
                                                  /*prepareEntries=*/false);
                            return;
                        }
                        const QString url = m_sources->catalogUrlFor(sourceId);
                        if (!url.isEmpty()) {
                            m_catalogHttpLoadActive = true;
                            updateCatalogLoadingState();
                            QByteArray etag;
                            CatalogDiskCache::loadPayload(sourceId, nullptr, &etag);
                            m_loader->loadFeed(QUrl(url), sourceId, etag);
                            return;
                        }
                        m_loadingSourceIds.remove(sourceId);
                        dropCatalogPreview();
                        if (m_activeSourceIds.contains(sourceId)) {
                            emit noticeRequested(QCoreApplication::translate(
                                "Core", "Catalog empty or unavailable: %1")
                                                     .arg(m_sources->nameForId(sourceId)));
                        }
                        rebuildMergedCatalog();
                    });
            PluginHost* host = m_pluginHost;
            const QByteArray expectedSha = m_sourcePayloadSha.value(sourceId);
            // Nothing cached and nothing on screen: show the first rows of the download early.
            PluginSourcePreview previewCb;
            if (!m_catalogBySource.contains(sourceId) && m_mergedCache && m_mergedCache->isEmpty()) {
                previewCb = [self = QPointer<CatalogController>(this), sourceId,
                             prepare](QVector<CatalogEntry> rows) {
                    prepareCatalogRows(rows, sourceId, prepare);
                    if (!self)
                        return;
                    QMetaObject::invokeMethod(
                        self.data(),
                        [self, sourceId, rows = std::move(rows)]() mutable {
                            if (self)
                                self->applyCatalogPreview(sourceId, std::move(rows));
                        },
                        Qt::QueuedConnection);
                };
            }
            watcher->setFuture(QtConcurrent::run([host, sourceId, prepare, expectedSha, previewCb]() {
                return loadPluginCatalogEntries(host, sourceId, expectedSha, prepare, previewCb);
            }));
            return;
        }
    }

    const QString url = m_sources->catalogUrlFor(sourceId);
    if (!url.isEmpty()) {
        m_catalogHttpLoadActive = true;
        updateCatalogLoadingState();
        QByteArray etag;
        CatalogDiskCache::loadPayload(sourceId, nullptr, &etag);
        m_loader->loadFeed(QUrl(url), sourceId, etag);
        return;
    }
    m_loadingSourceIds.remove(sourceId);
    emit noticeRequested(QCoreApplication::translate("Core", "No catalog URL configured for source %1")
                             .arg(sourceId));
    rebuildMergedCatalog();
}

void CatalogController::revalidateCatalogSource(const QString& sourceId, const QByteArray& etag)
{
    Q_UNUSED(etag);
    if (m_pluginHost && m_pluginHost->hasPlugin(sourceId)) {
        auto* watcher = new QFutureWatcher<PluginCatalogLoad>(this);
        m_inFlightPluginCatalogWatchers.append(watcher);
        const auto prepare = m_hooks.prepareEntry;
        const QByteArray expectedSha = m_sourcePayloadSha.value(sourceId);
        connect(watcher, &QFutureWatcher<PluginCatalogLoad>::finished, this,
                [this, watcher, sourceId]() {
                    m_inFlightPluginCatalogWatchers.removeAll(watcher);
                    PluginCatalogLoad loaded = watcher->future().takeResult();
                    watcher->deleteLater();
                    if (!loaded.payloadSha.isEmpty()
                        && m_sourcePayloadSha.value(sourceId) == loaded.payloadSha
                        && loaded.entries.isEmpty()) {
                        m_sourceLoadedAtMs.insert(sourceId, QDateTime::currentMSecsSinceEpoch());
                        return;
                    }
                    if (loaded.entries.isEmpty())
                        return;
                    if (!loaded.payloadSha.isEmpty()
                        && m_sourcePayloadSha.value(sourceId) == loaded.payloadSha) {
                        m_sourceLoadedAtMs.insert(sourceId, QDateTime::currentMSecsSinceEpoch());
                        return;
                    }
                    if (!loaded.payloadSha.isEmpty())
                        m_sourcePayloadSha.insert(sourceId, loaded.payloadSha);
                    storeCatalogForSource(sourceId, std::move(loaded.entries),
                                          /*prepareEntries=*/false);
                });
        PluginHost* host = m_pluginHost;
        watcher->setFuture(QtConcurrent::run([host, sourceId, prepare, expectedSha]() {
                return loadPluginCatalogEntries(host, sourceId, expectedSha, prepare);
            }));
        return;
    }

    const QString url = m_sources->catalogUrlFor(sourceId);
    if (url.isEmpty())
        return;
    // Keep chrome idle when we already showed disk cache; only block UI on cold load.
    if (!m_catalogBySource.contains(sourceId)) {
        m_catalogHttpLoadActive = true;
        m_loadingSourceIds.insert(sourceId);
        updateCatalogLoadingState();
    }
    m_loader->loadFeed(QUrl(url), sourceId, etag);
}

void CatalogController::updateCatalogLoadingState()
{
    emit catalogLoadingChanged(catalogLoading());
    if (m_previewActive)
        emit catalogPartialChanged();
}

void CatalogController::setCatalogStatus(const QString& status)
{
    if (m_catalogStatus == status)
        return;
    m_catalogStatus = status;
    emit catalogStatusChanged(status);
}

void CatalogController::refreshCatalog(const QString& sourceId)
{
    m_catalogBySource.remove(sourceId);
    m_sourceLoadedAtMs.remove(sourceId);
    m_sourcePayloadSha.remove(sourceId);
    m_catalogCounts.remove(sourceId);
    CatalogDiskCache::remove(sourceId);
    CatalogSnapshot::remove(sourceId);
    emit catalogCountsChanged();
    m_loadingSourceIds.remove(sourceId);
    m_catalogLoadQueue.removeAll(sourceId);
    if (m_pluginHost) {
        if (ISourcePlugin* plugin = m_pluginHost->plugin(sourceId))
            plugin->resetCatalogCache();
    }
    if (m_activeSourceIds.contains(sourceId))
        requestCatalogLoad(sourceId);
}

void CatalogController::refreshSelectedCatalogs()
{
    for (const QString& id : m_activeSourceIds)
        refreshCatalog(id);
}

void CatalogController::selectAllEnabledSources()
{
    QStringList enabled;
    for (const SourcePluginInfo& source : m_sources->plugins()) {
        if (source.enabled)
            enabled.append(source.id);
    }
    if (enabled.size() == m_activeSourceIds.size()) {
        const QSet<QString> next(enabled.begin(), enabled.end());
        const QSet<QString> cur(m_activeSourceIds.begin(), m_activeSourceIds.end());
        if (next == cur)
            return;
    }
    m_activeSourceIds = enabled;
    emit activeCatalogSourcesChanged();
    rebuildMergedCatalog();
}

void CatalogController::setActiveCatalogSource(const QString& sourceId)
{
    // Unified catalog mode: selecting a single source still keeps all enabled sources active.
    Q_UNUSED(sourceId);
    selectAllEnabledSources();
}

void CatalogController::toggleCatalogSource(const QString& sourceId)
{
    Q_UNUSED(sourceId);
    selectAllEnabledSources();
}

void CatalogController::applyCatalogSearch(const QString& query)
{
    m_activeQuery = query;
    if (m_hooks.applyFilter)
        m_hooks.applyFilter(query);
}

void CatalogController::pruneDisabledCatalogSources()
{
    selectAllEnabledSources();
}

void CatalogController::selectCatalogSource(const QString& id, const QString& query)
{
    Q_UNUSED(id);
    m_activeQuery = query;
    selectAllEnabledSources();
    if (!query.isEmpty())
        applyCatalogSearch(query);
}

void CatalogController::clearCatalogView()
{
    m_activeSourceIds.clear();
    m_activeQuery.clear();
    {
        if (m_mergedCacheLock) {
            QWriteLocker locker(m_mergedCacheLock);
            m_mergedCache->clear();
        } else {
            m_mergedCache->clear();
        }
    }
    m_catalog->clear();
    m_installOffers.clear();
    m_entryIdToOfferGroup.clear();
    emit activeCatalogSourcesChanged();
    setCatalogStatus({});
    updateCatalogLoadingState();
}

void CatalogController::invalidateSourceCatalog(const QString& id)
{
    m_catalogBySource.remove(id);
    m_sourceLoadedAtMs.remove(id);
    m_sourcePayloadSha.remove(id);
    m_catalogCounts.remove(id);
    emit catalogCountsChanged();
    if (m_activeSourceIds.contains(id))
        rebuildMergedCatalog();
}

void CatalogController::prefetchCatalogCounts()
{
    m_catalogPrefetchQueue.clear();
    for (const SourcePluginInfo& source : m_sources->plugins()) {
        if (!source.enabled || m_catalogBySource.contains(source.id)
            || m_loadingSourceIds.contains(source.id))
            continue;
        m_catalogPrefetchQueue.append(m_pluginHost && m_pluginHost->hasPlugin(source.id)
                                          ? source.id
                                          : QStringLiteral("url:%1").arg(source.id));
    }
    startNextCatalogPrefetch();
}

void CatalogController::prefetchPluginCatalogCount(const QString& sourceId)
{
    // The count prefetch used to sync and fully parse the plugin catalog (~70 MB) just to learn
    // how many games it has, racing the real load. When a disk cache exists, the real load sets
    // the count shortly anyway.
    if (!m_pluginHost || !m_pluginHost->hasPlugin(sourceId) || m_catalogBySource.contains(sourceId)
        || m_loadingSourceIds.contains(sourceId)
        || !CatalogDiskCache::storedPayloadKey(sourceId).isEmpty()
        // The real load of a catalog-source plugin sets the count itself; a prefetch would run
        // the plugin's own download+parse a second time.
        || (pluginCatalogSourceEnabled() && m_pluginHost->pluginHasCatalogSource(sourceId))) {
        startNextCatalogPrefetch();
        return;
    }
    auto* watcher = new QFutureWatcher<QVector<CatalogEntry>>(this);
    m_inFlightPluginCatalogWatchers.append(watcher);
    connect(watcher, &QFutureWatcher<QVector<CatalogEntry>>::finished, this,
            [this, watcher, sourceId]() {
                m_inFlightPluginCatalogWatchers.removeAll(watcher);
                const QVector<CatalogEntry> entries = watcher->result();
                watcher->deleteLater();
                if (!entries.isEmpty() && !m_catalogBySource.contains(sourceId)) {
                    m_catalogBySource.insert(sourceId, entries);
                    m_sourceLoadedAtMs.insert(sourceId, QDateTime::currentMSecsSinceEpoch());
                    m_catalogCounts.insert(sourceId, entries.size());
                    emit catalogCountsChanged();
                }
                startNextCatalogPrefetch();
            });
    PluginHost* host = m_pluginHost;
    watcher->setFuture(QtConcurrent::run([host, sourceId]() {
        return host->loadPluginCatalog(sourceId);
    }));
}

void CatalogController::startNextCatalogPrefetch()
{
    if (m_catalogPrefetchQueue.isEmpty())
        return;
    const QString item = m_catalogPrefetchQueue.takeFirst();
    if (!item.startsWith(QStringLiteral("url:"))) {
        prefetchPluginCatalogCount(item);
        return;
    }
    const QString sourceId = item.mid(4);
    const QString url = m_sources->catalogUrlFor(sourceId);
    if (url.isEmpty()) {
        startNextCatalogPrefetch();
        return;
    }
    m_catalogCounts.insert(sourceId, -1);
    emit catalogCountsChanged();
    m_probeLoader->loadFeed(QUrl(url), QStringLiteral("count:%1").arg(sourceId));
}

void CatalogController::waitForInFlightPluginCatalogLoads(bool waitForNewLoads)
{
    m_catalogPrefetchQueue.clear();
    const auto drain = [this]() {
        while (!m_inFlightPluginCatalogWatchers.isEmpty()
               || !m_drainingPluginCatalogWatchers.isEmpty()) {
            QList<QObject*> watchers = m_inFlightPluginCatalogWatchers;
            watchers.append(m_drainingPluginCatalogWatchers);
            m_inFlightPluginCatalogWatchers.clear();
            m_drainingPluginCatalogWatchers.clear();
            QSet<QObject*> seen;
            for (QObject* obj : watchers) {
                if (!obj || seen.contains(obj))
                    continue;
                seen.insert(obj);
                auto* base = dynamic_cast<QFutureWatcherBase*>(obj);
                if (!base)
                    continue;
                QObject::disconnect(obj, nullptr, this, nullptr);
                base->waitForFinished();
                obj->deleteLater();
            }
        }
    };
    drain();
    if (!m_loadingSourceIds.isEmpty()) {
        m_loadingSourceIds.clear();
        m_catalogHttpLoadActive = false;
        updateCatalogLoadingState();
    }
    // During asynchronous removal the host rechecks after callbacks instead of
    // blocking the UI on work that a synchronous signal may have started.
    if (waitForNewLoads)
        drain();
}

void CatalogController::detachInFlightPluginCatalogLoads()
{
    m_catalogPrefetchQueue.clear();
    const QList<QObject*> watchers = m_inFlightPluginCatalogWatchers;
    m_inFlightPluginCatalogWatchers.clear();
    for (QObject* obj : watchers) {
        QObject::disconnect(obj, nullptr, this, nullptr);
        m_drainingPluginCatalogWatchers.append(obj);
    }
    if (!m_loadingSourceIds.isEmpty()) {
        m_loadingSourceIds.clear();
        m_catalogHttpLoadActive = false;
        updateCatalogLoadingState();
    }
}

bool CatalogController::hasDrainingPluginCatalogLoads()
{
    bool running = false;
    for (auto it = m_drainingPluginCatalogWatchers.begin();
         it != m_drainingPluginCatalogWatchers.end();) {
        auto* base = dynamic_cast<QFutureWatcherBase*>(*it);
        if (!base || base->isFinished()) {
            (*it)->deleteLater();
            it = m_drainingPluginCatalogWatchers.erase(it);
            continue;
        }
        running = true;
        ++it;
    }
    return running;
}

bool CatalogController::hasInFlightPluginCatalogLoads() const
{
    return !m_inFlightPluginCatalogWatchers.isEmpty();
}

} // namespace arachnel::core
