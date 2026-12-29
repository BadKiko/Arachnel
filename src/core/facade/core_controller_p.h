// Private CoreController declarations and state.
// Included only inside CoreController's private section.

    explicit CoreController(QObject* parent = nullptr);
    void initializeServices();

    QString sourceWebsiteFor(const QString&) const;
    void applyMetadataToEntry(CatalogEntry&, const GameMetadata&) const;
    void syncSourcesFromPlugins();
    void persistSourcesToSettings();
    void applyPluginCatalog(const QString&, QVector<CatalogEntry>);
    void onCatalogReady();
    void runAutoInstallUpdates();
    void syncLibraryFromStore();
    void repairLibraryTitles();
    void syncProtonCatalog();
    void applyCatalogFilter(const QString&);
    void rebuildCatalogIdIndex();
    void rebuildAvailableCatalogGenres();
    void markAdultFromList();
    void scheduleCatalogRefilter();
    void warmActiveCatalogCovers();

    void startPluginInstall(const CatalogEntry&, const QString&, const QString&, JobKind,
                            const QString& = {}, const QString& = {});
    void startPluginAddonInstall(const CatalogEntry&, const CatalogComponent&, const QString&,
                                 const QString&, const QString& = {},
                                 std::function<void(bool)> = {});
    void beginInstallSession(const QString&, const QString&, const QString&, const QStringList&);
    void advanceInstallSession(const QString&);
    void markCatalogAddonInstalled(const QString&, const QString&, const QString&);
    void commitInstalledCatalogGame(const CatalogEntry&, const QString&, const QString&,
                                    const QString&, const QString&, InstallKind);
    QString resolveAddonArtifactPath(const QString&, const QString&) const;
    std::optional<CatalogEntry> resolveCatalogEntry(const QString&, const QString&,
                                                    const JobEntry* = nullptr) const;
    bool gameNeedsInstall(const QString&) const;
    void retryPendingInstalls();
    void pruneBrokenLibraryEntries();
    void migratePollutedEntryIds();
    void pruneAddonLibraryEntries();
    void restoreLibraryPlaceholders();
    void ensureLibraryPlaceholder(const CatalogEntry&, const QString&, const QStringList& = {});
    void resumePluginOwnedDownloads();
    bool restartPluginOwnedDownload(const QString& jobId);
    void reconcileJobInstallState();
    void removeJobsForEntry(const QString&);
    void pruneUnselectedAddonJobs(const QString&, const QStringList&);
    void pruneCancelledAddonJobs();
    void touchLastPlayed(const QString&);
    const JobEntry* findLatestJobForEntry(const QString&) const;
    bool entryHasActiveJob(const QString&) const;
    void showNotice(const QString&, bool = true);
    GameLaunchTarget resolveShortcutTarget(const LibraryGame& game) const;
    bool isRemoteUploadDateNewer(const QString&, const QString&) const;
    bool gameHasUpdate(const LibraryGame&, const CatalogEntry&) const;
    int recalculateLibraryUpdates(bool);
    const CatalogEntry* findCatalogEntry(const QString&) const;
    std::optional<CatalogEntry> resolveCatalogEntry(const QString&) const;
    const CatalogComponent* findCatalogAddon(const CatalogEntry&, const QString&) const;
    void syncEntryToCatalogModel(const QString&);
    InstallKind detectInstallKindForEntry(const QString&, const QString&) const;
    bool hasInstallHandlerForPath(const QString&, const QString&) const;
    void offerManualInstallForJob(const JobEntry&);
    void syncCatalogInstallKind(const QString&, InstallKind);
    void syncInstallKindProbeSuspension();
    void applyCachedMetadata(CatalogEntry&) const;
    void installResolvedCatalogEntry(const CatalogEntry& entry, const QString& libraryId,
                                     const QVariantList& addonIdsVariant,
                                     const QString& installMode);
    void enrichLibraryGameCover(LibraryGame&) const;
    bool ensureRuntimeDependenciesForGame(const LibraryGame&);
    void setRuntimeSetupActive(const LibraryGame&, const QString&);
    void clearRuntimeSetup();
    void scheduleOfficialPluginAutoUpdate();
    void runOfficialPluginAutoUpdate();
    void finishOfficialPluginAutoUpdate();
    void setupPluginInstallQueue();
    PluginInstallOutcome attemptPluginInstall(const PluginInstallRequest& request);
    bool pluginCodeInUse() const;
    PluginRemovalActivity pluginRemovalActivity() const;

    LibraryModel m_library;
    SourcePluginModel m_sources;
    CatalogModel m_catalog;
    JobModel m_jobs;
    NotificationModel m_notifications;
    SettingsStore m_settings;
    LibraryStore m_libraryStore;
    JobStore m_jobStore;
    CatalogFeedLoader* m_catalogValidateLoader = nullptr;
    GameMetadataService* m_metadataService = nullptr;
    CoverImageCache* m_coverCache = nullptr;
    TrailerCache* m_trailerCache = nullptr;
    CatalogCoverCoordinator* m_catalogCovers = nullptr;
    CatalogController* m_catalogController = nullptr;
    TorrentSession* m_torrentSession = nullptr;
    HttpDownloadSession* m_httpSession = nullptr;
    JobOrchestrator* m_jobOrchestrator = nullptr;
    PluginHost* m_pluginHost = nullptr;
    InstallAnalyzer* m_installAnalyzer = nullptr;
    InstallKindProbeService* m_installKindProbe = nullptr;
    InstallSessionService* m_installSessionService = nullptr;
    LibraryController* m_libraryController = nullptr;
    LibraryMaintenanceService* m_libraryMaintenance = nullptr;
    GameUpdateService* m_gameUpdates = nullptr;
    LaunchController* m_launchController = nullptr;
    RuntimeDependencyService* m_runtimeDependencyService = nullptr;
    ProtonManager* m_protonManager = nullptr;
    SteamlessService* m_steamlessService = nullptr;
    SocialController* m_socialController = nullptr;
    AppUpdater* m_appUpdater = nullptr;
    PluginCatalogService* m_pluginCatalog = nullptr;
    PluginInstallQueue* m_pluginInstalls = nullptr;
    QStringList m_autoUpdatePluginIds;
    bool m_autoUpdateDownloadsDone = false;
    bool m_autoUpdatingOfficialPlugins = false;
    int m_autoUpdatePluginSuccessCount = 0;
    bool m_pluginInstallBusy = false;
    bool m_pluginRemoveBusy = false;
    QVector<CatalogEntry> m_catalogCache;
    QReadWriteLock m_catalogCacheLock;
    QHash<QString, int> m_catalogIdToCacheIndex;
    CatalogFilterService* m_catalogFilters = nullptr;
    CatalogDiscoveryService* m_catalogDiscovery = nullptr;
    AdultListService* m_adultList = nullptr;
    QString m_userNotice;
    int m_userNoticeSerial = 0;
    QString m_pendingDeepLinkGameId;
    QString m_lastPluginError;
    bool m_runtimeSetupInProgress = false;
    QString m_runtimeSetupGameId;
    QString m_runtimeSetupTitle;
    QString m_runtimeSetupCoverUrl;
    QString m_runtimeSetupStatus;
    bool m_applicationDataCleared = false;
    bool m_prepareShutdownDone = false;
    bool m_startupLibraryUpdatesHandled = false;
    QSet<QString> m_catalogAddonEnrichInFlight;
    QList<QFuture<void>> m_catalogAddonEnrichFutures;
    mutable QMutex m_catalogAddonEnrichMutex;
    bool m_pluginCallsBlocked = false;

    void waitForCatalogAddonEnrich();
    bool hasInFlightCatalogAddonEnrich() const;
    void reportIncompatiblePlugins();
