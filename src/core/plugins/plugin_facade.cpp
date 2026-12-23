#include "core_controller_impl.h"

#include "plugin_version.h"

#include <QElapsedTimer>
#include <QEventLoop>
#include <QSet>
#include <QTimer>

namespace arachnel::core {

void CoreController::syncSourcesFromPlugins()
{
    QVector<SourcePluginInfo> merged = m_pluginHost->pluginInfos();
    for (auto& info : merged)
        info.enabled = m_settings.pluginEnabled(info.id, true);

    for (const auto& manual : m_settings.sources()) {
        if (m_pluginHost->hasPlugin(manual.id))
            continue;
        merged.append(manual);
    }

    m_sources.setPlugins(merged);
}

void CoreController::persistSourcesToSettings()
{
    QHash<QString, bool> pluginStates;
    QVector<SourcePluginInfo> manualSources;
    for (const auto& source : m_sources.plugins()) {
        if (source.isPlugin)
            pluginStates.insert(source.id, source.enabled);
        else
            manualSources.append(source);
    }
    m_settings.setPluginEnabledStates(pluginStates);
    m_settings.persistSources(manualSources);
}

void CoreController::applyPluginCatalog(const QString& sourceId,
                                        QVector<CatalogEntry> entries)
{
    if (m_catalogController)
        m_catalogController->commitCatalogLoad(sourceId, std::move(entries));
}

void CoreController::startPluginInstall(const CatalogEntry& entry, const QString& sourceId,
                                        const QString& savePath, JobKind kind,
                                        const QString& libraryId, const QString& jobId)
{
    m_installSessionService->startPluginInstall(entry, sourceId, savePath, kind, libraryId, jobId);
}

void CoreController::startPluginAddonInstall(const CatalogEntry& parent, const CatalogComponent& addon,
                                             const QString& sourceId, const QString& artifactPath,
                                             const QString& progressJobId,
                                             std::function<void(bool)> done)
{
    m_installSessionService->startPluginAddonInstall(parent, addon, sourceId, artifactPath,
                                                     progressJobId, std::move(done));
}

void CoreController::beginInstallSession(const QString& entryId, const QString& gameJobId,
                                         const QString& sourceId, const QStringList& addonIds)
{
    m_installSessionService->beginInstallSession(entryId, gameJobId, sourceId, addonIds);
}

int CoreController::pluginCount() const
{
    return m_pluginHost ? m_pluginHost->count() : 0;
}

QString CoreController::pluginsUserDir() const
{
    return PluginHost::writablePluginsDir();
}

QString CoreController::pluginsBundleDir() const
{
    return QCoreApplication::applicationDirPath() + QStringLiteral("/plugins");
}

QVariantList CoreController::pluginEntries() const
{
    QVariantList entries;
    QSet<QString> seen;
    for (const auto& source : m_sources.plugins()) {
        if (!source.isPlugin)
            continue;
        QVariantMap row;
        row.insert(QStringLiteral("pluginId"), source.id);
        row.insert(QStringLiteral("name"), source.name);
        row.insert(QStringLiteral("description"), source.description);
        row.insert(QStringLiteral("iconName"), source.iconName);
        row.insert(QStringLiteral("pluginVersion"), source.pluginVersion);
        row.insert(QStringLiteral("pluginRootPath"), source.pluginRootPath);
        row.insert(QStringLiteral("catalogUrl"), source.catalogUrl);
        row.insert(QStringLiteral("repositoryUrl"), source.repositoryUrl);
        row.insert(QStringLiteral("sourceEnabled"), source.enabled);
        row.insert(QStringLiteral("loaded"), true);
        entries.append(row);
        seen.insert(source.id);
    }

    // Packages on disk that failed to load (ABI mismatch, etc.) — still allow Delete.
    if (m_pluginHost) {
        for (const auto& disk : m_pluginHost->diskPluginInfos()) {
            if (seen.contains(disk.id))
                continue;
            QVariantMap row;
            row.insert(QStringLiteral("pluginId"), disk.id);
            row.insert(QStringLiteral("name"), disk.name);
            row.insert(QStringLiteral("description"), disk.description);
            row.insert(QStringLiteral("iconName"), disk.iconName);
            row.insert(QStringLiteral("pluginVersion"), disk.pluginVersion);
            row.insert(QStringLiteral("pluginRootPath"), disk.pluginRootPath);
            row.insert(QStringLiteral("catalogUrl"), disk.catalogUrl);
            row.insert(QStringLiteral("repositoryUrl"), disk.repositoryUrl);
            row.insert(QStringLiteral("sourceEnabled"), false);
            row.insert(QStringLiteral("loaded"), false);
            entries.append(row);
        }
    }
    return entries;
}

bool CoreController::isPluginInstalledOnDisk(const QString& pluginId) const
{
    if (!m_pluginHost)
        return false;
    if (m_pluginHost->hasPlugin(pluginId))
        return true;
    return m_pluginHost->hasPluginFilesOnDisk(pluginId);
}

bool CoreController::installPluginArach(const QUrl& fileUrl)
{
    if (!m_pluginHost || !m_pluginInstalls)
        return false;

    PluginInstallRequest request;
    request.path = fileUrl.isLocalFile() ? fileUrl.toLocalFile() : fileUrl.toString();
    request.userInitiated = true;
    m_lastPluginError.clear();
    m_pluginInstalls->enqueue(std::move(request));
    return m_lastPluginError.isEmpty();
}

bool CoreController::pluginCodeInUse() const
{
    return m_pluginRemoveBusy || hasInFlightCatalogAddonEnrich()
        || (m_pluginHost && m_pluginHost->hasInFlightPluginWorkers())
        || (m_catalogController
            && (m_catalogController->hasInFlightPluginCatalogLoads()
                || m_catalogController->hasDrainingPluginCatalogLoads()));
}

void CoreController::setupPluginInstallQueue()
{
    PluginInstallQueue::Hooks hooks;
    hooks.isBusy = [this]() { return pluginCodeInUse(); };
    hooks.isDownloading = [this]() {
        return m_pluginHost && m_pluginHost->hasInFlightPluginWorkers();
    };
    hooks.install = [this](const PluginInstallRequest& request) {
        return attemptPluginInstall(request);
    };
    hooks.postponed = [this]() {
        showNotice(QCoreApplication::translate(
            "Core", "The plugin will be installed when current downloads finish"));
    };
    hooks.drained = [this]() { finishOfficialPluginAutoUpdate(); };
    m_pluginInstalls = new PluginInstallQueue(std::move(hooks), this);

    if (m_pluginHost) {
        m_pluginHost->setUnloadBlockedCheck(
            [this]() { return m_prepareShutdownDone || pluginCodeInUse(); });
    }
}

PluginInstallOutcome CoreController::attemptPluginInstall(const PluginInstallRequest& request)
{
    if (!m_pluginInstallBusy) {
        m_pluginInstallBusy = true;
        emit pluginInstallBusyChanged();
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    const bool ok = m_pluginHost->installFromArach(request.path);
    if (m_pluginInstallBusy) {
        m_pluginInstallBusy = false;
        emit pluginInstallBusyChanged();
    }
    if (!ok && m_pluginHost->lastInstallPostponed())
        return PluginInstallOutcome::Busy;

    m_lastPluginError = ok ? QString() : m_pluginHost->lastError();
    emit lastPluginErrorChanged();
    if (ok) {
        if (request.userInitiated)
            showNotice(QCoreApplication::translate("Core", "Plugin installed"));
        if (request.autoUpdate)
            ++m_autoUpdatePluginSuccessCount;
        emit pluginsChanged();
        return PluginInstallOutcome::Installed;
    }
    if (request.userInitiated || !m_lastPluginError.isEmpty())
        showNotice(QCoreApplication::translate("Core", "Plugin install failed: %1").arg(m_lastPluginError));
    return PluginInstallOutcome::Failed;
}

bool CoreController::uninstallPlugin(const QString& pluginId)
{
    if (!m_pluginHost || m_pluginRemoveBusy)
        return false;

    // Unloading the library must wait for every catalog load / install worker that is still
    // running code from it. Waiting on the GUI thread (what PluginHost::uninstallPlugin does
    // through its before-unload hook) froze the whole window for as long as a catalog parse
    // or download lasted - several seconds on a fresh start. So: stop new work, let the
    // running work drain while the event loop keeps running, then do the removal.
    m_pluginRemoveBusy = true;
    emit pluginRemoveBusyChanged();
    m_pluginCallsBlocked = true;
    if (m_catalogController)
        m_catalogController->detachInFlightPluginCatalogLoads();

    auto* poll = new QTimer(this);
    poll->setInterval(50);
    auto* waited = new QElapsedTimer;
    waited->start();
    connect(poll, &QTimer::timeout, this, [this, poll, waited, pluginId]() {
        const bool busy = hasInFlightCatalogAddonEnrich() || m_pluginHost->hasInFlightPluginWorkers()
                          || (m_catalogController && m_catalogController->hasDrainingPluginCatalogLoads());
        // Give up waiting after 30 s rather than leaving the overlay up forever; the removal
        // below still waits for whatever is left, as it always did.
        if (busy && waited->elapsed() < 30000)
            return;
        poll->stop();
        poll->deleteLater();
        delete waited;

        // A queued package must not bring the plugin back.
        if (m_pluginInstalls)
            m_pluginInstalls->discard(pluginId);
        const bool ok = m_pluginHost->uninstallPlugin(pluginId);
        m_lastPluginError = ok ? QString() : m_pluginHost->lastError();
        emit lastPluginErrorChanged();
        if (ok) {
            showNotice(QCoreApplication::translate("Core", "Plugin removed"));
            // pluginsChanged already emitted from PluginHost::uninstallPlugin.
        } else {
            m_pluginCallsBlocked = false;
            showNotice(QCoreApplication::translate("Core", "Could not remove plugin: %1")
                           .arg(m_lastPluginError));
        }
        m_pluginRemoveBusy = false;
        emit pluginRemoveBusyChanged();
    });
    poll->start();
    return true;
}

void CoreController::refreshOfficialPlugins()
{
    if (m_pluginCatalog)
        m_pluginCatalog->refresh();
}

void CoreController::installOfficialPlugin(const QString& pluginId)
{
    if (m_pluginCatalog)
        m_pluginCatalog->installPlugin(pluginId);
}

void CoreController::scheduleOfficialPluginAutoUpdate()
{
    if (QCoreApplication::applicationVersion().compare(QStringLiteral("dev"),
                                                       Qt::CaseInsensitive)
        == 0)
        return;
    if (!m_pluginCatalog || !m_pluginHost)
        return;
    // Onboarding already refreshes the official catalog; overlapping refresh() used to
    // abort the in-flight QNetworkReply while its finished handler still ran (null write).
    if (!m_settings.onboardingCompleted())
        return;

    connect(m_pluginCatalog, &PluginCatalogService::pluginsChanged, this,
            &CoreController::runOfficialPluginAutoUpdate, Qt::SingleShotConnection);
    m_pluginCatalog->refresh();
}

void CoreController::runOfficialPluginAutoUpdate()
{
    if (!m_pluginCatalog || !m_pluginHost || m_autoUpdatingOfficialPlugins)
        return;

    // Don't unload plugin DLLs while QtConcurrent is still inside plugin code.
    if ((m_catalogController
         && (m_catalogController->catalogLoading()
             || m_catalogController->hasInFlightPluginCatalogLoads()))
        || hasInFlightCatalogAddonEnrich()
        || (m_pluginHost && m_pluginHost->hasInFlightPluginWorkers())) {
        QTimer::singleShot(1500, this, &CoreController::runOfficialPluginAutoUpdate);
        return;
    }

    if (m_pluginCatalog->plugins().isEmpty()) {
        // Keep lastLaunched unchanged so a failed/empty catalog refresh retries next launch.
        return;
    }

    const QString appVersion = QCoreApplication::applicationVersion();
    // Empty lastLaunched (first run of this feature) or Arachnel upgrade → force reinstall of
    // on-disk plugins so MinGW builds replace leftover MSVC packages.
    const bool forceAfterAppChange = m_settings.lastLaunchedAppVersion() != appVersion;

    QStringList toInstall;
    for (const QVariant& item : m_pluginCatalog->plugins()) {
        const QVariantMap row = item.toMap();
        const QString id = row.value(QStringLiteral("id")).toString().trimmed();
        if (id.isEmpty())
            continue;

        const bool onDisk = m_pluginHost->hasPlugin(id) || m_pluginHost->hasPluginFilesOnDisk(id);
        if (!onDisk)
            continue;

        const QString catalogVersion = row.value(QStringLiteral("version")).toString().trimmed();
        const QString localVersion = m_pluginHost->pluginVersionOnDisk(id);
        const bool unloaded = m_pluginHost->hasPluginFilesOnDisk(id) && !m_pluginHost->hasPlugin(id);

        bool needsUpdate = forceAfterAppChange || unloaded;
        if (!needsUpdate && !catalogVersion.isEmpty() && catalogVersion != localVersion) {
            needsUpdate = comparePluginVersions(catalogVersion, localVersion) > 0;
        }
        // Never replace a newer local/dev plugin with an older catalog build
        // (e.g. keep steamidra 0.4.9.1 over store 0.4.9 after an Arachnel "dev" restart).
        if (needsUpdate && !catalogVersion.isEmpty() && !localVersion.isEmpty()
            && comparePluginVersions(catalogVersion, localVersion) < 0) {
            needsUpdate = false;
        }

        if (needsUpdate)
            toInstall.append(id);
    }

    if (toInstall.isEmpty()) {
        m_settings.setLastLaunchedAppVersion(appVersion);
        return;
    }

    m_autoUpdatingOfficialPlugins = true;
    emit pluginAutoUpdatingChanged();
    m_autoUpdatePluginSuccessCount = 0;
    m_autoUpdateDownloadsDone = false;
    m_autoUpdatePluginIds = toInstall;
    for (const QString& id : toInstall)
        m_pluginCatalog->installPlugin(id);
}

void CoreController::finishOfficialPluginAutoUpdate()
{
    // Not done until every download arrived and every queued package was installed.
    if (!m_autoUpdatingOfficialPlugins || !m_autoUpdateDownloadsDone || m_prepareShutdownDone
        || (m_pluginInstalls && m_pluginInstalls->hasAutoUpdate())) {
        return;
    }

    m_autoUpdatingOfficialPlugins = false;
    emit pluginAutoUpdatingChanged();
    m_settings.setLastLaunchedAppVersion(QCoreApplication::applicationVersion());
    if (m_autoUpdatePluginSuccessCount > 0) {
        showNotice(QCoreApplication::translate("Core", "Plugins updated"));
    }
    m_autoUpdatePluginSuccessCount = 0;
}

void CoreController::browsePluginArach()
{
#if defined(Q_OS_WIN)
    QString path;
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool comOwned = SUCCEEDED(hr);

    IFileOpenDialog* dialog = nullptr;
    if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_ALL,
                                   IID_PPV_ARGS(&dialog)))) {
        const COMDLG_FILTERSPEC filters[] = {
            {L"Пакет плагина (*.arach)", L"*.arach"},
        };
        dialog->SetFileTypes(1, filters);
        dialog->SetTitle(L"Установить плагин");
        if (SUCCEEDED(dialog->Show(nullptr))) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dialog->GetResult(&item))) {
                PWSTR widePath = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &widePath))) {
                    path = QString::fromWCharArray(widePath);
                    CoTaskMemFree(widePath);
                }
                item->Release();
            }
        }
        dialog->Release();
    }

    if (comOwned)
        CoUninitialize();

    if (!path.isEmpty())
        installPluginArach(QUrl::fromLocalFile(path));
#else
    const QString path = QFileDialog::getOpenFileName(
        nullptr,
        QCoreApplication::translate("Core", "Install plugin"),
        QStandardPaths::writableLocation(QStandardPaths::HomeLocation),
        QCoreApplication::translate("Core", "Plugin files (*.arach)"));
    if (!path.isEmpty())
        installPluginArach(QUrl::fromLocalFile(path));
#endif
}

void CoreController::openPluginsFolder()
{
    if (!m_pluginHost)
        return;
    if (!PluginHost::openWritablePluginsDir())
        showNotice(QCoreApplication::translate("Core", "Could not open plugins folder"));
}

void CoreController::rescanPlugins()
{
    if (!m_pluginHost)
        return;
    m_pluginHost->scan();
}

} // namespace arachnel::core
