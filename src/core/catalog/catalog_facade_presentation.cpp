#include "core_controller_impl.h"

#include "catalog_genre_normalize.h"
#include "steam_tag_service.h"
#include "game_quality_service.h"
#include "crash_log.h"

#include <QUrl>
#include <QCoreApplication>
#include <QDate>
#include <QDateTime>
#include <QElapsedTimer>
#include <QWriteLocker>
#include <QHash>
#include <QSet>

#include <algorithm>

namespace arachnel::core {

void CoreController::showNotice(const QString& message, bool addToHistory)
{
    if (message.isEmpty())
        return;
    m_userNotice = message;
    ++m_userNoticeSerial;
    if (addToHistory)
        m_notifications.add(message, notificationKindForMessage(message));
    emit userNoticeChanged();
}

void CoreController::markNotificationsRead()
{
    m_notifications.markAllRead();
}

void CoreController::clearNotifications()
{
    m_notifications.clear();
}

QVariantMap CoreController::gameRuntimeContainerInfo(const QString& gameId) const
{
#if !defined(Q_OS_LINUX)
    (void)gameId;
    return {};
#else
    if (gameId.trimmed().isEmpty() || !m_runtimeDependencyService)
        return {};

    RuntimeEnsureRequest request;
    request.gameId = gameId;
    if (const LibraryGame* game = m_library.gameById(gameId)) {
        request.steamAppId = game->steamAppId;
        request.title = game->title;
        request.installPath = game->installPath;
        request.protonId = game->protonId;
    }
    if (request.steamAppId.isEmpty()) {
        if (const CatalogEntry* entry = findCatalogEntry(gameId))
            request.steamAppId = entry->steamAppId;
    }
    return m_runtimeDependencyService->containerInfoForGame(request);
#endif
}

void CoreController::openGameRuntimeContainer(const QString& gameId)
{
#if !defined(Q_OS_LINUX)
    (void)gameId;
#else
    if (gameId.trimmed().isEmpty() || !m_runtimeDependencyService)
        return;
    RuntimeEnsureRequest request;
    request.gameId = gameId;
    if (const LibraryGame* game = m_library.gameById(gameId)) {
        request.steamAppId = game->steamAppId;
        request.title = game->title;
        request.installPath = game->installPath;
        request.protonId = game->protonId;
    }
    const QVariantMap info = m_runtimeDependencyService->containerInfoForGame(request);
    const QString path = info.value(QStringLiteral("containerPath")).toString();
    if (path.isEmpty())
        return;
    QDir().mkpath(path);
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
#endif
}

const CatalogEntry* CoreController::findCatalogEntry(const QString& entryId) const
{
    const QString resolved = repairCatalogEntryId(entryId);
    const auto cacheIt = m_catalogIdToCacheIndex.constFind(resolved);
    if (cacheIt != m_catalogIdToCacheIndex.cend()) {
        const int idx = cacheIt.value();
        if (idx >= 0 && idx < m_catalogCache.size())
            return &m_catalogCache.at(idx);
    }
    // Non-showcase source rows (FreeTP under a steamidra card) live in offers / bySource.
    if (m_catalogController) {
        if (const CatalogEntry* deep = m_catalogController->entryByIdDeep(resolved))
            return deep;
        if (resolved != entryId) {
            if (const CatalogEntry* deep = m_catalogController->entryByIdDeep(entryId))
                return deep;
        }
    }
    if (const CatalogEntry* found = m_catalog.entryById(resolved))
        return found;
    if (resolved != entryId)
        return m_catalog.entryById(entryId);
    return nullptr;
}

std::optional<CatalogEntry> CoreController::resolveCatalogEntry(const QString& entryId) const
{
    if (const CatalogEntry* found = findCatalogEntry(entryId))
        return *found;

    const LibraryGame* game = m_libraryStore.gameById(entryId);
    if (!game || game->magnetUri.isEmpty())
        return std::nullopt;

    CatalogEntry entry;
    entry.id = game->id;
    entry.title = game->title;
    entry.coverUrl = game->coverUrl;
    entry.sourceId = game->sourceId;
    entry.version = game->version;
    entry.sizeLabel = game->sizeLabel;
    entry.uploadDate = game->uploadDate;
    entry.installKind = game->installKind;
    entry.steamAppId = game->steamAppId;
    entry.magnetUris.append(game->magnetUri);
    if (entry.steamAppId.isEmpty() && game->magnetUri.startsWith(QStringLiteral("steam://app/")))
        entry.steamAppId = game->magnetUri.mid(QStringLiteral("steam://app/").size());
    return entry;
}

const CatalogComponent* CoreController::findCatalogAddon(const CatalogEntry& entry,
                                                         const QString& addonId) const
{
    for (const auto& addon : entry.addons) {
        if (addon.id == addonId)
            return &addon;
    }
    return nullptr;
}

void CoreController::applyCachedMetadata(CatalogEntry& entry) const
{
    if (!entry.coverUrl.startsWith(QStringLiteral("file:"))) {
        const bool http = entry.coverUrl.startsWith(QStringLiteral("http://"), Qt::CaseInsensitive)
                          || entry.coverUrl.startsWith(QStringLiteral("https://"), Qt::CaseInsensitive);
        if (entry.steamAppId.isEmpty() && entry.remoteCoverUrl.isEmpty() && http)
            entry.remoteCoverUrl = entry.coverUrl;
        entry.coverUrl.clear();
    }
    const GameMetadata metadata = m_metadataService->metadataForTitle(entry.title);
    if (!metadata.steamAppId.isEmpty() && entry.steamAppId.isEmpty())
        entry.steamAppId = metadata.steamAppId;
    // Store review counts (SteamTagService) win; per-game numbers differ slightly.
    if (metadata.recommendationsTotal > 0 && entry.reviewRating == 0)
        entry.recommendationsTotal = metadata.recommendationsTotal;
    if (metadata.metacriticScore > 0)
        entry.metacriticScore = metadata.metacriticScore;
    if (metadata.currentPlayers >= 0) {
        entry.currentPlayers = metadata.currentPlayers;
        entry.playersFetchedAt = metadata.playersFetchedAt;
    }
    prepareCatalogEntry(entry);
}

QString CoreController::sourceWebsiteFor(const QString& sourceId) const
{
    if (sourceId == QStringLiteral("freetp"))
        return QStringLiteral("https://freetp.org/");
    // Do not invent a website from catalogUrl (relay / API hosts are not a public source site).
    Q_UNUSED(sourceId);
    return {};
}

void CoreController::applyMetadataToEntry(CatalogEntry& entry,
                                          const GameMetadata& metadata) const
{
    // Full enrich for a single opened game / peek — cold fields OK on one row.
    if (!metadata.description.isEmpty())
        entry.description = metadata.description;
    if (!metadata.genres.isEmpty()) {
        // Keep Ryuu DRM token when Steam store genres replace the catalog string.
        const bool hadDrm = entry.hasDrm
                            || entry.genres.contains(QStringLiteral("DRM"), Qt::CaseInsensitive);
        entry.genres = metadata.genres;
        if (hadDrm && !entry.genres.contains(QStringLiteral("DRM"), Qt::CaseInsensitive)) {
            if (!entry.genres.isEmpty())
                entry.genres += QStringLiteral(", ");
            entry.genres += QStringLiteral("DRM");
        }
    }
    if (!metadata.steamAppId.isEmpty() && entry.steamAppId.isEmpty())
        entry.steamAppId = metadata.steamAppId;
    if (!metadata.sizeLabel.isEmpty())
        entry.sizeLabel = metadata.sizeLabel;
    if (!metadata.trailerUrl.isEmpty())
        entry.trailerUrl = metadata.trailerUrl;
    if (!metadata.trailerThumbnailUrl.isEmpty())
        entry.trailerThumbnailUrl = metadata.trailerThumbnailUrl;
    if (!metadata.screenshotUrls.isEmpty())
        entry.screenshotUrls = metadata.screenshotUrls;
    // Store review counts (SteamTagService) win; per-game numbers differ slightly.
    if (metadata.recommendationsTotal > 0 && entry.reviewRating == 0)
        entry.recommendationsTotal = metadata.recommendationsTotal;
    if (metadata.metacriticScore > 0)
        entry.metacriticScore = metadata.metacriticScore;
    if (!metadata.releaseDate.isEmpty()) {
        const QDate release = QDate::fromString(metadata.releaseDate.left(10), Qt::ISODate);
        if (release.isValid()) {
            entry.releaseDay = release.toJulianDay();
        } else {
            // Steam often uses "1 Jan, 2020" — keep score via prepare only.
            const QDate parsed = QDate::fromString(metadata.releaseDate, QStringLiteral("d MMM, yyyy"));
            if (parsed.isValid())
                entry.releaseDay = parsed.toJulianDay();
        }
    }
    if (metadata.currentPlayers >= 0) {
        entry.currentPlayers = metadata.currentPlayers;
        entry.playersFetchedAt = metadata.playersFetchedAt;
    }
    const quint64 existingGenreBits = catalogEntryGenreBits(entry);
    const quint8 existingPlay = entry.playModeMask;
    prepareCatalogEntry(entry);
    setCatalogEntryGenreBits(entry, catalogEntryGenreBits(entry) | existingGenreBits);
    entry.playModeMask |= existingPlay;
    if (!metadata.description.isEmpty())
        entry.description = metadata.description;
    if (!metadata.screenshotUrls.isEmpty())
        entry.screenshotUrls = metadata.screenshotUrls;
    if (!metadata.trailerUrl.isEmpty())
        entry.trailerUrl = metadata.trailerUrl;
    if (!metadata.trailerThumbnailUrl.isEmpty())
        entry.trailerThumbnailUrl = metadata.trailerThumbnailUrl;
}

void CoreController::syncEntryToCatalogModel(const QString& entryId)
{
    m_catalog.notifyEntryChanged(entryId);
}

InstallKind CoreController::detectInstallKindForEntry(const QString& sourceId,
                                                      const QString& downloadPath) const
{
    if (downloadPath.isEmpty() || !m_installAnalyzer)
        return InstallKind::PortableArchive;

    InstallContext ctx;
    ctx.sourceId = sourceId;
    ctx.downloadPath = downloadPath;
    return m_installAnalyzer->resolveDownload(ctx).analysis.kind;
}

bool CoreController::hasInstallHandlerForPath(const QString& sourceId,
                                              const QString& downloadPath) const
{
    if (downloadPath.isEmpty() || !m_installAnalyzer)
        return false;

    InstallContext ctx;
    ctx.sourceId = sourceId;
    ctx.downloadPath = downloadPath;
    return m_installAnalyzer->resolveDownload(ctx).installerPlugin != nullptr;
}

void CoreController::syncInstallKindProbeSuspension()
{
    if (!m_installKindProbe)
        return;
    m_installKindProbe->setBackgroundProbesEnabled(m_jobs.activeCount() == 0);
}

void CoreController::syncCatalogInstallKind(const QString& entryId, InstallKind kind)
{
    const auto it = m_catalogIdToCacheIndex.constFind(entryId);
    if (it == m_catalogIdToCacheIndex.cend())
        return;
    const int idx = it.value();
    QWriteLocker locker(&m_catalogCacheLock);
    if (idx < 0 || idx >= m_catalogCache.size())
        return;
    CatalogEntry& entry = m_catalogCache[idx];
    if (entry.installKind == kind)
        return;
    entry.installKind = kind;
    locker.unlock();
    syncEntryToCatalogModel(entryId);
}

QString CoreController::trailerSource(const QString& remoteUrl)
{
    if (!m_trailerCache)
        return remoteUrl;
    const QString local = m_trailerCache->localUrlFor(remoteUrl);
    if (!local.isEmpty())
        return local;
    // A stream is never opened from the network (slow start, and closing it mid-load blocks the
    // window): the caller waits for trailerReady after prefetchTrailer.
    return TrailerCache::isHls(remoteUrl) ? QString() : remoteUrl;
}

QString CoreController::trailerPreviewUrl(const QString& remoteUrl) const
{
    // Steam keeps microtrailer.mp4 in the same folder as the HLS / DASH manifests.
    const QUrl url(remoteUrl);
    const QString path = url.path();
    if (url.host() != QStringLiteral("video.akamai.steamstatic.com")
        || !path.startsWith(QStringLiteral("/store_trailers/"))
        || !(path.endsWith(QStringLiteral(".m3u8")) || path.endsWith(QStringLiteral(".mpd"))))
        return remoteUrl;
    QUrl preview(url);
    preview.setPath(path.left(path.lastIndexOf(QLatin1Char('/')) + 1)
                    + QStringLiteral("microtrailer.mp4"));
    return preview.toString();
}

void CoreController::prefetchTrailer(const QString& remoteUrl)
{
    if (m_trailerCache)
        m_trailerCache->prefetch(remoteUrl);
}

void CoreController::requestCatalogCover(const QString& entryId)
{
    if (m_catalogCovers)
        m_catalogCovers->requestCatalogCover(entryId);
}

void CoreController::cancelCatalogCover(const QString& entryId)
{
    if (m_catalogCovers)
        m_catalogCovers->cancelCatalogCover(entryId);
}

void CoreController::invalidateCatalogCover(const QString& entryId)
{
    if (m_catalogCovers)
        m_catalogCovers->invalidateCatalogCover(entryId);
}

void CoreController::requestCatalogHeroCover(const QString& entryId)
{
    if (m_catalogCovers)
        m_catalogCovers->requestCatalogHeroCover(entryId);
}

QString CoreController::catalogHeroCoverUrl(const QString& entryId) const
{
    return m_catalogCovers ? m_catalogCovers->heroCoverUrl(entryId) : QString{};
}

QVariantMap CoreController::coverFetchMetrics() const
{
    QVariantMap out;
    if (m_coverCache)
        out.insert(QStringLiteral("cache"), m_coverCache->statsMap());
    if (m_catalogCovers)
        out.insert(QStringLiteral("coordinator"), m_catalogCovers->statsMap());
    return out;
}

QString CoreController::coverMetricsText() const
{
    return m_catalogCovers ? m_catalogCovers->metricsText() : QStringLiteral("cover n/a");
}

void CoreController::resetCoverFetchMetrics()
{
    if (m_coverCache)
        m_coverCache->resetStats();
    if (m_catalogCovers)
        m_catalogCovers->resetStats();
}

void CoreController::enrichCatalogEntry(const QString& entryId)
{
    const CatalogEntry* entry = findCatalogEntry(entryId);
    if (!entry)
        return;

    m_metadataService->queueFetch(entryId, entry->title, MetadataFetchMode::Full,
                                  m_settings.uiLanguage(), entry->steamAppId);

    if (m_installKindProbe) {
        QString magnet;
        for (const QString& uri : entry->magnetUris) {
            if (uri.startsWith(QStringLiteral("magnet:"), Qt::CaseInsensitive)) {
                magnet = uri;
                break;
            }
        }
        if (magnet.isEmpty())
            magnet = entry->magnetUris.value(0);
        if (!magnet.isEmpty())
            m_installKindProbe->prioritizeEntry(entry->sourceId, entryId, magnet);
    }
}

int CoreController::catalogTypeFilter() const
{
    return m_catalogFilters ? m_catalogFilters->typeFilter() : -1;
}

void CoreController::setCatalogTypeFilter(int filter)
{
    if (m_catalogFilters)
        m_catalogFilters->setTypeFilter(filter);
}

int CoreController::catalogSizeFilter() const
{
    return m_catalogFilters ? m_catalogFilters->sizeFilter() : 0;
}

void CoreController::setCatalogSizeFilter(int filter)
{
    if (m_catalogFilters)
        m_catalogFilters->setSizeFilter(filter);
}

int CoreController::catalogRecencyFilter() const
{
    return m_catalogFilters ? m_catalogFilters->recencyFilter() : 0;
}

void CoreController::setCatalogRecencyFilter(int filter)
{
    if (m_catalogFilters)
        m_catalogFilters->setRecencyFilter(filter);
}

bool CoreController::catalogHasAddonsFilter() const
{
    return m_catalogFilters && m_catalogFilters->hasAddonsFilter();
}

void CoreController::setCatalogHasAddonsFilter(bool enabled)
{
    if (m_catalogFilters)
        m_catalogFilters->setHasAddonsFilter(enabled);
}

QString CoreController::catalogGenreFilter() const
{
    return m_catalogFilters ? m_catalogFilters->genreFilter() : QString();
}

void CoreController::setCatalogGenreFilter(const QString& genre)
{
    if (m_catalogFilters)
        m_catalogFilters->setGenreFilter(genre);
}

int CoreController::catalogPlayModeFilter() const
{
    return m_catalogFilters ? m_catalogFilters->playModeFilter() : 0;
}

void CoreController::setCatalogPlayModeFilter(int filter)
{
    if (m_catalogFilters)
        m_catalogFilters->setPlayModeFilter(filter);
}

int CoreController::catalogActiveFilterCount() const
{
    return m_catalogFilters ? m_catalogFilters->activeFilterCount() : 0;
}

QStringList CoreController::availableCatalogGenres() const
{
    if (m_catalogFilters)
        return m_catalogFilters->availableGenres();
    return {};
}

QString CoreController::catalogGenreLabel(const QString& canonicalKey) const
{
    // Filter values are Steam tag ids; plain curated keys still come from older settings.
    if (canonicalKey == QLatin1String("quality"))
        return QCoreApplication::translate("Core", "Quality pick");
    bool numeric = false;
    const int tagId = canonicalKey.toInt(&numeric);
    if (!numeric)
        return genreDisplayLabel(canonicalKey);
    const QString name = m_steamTags ? m_steamTags->tagName(tagId) : QString();
    if (!name.isEmpty())
        return name;
    const QString key = genreKeyForSteamTagId(tagId);
    return key.isEmpty() ? canonicalKey : genreDisplayLabel(key);
}

QStringList CoreController::hiddenCatalogSourceIds() const
{
    return m_catalogFilters ? m_catalogFilters->hiddenSourceIds() : QStringList();
}

void CoreController::setHiddenCatalogSourceIds(const QStringList& ids)
{
    if (m_catalogFilters)
        m_catalogFilters->setHiddenSourceIds(ids);
}

void CoreController::setCatalogSourceHidden(const QString& sourceId, bool hidden)
{
    if (m_catalogFilters)
        m_catalogFilters->setSourceHidden(sourceId, hidden);
}

void CoreController::clearCatalogFilters()
{
    if (m_catalogFilters)
        m_catalogFilters->clearFilters();
}

void CoreController::setCatalogFilters(int typeFilter, int sizeFilter, int recencyFilter,
                                       bool hasAddonsFilter, const QString& genreFilter,
                                       int playModeFilter)
{
    if (m_catalogFilters)
        m_catalogFilters->setFilters(typeFilter, sizeFilter, recencyFilter, hasAddonsFilter,
                                     genreFilter, playModeFilter);
}

void CoreController::applyCatalogPresentation(int sortMode, int typeFilter, int sizeFilter,
                                              int recencyFilter, bool hasAddonsFilter,
                                              const QString& genreFilter, int playModeFilter)
{
    if (m_catalogFilters)
        m_catalogFilters->applyPresentation(sortMode, typeFilter, sizeFilter, recencyFilter,
                                            hasAddonsFilter, genreFilter, playModeFilter);
}

void CoreController::applyCatalogFilter(const QString& query)
{
    if (!m_catalogFilters)
        return;
    m_catalogFilters->setActiveQuery(query);
    m_catalogFilters->applyFilter(query);
}

void CoreController::scheduleCatalogRefilter()
{
    if (m_catalogFilters)
        m_catalogFilters->scheduleRefilter();
}

void CoreController::applySteamStoreData()
{
    if (!m_steamTags)
        return;
    QElapsedTimer timer;
    timer.start();

    // Tag counts, fetch queues and the quality list only move when new store data arrived;
    // player-count updates (SteamSpy, every minute during a pass) skip that work.
    const bool newStoreData = m_steamTags->revision() != m_appliedSteamRevision;
    m_appliedSteamRevision = m_steamTags->revision();

    QStringList appIds;
    bool bitsChanged = false;
    bool statsChanged = false;
    QHash<int, int> tagCounts;
    QSet<QString> seenApps; // sources share games: count each Steam app once
    // A live count fetched when the game was opened beats the cached daily peak for an hour.
    const qint64 liveCutoff = QDateTime::currentSecsSinceEpoch() - 3600;
    {
        QWriteLocker locker(&m_catalogCacheLock);
        for (CatalogEntry& entry : m_catalogCache) {
            if (entry.steamAppId.isEmpty())
                continue;
            if (newStoreData && !seenApps.contains(entry.steamAppId)) {
                seenApps.insert(entry.steamAppId);
                appIds.append(entry.steamAppId);
                for (int tag : m_steamTags->tagIds(entry.steamAppId))
                    ++tagCounts[tag];
            }
            const quint64 tagBits = m_steamTags->genreBits(entry.steamAppId);
            const quint64 bits = catalogEntryGenreBits(entry);
            if ((bits | tagBits) != bits) {
                setCatalogEntryGenreBits(entry, bits | tagBits);
                bitsChanged = true;
            }
            const SteamTagService::Reviews reviews = m_steamTags->reviews(entry.steamAppId);
            if (reviews.count > 0) {
                const auto ratingX100 = static_cast<quint16>(SteamTagService::ratingX100(reviews));
                if (entry.recommendationsTotal != reviews.count || entry.reviewRating != ratingX100) {
                    entry.recommendationsTotal = reviews.count;
                    entry.reviewRating = ratingX100;
                    statsChanged = true;
                }
            }
            const int peak = m_steamTags->peakPlayers(entry.steamAppId);
            if (peak >= 0 && entry.currentPlayers != peak && entry.playersFetchedAt < liveCutoff) {
                entry.currentPlayers = peak;
                statsChanged = true;
            }
        }
    }

    if (m_catalogFilters) {
        if (newStoreData) {
            QVector<QPair<int, int>> counts;
            counts.reserve(tagCounts.size());
            for (auto it = tagCounts.constBegin(); it != tagCounts.constEnd(); ++it)
                counts.append({it.key(), it.value()});
            std::sort(counts.begin(), counts.end(),
                      [](const auto& a, const auto& b) { return a.second > b.second; });
            m_catalogFilters->setTagCounts(std::move(counts));
        }
        if (bitsChanged) {
            m_catalogFilters->invalidateTable(); // rows hold genre bits; rebuilt on next filter
            m_catalogFilters->rebuildPresentGenresOnly();
        }
        // Re-filter only when what is on screen can change: an active tag filter (new tags or
        // bits), or a sort by the numbers that just moved. Otherwise the grid stays untouched.
        const int sort = m_catalog.sortMode();
        const bool statSort = sort == CatalogModel::SortMostPopular
            || sort == CatalogModel::SortBestRated || sort == CatalogModel::SortMostPlayed;
        const bool tagFilter = !m_catalogFilters->genreFilter().isEmpty();
        if ((tagFilter && (bitsChanged || newStoreData)) || (statSort && statsChanged))
            m_catalogFilters->scheduleRefilter();
    }

    if (newStoreData) {
        m_steamTags->fetchMissing(appIds);
        // Quality needs achievements (one request per game): background-check the games with
        // enough reviews for a meaningful score, most reviewed first. Others on page open.
        if (m_gameQuality) {
            QVector<QPair<int, QString>> reviewed;
            for (const QString& appId : std::as_const(appIds)) {
                const int count = m_steamTags->reviews(appId).count;
                if (count >= 500)
                    reviewed.append({count, appId});
            }
            std::sort(reviewed.begin(), reviewed.end(),
                      [](const auto& a, const auto& b) { return a.first > b.first; });
            QStringList ids;
            ids.reserve(reviewed.size());
            for (const auto& [count, appId] : std::as_const(reviewed))
                ids.append(appId);
            m_gameQuality->fetchMissing(ids);
        }
    }
    m_steamTags->fetchPlayers();

    const qint64 ms = timer.elapsed();
    if (ms >= 16)
        logDiagnostic(QStringLiteral("applySteamStoreData: %1ms storeData=%2 bits=%3 stats=%4")
                          .arg(ms)
                          .arg(newStoreData)
                          .arg(bitsChanged)
                          .arg(statsChanged));
}

QVariantMap CoreController::gameQuality(const QString& steamAppId)
{
    if (!m_gameQuality || steamAppId.isEmpty())
        return {};
    m_gameQuality->fetchNow(steamAppId);
    return m_gameQuality->details(steamAppId);
}

void CoreController::rebuildAvailableCatalogGenres()
{
    // Genre chips only. Full search SoA rebuilds off-thread inside applyFilter.
    if (m_catalogFilters)
        m_catalogFilters->rebuildPresentGenresOnly();
}

void CoreController::warmActiveCatalogCovers()
{
    if (!m_catalogCovers || !m_catalogController)
        return;
    m_catalogCovers->warmActiveCatalogCovers(m_catalogController->activeCatalogSourceIds(),
                                             m_catalogFilters->activeQuery(), 12);
}

void CoreController::rebuildCatalogIdIndex()
{
    m_catalogIdToCacheIndex.clear();
    m_catalogIdToCacheIndex.reserve(m_catalogCache.size());
    for (int i = 0; i < m_catalogCache.size(); ++i)
        m_catalogIdToCacheIndex.insert(m_catalogCache.at(i).id, i);
}

} // namespace arachnel::core
