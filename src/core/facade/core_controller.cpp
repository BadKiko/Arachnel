#include "core_controller_impl.h"

#include "crash_log.h"

#include <QDesktopServices>

#include "adult_list_service.h"
#include "catalog_feed_loader.h"
#include "catalog_controller.h"
#include "catalog_cover_coordinator.h"
#include "catalog_filter_service.h"
#include "catalog_discovery_service.h"
#include "catalog_parser.h"
#include "cover_image_cache.h"
#include "file_utils.h"
#include "i18n.h"
#include "install_analyzer.h"
#include "install_heuristics.h"
#include "install_kind_probe_service.h"
#include "install_session_service.h"
#include "game_metadata_service.h"
#include "http_download_session.h"
#include "job_orchestrator.h"
#include "job_status.h"
#include "job_store.h"
#include "launch_resolver.h"
#include "library_store.h"
#include "library_controller.h"
#include "library_maintenance_service.h"
#include "game_update_service.h"
#include "launch_controller.h"
#include "plugin_host.h"
#include "plugin_catalog_service.h"
#include "plugin_interface.h"
#include "process_launcher.h"
#include "process_tracker.h"
#include "runtime_dependency_service.h"
#include "proton_manager.h"
#include "windows_runner.h"
#include "app_updater.h"
#include "settings_store.h"
#include "translation_service.h"
#include "social_controller.h"
#include "storage_library_model.h"
#include "torrent_session.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QDate>
#include <QDateTime>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QClipboard>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJSEngine>
#include <QQmlEngine>
#include <QSet>
#include <QTimer>
#include <QUrl>
#include <QtConcurrent>
#include <QtQml/qqml.h>

#include <QStandardPaths>

#if defined(Q_OS_WIN)
#include <objbase.h>
#include <shobjidl.h>
#else
#include <QFileDialog>
#endif

