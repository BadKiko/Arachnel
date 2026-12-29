#pragma once

#include "catalog_types.h"

#include <functional>
#include <optional>

#include <QHash>
#include <QList>
#include <QObject>
#include <QReadWriteLock>
#include <QSet>
#include <QStringList>
#include <QVariantList>
#include <QVector>
#include <QtGlobal>

class QTimer;

namespace arachnel::core {

class CatalogFeedLoader;
class CatalogModel;
class PluginHost;
class SourcePluginModel;

// Catalog loading, cache merging, source selection, and count prefetching.
class CatalogController : public QObject
{
    Q_OBJECT

public:
    static constexpr qint64 kCatalogCacheTtlMs = 15 * 60 * 1000;

    struct Hooks {
        std::function<void(CatalogEntry&)> prepareEntry;
        std::function<void(QVector<CatalogEntry>&, const QStringList&, const QString&)> mergedEntriesReady;
        std::function<void()> rebuildIdIndex;
        std::function<void(const QString&)> applyFilter;
        std::function<void()> rebuildGenres;
        /** The merged cache now holds different rows (any size). */
        std::function<void()> cacheReplaced;
        std::function<void()> warmCovers;
        std::function<void()> catalogReady;
    };

    CatalogController(CatalogModel* catalog, SourcePluginModel* sources, PluginHost* pluginHost,
                      QVector<CatalogEntry>* mergedCache, Hooks hooks = {}, QObject* parent = nullptr);

    void setMergedCacheLock(QReadWriteLock* lock) { m_mergedCacheLock = lock; }

    bool catalogLoading() const;
    /** True while the list shows only the first rows of a first-ever download (count is not final). */
    bool catalogPartial() const { return m_previewActive && catalogLoading(); }
    QString catalogStatus() const;
    QString activeCatalogSourceId() const;
    QStringList activeCatalogSourceIds() const;
    int catalogEntryCount(const QString& sourceId) const;
    bool isCatalogSourceSelected(const QString& sourceId) const;
    const QHash<QString, QVector<CatalogEntry>>& catalogsBySource() const;

    void requestCatalogLoad(const QString& sourceId);
    void processCatalogLoadQueue();
    void loadCatalogSourceNow(const QString& sourceId);
    void commitCatalogLoad(const QString& sourceId, QVector<CatalogEntry> entries);
    void storeCatalogForSource(const QString& sourceId, QVector<CatalogEntry> entries,
                               bool prepareEntries = true);
    void rebuildMergedCatalog();
    /** Kick loads for active sources that never landed. No rematch if already merged. */
    void ensureActiveSourceCatalogs();
    void refreshCatalog(const QString& sourceId);
    void refreshSelectedCatalogs();
    void setActiveCatalogSource(const QString& sourceId);
    void toggleCatalogSource(const QString& sourceId);
    void selectAllEnabledSources();
    void applyCatalogSearch(const QString& query);
    void pruneDisabledCatalogSources();
    void selectCatalogSource(const QString& sourceId, const QString& query = {});
    void clearCatalogView();
    void invalidateSourceCatalog(const QString& sourceId);
    void prefetchCatalogCounts();
    /** Block until in-flight plugin->catalog() futures finish (call before unloading DLLs). */
    void waitForInFlightPluginCatalogLoads(bool waitForNewLoads = true);
    bool hasInFlightPluginCatalogLoads() const;
    /**
     * Non-blocking counterpart of waitForInFlightPluginCatalogLoads(): stops the queue and
     * detaches every running plugin catalog load so its result is dropped, but doesn't wait.
     * Poll hasDrainingPluginCatalogLoads() until it is false before unloading the plugin.
     */
    void detachInFlightPluginCatalogLoads();
    bool hasDrainingPluginCatalogLoads();

    /** Install offers for a merged catalog entry (same steamAppId / title across sources). */
    QVariantList installOffersForEntry(const QString& entryId) const;
    /** Resolve a specific source offer (may differ from the merged showcase entry). */
    std::optional<CatalogEntry> resolveInstallOffer(const QString& entryId,
                                                    const QString& sourceId) const;
    /**
     * Find a row by id in install offers or per-source catalogs (not only the merged showcase).
     * Needed for FreeTP add-ons when steamidra won the showcase card.
     */
    const CatalogEntry* entryByIdDeep(const QString& entryId) const;

signals:
    void catalogLoadingChanged(bool loading);
    void catalogPartialChanged();
    void catalogStatusChanged(const QString& status);
    void activeCatalogSourcesChanged();
    void catalogCountsChanged();
    void noticeRequested(const QString& message);

private:
    void updateCatalogLoadingState();
    void setCatalogStatus(const QString& status);
    void prefetchPluginCatalogCount(const QString& sourceId);
    void startNextCatalogPrefetch();
    static void normalizeCatalogSourceIds(QVector<CatalogEntry>& entries, const QString& sourceId);
    bool isSourceCacheFresh(const QString& sourceId) const;
    void refreshStaleSources();
    void revalidateCatalogSource(const QString& sourceId, const QByteArray& etag = {});
    void loadCatalogSourceNowFromNetwork(const QString& sourceId);
    void applyMergedCatalogResult(quint64 generation, QVector<CatalogEntry> merged,
                                  QHash<QString, QVector<CatalogEntry>> installOffers,
                                  QHash<QString, QString> entryIdToOfferGroup, bool preview = false);
    /** First-start preview rows (see PluginSourcePreview); dropped when anything is already shown. */
    void applyCatalogPreview(const QString& sourceId, QVector<CatalogEntry> entries);
    void dropCatalogPreview();
    static QString offerGroupKey(const CatalogEntry& entry);
    static QString normalizeTitleKey(const QString& title);
    static int showcaseScore(const CatalogEntry& entry);

    bool m_previewActive = false;
    CatalogModel* m_catalog = nullptr;
    SourcePluginModel* m_sources = nullptr;
    PluginHost* m_pluginHost = nullptr;
    QVector<CatalogEntry>* m_mergedCache = nullptr;
    QReadWriteLock* m_mergedCacheLock = nullptr;
    Hooks m_hooks;
    CatalogFeedLoader* m_loader = nullptr;
    CatalogFeedLoader* m_probeLoader = nullptr;
    QTimer* m_cacheTtlTimer = nullptr;
    QHash<QString, QVector<CatalogEntry>> m_catalogBySource;
    QHash<QString, qint64> m_sourceLoadedAtMs;
    QHash<QString, QByteArray> m_sourcePayloadSha;
    /** groupKey -> all source offers for that game. */
    QHash<QString, QVector<CatalogEntry>> m_installOffers;
    /** Any known entry id (showcase or offer) -> groupKey. */
    QHash<QString, QString> m_entryIdToOfferGroup;
    QHash<QString, int> m_catalogCounts;
    QStringList m_catalogPrefetchQueue;
    QStringList m_activeSourceIds;
    QStringList m_catalogLoadQueue;
    QSet<QString> m_loadingSourceIds;
    QString m_activeQuery;
    QString m_catalogStatus;
    bool m_catalogHttpLoadActive = false;
    quint64 m_mergeGeneration = 0;
    QList<QObject*> m_inFlightPluginCatalogWatchers;
    QList<QObject*> m_drainingPluginCatalogWatchers;
};

} // namespace arachnel::core