namespace arachnel::core {

namespace {

bool catalogCacheHasPollutedIds(const QVector<CatalogEntry>& entries)
{
    for (const auto& entry : entries) {
        if (entry.id.startsWith(QStringLiteral("count:")))
            return true;
    }
    return false;
}

QStringList variantListToStringList(const QVariantList& values)
{
    QStringList result;
    result.reserve(values.size());
    for (const QVariant& value : values) {
        const QString text = value.toString().trimmed();
        if (!text.isEmpty())
            result.append(text);
    }
    return result;
}

bool g_crashReporterMode = false;

// Steam Gaming Mode (Deck UI under gamescope) keeps the launcher fullscreen and
// steals focus from a freshly booted game - hide until the game exits.
bool detectSteamGamingMode()
{
    if (qEnvironmentVariableIsSet("ARACHNEL_GAMING_MODE")) {
        const QString value = qEnvironmentVariable("ARACHNEL_GAMING_MODE").trimmed().toLower();
        if (value == QLatin1String("1") || value == QLatin1String("true")
            || value == QLatin1String("yes") || value == QLatin1String("on"))
            return true;
        if (value == QLatin1String("0") || value == QLatin1String("false")
            || value == QLatin1String("no") || value == QLatin1String("off"))
            return false;
    }
    if (qEnvironmentVariable("SteamDeck") == QLatin1String("1")
        || qEnvironmentVariable("STEAM_DECK") == QLatin1String("1"))
        return true;
    if (qEnvironmentVariable("XDG_CURRENT_DESKTOP")
            .compare(QLatin1String("gamescope"), Qt::CaseInsensitive)
        == 0)
        return true;
    return false;
}

} // namespace

CoreController* CoreController::create(QQmlEngine* engine, QJSEngine* scriptEngine)
{
    Q_UNUSED(engine)
    Q_UNUSED(scriptEngine)
    // Without this the engine deletes the singleton itself.
    QQmlEngine::setObjectOwnership(&instance(), QQmlEngine::CppOwnership);
    return &instance();
}

// Heap, not static: destroyInstance() must run it while the application object still exists.
static CoreController* s_instance = nullptr;

CoreController& CoreController::instance()
{
    static const bool created = (s_instance = new CoreController) != nullptr;
    Q_UNUSED(created)
    return *s_instance;
}

void CoreController::destroyInstance()
{
    delete std::exchange(s_instance, nullptr);
}

CoreController::~CoreController()
{
    // QObject destroys its children after CoreController's members. Drain while
    // those members still exist, then detach every host callback capturing this.
    m_prepareShutdownDone = true;
    m_pluginCallsBlocked = true;
    if (m_pluginInstalls)
        m_pluginInstalls->stop();
    if (m_pluginHost) {
        m_pluginHost->shutdownPlugins();
        m_pluginHost->setBeforeUnloadHook({});
        m_pluginHost->setUnloadBlockedCheck({});
        m_pluginHost->setRemovalBlockedCheck({});
        QObject::disconnect(m_pluginHost, nullptr, this, nullptr);
    }
}

bool CoreController::catalogLoading() const
{
    return m_catalogController && m_catalogController->catalogLoading();
}

void CoreController::startCatalogLoadEarly()
{
    if (!m_catalogController)
        return;
    pruneDisabledCatalogSources();
    m_catalogController->ensureActiveSourceCatalogs();
}

bool CoreController::catalogPartial() const
{
    return m_catalogController && m_catalogController->catalogPartial();
}

QString CoreController::catalogStatus() const
{
    return m_catalogController ? m_catalogController->catalogStatus() : QString();
}

QString CoreController::activeCatalogSourceId() const
{
    return m_catalogController ? m_catalogController->activeCatalogSourceId() : QString();
}

QStringList CoreController::activeCatalogSourceIds() const
{
    return m_catalogController ? m_catalogController->activeCatalogSourceIds() : QStringList();
}

bool CoreController::gameRunning() const
{
    return m_launchController && m_launchController->gameRunning();
}

bool CoreController::gameUntracked() const
{
    return m_launchController && m_launchController->gameUntracked();
}

bool CoreController::canRetryGameTracking() const
{
    return m_launchController && m_launchController->canRetryGameTracking();
}

QString CoreController::untrackedGameToken() const
{
    return m_launchController ? m_launchController->untrackedToken() : QString();
}

QString CoreController::runningGameId() const
{
    return m_launchController ? m_launchController->runningGameId() : QString();
}

QString CoreController::runningGameTitle() const
{
    return m_launchController ? m_launchController->runningGameTitle() : QString();
}

QString CoreController::runningGameCoverUrl() const
{
    return m_launchController ? m_launchController->runningGameCoverUrl() : QString();
}

bool CoreController::gamingMode() const
{
    static const bool value = detectSteamGamingMode();
    return value;
}

void CoreController::setCrashReporterMode(bool enabled)
{
    g_crashReporterMode = enabled;
}

QVariantList CoreController::uiLanguages() const
{
    return TranslationService::instance().availableLanguages();
}

CoreController::CoreController(QObject* parent)
    : QObject(parent)
{
    if (g_crashReporterMode)
        return;

    m_settings.load();
    m_jobStore.load();
    m_libraryStore.load();
    {
        QVector<LibraryGame> games = m_libraryStore.games();
        bool cleared = false;
        for (auto& game : games) {
            if (!game.hasUpdate)
                continue;
            game.hasUpdate = false;
            cleared = true;
        }
        if (cleared)
            m_libraryStore.setGames(games);
    }
    m_pluginHost = new PluginHost(this);
    m_pluginHost->scan();
    logDiagnostic(QStringLiteral("Core CatalogEntry=%1 bytes").arg(sizeof(CatalogEntry)));
    QTimer::singleShot(0, this, &CoreController::reportIncompatiblePlugins);
    m_installAnalyzer = new InstallAnalyzer(m_pluginHost);
    m_installKindProbe = new InstallKindProbeService(m_installAnalyzer, this);
    connect(m_installKindProbe, &InstallKindProbeService::installKindResolved, this,
            [this](const QString& entryId, InstallKind kind) {
                syncCatalogInstallKind(entryId, kind);
            });
    initializeServices();
    connect(m_pluginHost, &PluginHost::pluginsChanged, this, [this]() {
        if (m_prepareShutdownDone || m_applicationDataCleared)
            return;
        if (!m_pluginRemoveBusy)
            m_pluginCallsBlocked = false;
        syncSourcesFromPlugins();
        pruneDisabledCatalogSources();
        // Don't rematch ~100k rows into a live GridView on every plugin list tweak.
        if (m_catalogController)
            m_catalogController->ensureActiveSourceCatalogs();
        reconcileJobInstallState();
        emit pluginsChanged();
        reportIncompatiblePlugins();
    }, Qt::QueuedConnection);
    syncSourcesFromPlugins();
    emit pluginsChanged();
    m_libraryMaintenance->migratePollutedEntryIds();
    m_libraryMaintenance->pruneBrokenLibraryEntries();
    pruneAddonLibraryEntries();
    m_libraryMaintenance->runStartupMaintenance();
    connect(&m_sources, &SourcePluginModel::sourcesChanged, this,
            &CoreController::persistSourcesToSettings);
    syncLibraryFromStore();

    m_catalog.bindSource(&m_catalogCache);
    if (!m_catalogFilters) {
        m_catalogFilters = new CatalogFilterService(&m_catalog, this);
        m_catalogFilters->setCache(&m_catalogCache);
        m_catalogFilters->setCacheLock(&m_catalogCacheLock);
        connect(m_catalogFilters, &CatalogFilterService::filtersChanged, this,
                &CoreController::catalogFiltersChanged);
        connect(m_catalogFilters, &CatalogFilterService::availableGenresChanged, this,
                &CoreController::availableCatalogGenresChanged);
    }
    if (!m_catalogDiscovery) {
        m_catalogDiscovery = new CatalogDiscoveryService(this);
        m_catalogDiscovery->setCache(&m_catalogCache);
        m_catalogDiscovery->setIdIndex(&m_catalogIdToCacheIndex);
    }
    {
        // The list of 18+ apps is built on the server; here it is only downloaded and cached.
        m_adultList = new AdultListService(this);
        m_adultList->loadCache();
        connect(m_adultList, &AdultListService::changed, this, [this]() {
            markAdultFromList();
            emit discoverEligibilityChanged();
            if (m_catalogFilters) {
                m_catalogFilters->invalidateTable();
                m_catalogFilters->scheduleRefilter();
            }
            if (m_catalogDiscovery)
                m_catalogDiscovery->onAdultFlagsChanged();
        });
        const auto applyAdultPreference = [this]() {
            const bool hide = !m_settings.showAdultContent();
            if (m_catalogFilters)
                m_catalogFilters->setHideAdult(hide);
            if (m_catalogDiscovery)
                m_catalogDiscovery->setHideAdult(hide);
            if (hide && m_adultList)
                m_adultList->refresh();
        };
        applyAdultPreference();
        connect(&m_settings, &SettingsStore::showAdultContentChanged, this, applyAdultPreference);
    }
    if (m_socialController)
        m_socialController->initialize();

    // Let the first frame paint before disk-heavy library scan + catalog commit.
    QTimer::singleShot(0, this, [this]() {
        if (m_catalogController)
            m_catalogController->selectAllEnabledSources();
    });
    QTimer::singleShot(0, this, [this]() {
        if (!m_libraryController)
                    return;
        using Candidates = QVector<LibraryController::ScanCandidate>;
        auto* watcher = new QFutureWatcher<Candidates>(this);
        connect(watcher, &QFutureWatcher<Candidates>::finished, this, [this, watcher]() {
            const Candidates found = watcher->result();
                        watcher->deleteLater();
            if (m_libraryController)
                m_libraryController->commitScanCandidates(found);
        });
        LibraryController* library = m_libraryController;
        watcher->setFuture(QtConcurrent::run([library]() {
            return library->discoverInstallCandidates();
        }));
    });

    if (m_settings.autoCheckAppUpdates() && m_appUpdater
        && QCoreApplication::applicationVersion().compare(QStringLiteral("dev"),
                                                          Qt::CaseInsensitive)
               != 0) {
        QTimer::singleShot(4000, this, [this]() {
            if (m_appUpdater)
                m_appUpdater->checkForUpdates(false);
        });
    }

    // Dev builds keep local plugin folders (e.g. steamidra from run.ps1) - don't
    // wipe them with the official store on every launch.
    if (QCoreApplication::applicationVersion().compare(QStringLiteral("dev"),
                                                       Qt::CaseInsensitive)
        != 0) {
        QTimer::singleShot(5000, this, [this]() { scheduleOfficialPluginAutoUpdate(); });
        connect(&m_settings, &SettingsStore::onboardingCompletedChanged, this, [this]() {
            if (m_settings.onboardingCompleted())
                QTimer::singleShot(1500, this, [this]() { scheduleOfficialPluginAutoUpdate(); });
        });
    }
}


} // namespace arachnel::core
