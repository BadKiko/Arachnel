#include "install_session_service.h"

#include "install_analyzer.h"
#include "job_model.h"
#include "job_orchestrator.h"
#include "job_status.h"
#include "job_store.h"
#include "plugin_host.h"
#include "proton_manager.h"
#include "proton_requirement.h"
#include "settings_store.h"

#include <QCoreApplication>
#include <QDir>
#include <QPointer>

namespace arachnel::core {

InstallSessionService::InstallSessionService(
    SettingsStore* settings, LibraryStore* libraryStore, JobStore* jobStore, JobModel* jobs,
    JobOrchestrator* jobOrchestrator, PluginHost* pluginHost, InstallAnalyzer* installAnalyzer,
    ProtonManager* protonManager, SteamlessService* steamless, Hooks hooks, QObject* parent)
    : QObject(parent)
    , m_settings(settings)
    , m_libraryStore(libraryStore)
    , m_jobStore(jobStore)
    , m_jobs(jobs)
    , m_jobOrchestrator(jobOrchestrator)
    , m_pluginHost(pluginHost)
    , m_installAnalyzer(installAnalyzer)
    , m_protonManager(protonManager)
    , m_steamless(steamless)
    , m_hooks(std::move(hooks))
{
}

void InstallSessionService::startPluginInstall(const CatalogEntry& entry, const QString& sourceId,
                                               const QString& savePath, JobKind kind,
                                               const QString& libraryId, const QString& jobId)
{
    const JobEntry* job = jobId.isEmpty() ? nullptr : m_jobStore->jobById(jobId);
    if ((!entry.sourceId.isEmpty() && entry.sourceId != sourceId)
        || (!jobId.isEmpty() && (!job || job->entryId != entry.id || job->sourceId != sourceId)))
        return;
    const auto active = m_installSessions.constFind(entry.id);
    if (active != m_installSessions.cend()
        && (active->gameJobId != jobId || active->sourceId != sourceId))
        return;
    if (m_installingEntries.contains(entry.id)) {
        m_hooks.showNotice(QCoreApplication::translate("Core", "Installation of %1 is already in progress")
                               .arg(entry.title),
                           true);
        return;
    }

    const QString libId = libraryId.isEmpty() ? m_settings->defaultLibraryId() : libraryId;
    InstallContext ctx;
    ctx.jobId = jobId;
    ctx.entryId = entry.id;
    ctx.sourceId = sourceId;
    ctx.title = entry.title;
    const LibraryGame* existing = m_libraryStore->gameById(entry.id);
    ctx.targetPath = existing && !existing->installPath.isEmpty() && QDir(existing->installPath).exists()
                         ? existing->installPath
                         : m_settings->gameDirFor(libId, entry.id);
    ctx.downloadsPath = m_settings->resolvedDownloadsRoot(libId);
    ctx.downloadPath = savePath;
    ctx.magnetUri = entry.magnetUris.value(0);
    ctx.uploadDate = entry.uploadDate;
    ctx.version = entry.version;
    ctx.steamAppId = entry.steamAppId;
    m_hooks.fillProtonInstallFields(
        ctx.entryId, m_settings->resolvedProtonId(QString(), *m_protonManager),
        &ctx.protonExecutable, &ctx.compatDataPath, &ctx.steamCompatClientPath);

    const InstallPlan plan = m_installAnalyzer ? m_installAnalyzer->resolveDownload(ctx) : InstallPlan{};
    if (!plan.installerPlugin) {
        if (!jobId.isEmpty()) {
            if (const JobEntry* job = m_jobStore->jobById(jobId))
                m_hooks.offerManualInstall(*job);
        } else {
            m_hooks.showNotice(
                QCoreApplication::translate("Core", "Can't install %1 - install a plugin for this source")
                    .arg(entry.title),
                true);
        }
        return;
    }

    if (installRequiresProton(false, true, plan.analysis.kind) && m_hooks.ensureProtonReady
        && !m_hooks.ensureProtonReady()) {
        const auto session = m_installSessions.constFind(entry.id);
        if (session != m_installSessions.cend() && session->gameJobId == jobId
            && session->sourceId == sourceId)
            clearSession(entry.id);
        if (!jobId.isEmpty())
            m_jobOrchestrator->setProtonRequired(jobId);
        return;
    }

    const JobEntry* retryJob = jobId.isEmpty() ? nullptr : m_jobStore->jobById(jobId);
    if (!jobId.isEmpty()
        && (!retryJob || retryJob->entryId != entry.id || retryJob->sourceId != sourceId))
        return;
    const auto sessionAfterGate = m_installSessions.constFind(entry.id);
    if (sessionAfterGate != m_installSessions.cend()
        && (sessionAfterGate->gameJobId != jobId || sessionAfterGate->sourceId != sourceId))
        return;
    if (sessionAfterGate == m_installSessions.cend() && retryJob && retryJob->hasInstallSelection
        && retryJob->installSelectionJobId == jobId
        && retryJob->installSelectionEntryId == entry.id
        && retryJob->installSelectionSourceId == sourceId)
        beginInstallSession(entry.id, jobId, sourceId, retryJob->installSelection);

    m_installingEntries.insert(entry.id);
    const quint64 generation = ++m_nextInstallGeneration;
    m_installGenerations.insert(entry.id, generation);
    const InstallKind detectedKind = plan.analysis.kind;
    m_hooks.syncCatalogInstallKind(entry.id, detectedKind);
    ctx.installKind = detectedKind;
    if (!jobId.isEmpty()) {
        if (m_installSessions.contains(entry.id))
            syncInstallSessionPhase(entry.id);
        else
            m_jobOrchestrator->setJobPhase(jobId, QStringLiteral("installing"),
                                           QStringLiteral("Installing…"));
    }

    m_pluginHost->runInstallAsync(
        plan.installerPlugin, ctx,
        [this, guard = QPointer<InstallSessionService>(this), entry, sourceId, savePath, kind,
         libId, jobId, detectedKind, generation](const InstallResult& result) {
            if (!guard)
                return;
            if (m_installGenerations.value(entry.id) != generation)
                return;
            m_installGenerations.remove(entry.id);
            m_installingEntries.remove(entry.id);
            const JobEntry* current = jobId.isEmpty() ? nullptr : m_jobStore->jobById(jobId);
            if (!jobId.isEmpty() && (!current || current->entryId != entry.id
                                     || current->sourceId != sourceId
                                     || current->status == QStringLiteral("cancelled"))) {
                const auto stale = m_installSessions.constFind(entry.id);
                if (stale != m_installSessions.cend() && stale->gameJobId == jobId
                    && stale->sourceId == sourceId)
                    clearSession(entry.id);
                return;
            }
            const auto session = m_installSessions.constFind(entry.id);
            if (session != m_installSessions.cend()
                && (session->gameJobId != jobId || session->sourceId != sourceId))
                return;
            if (!result.success) {
                const QString detail = result.error.isEmpty()
                                           ? QStringLiteral("Install failed")
                                           : QStringLiteral("Install failed: %1").arg(result.error);
                if (!jobId.isEmpty())
                    m_jobOrchestrator->setJobPhase(jobId, QStringLiteral("failed"), detail);
                clearSession(entry.id);
                m_hooks.showNotice(QCoreApplication::translate("Core", "Install failed for %1: %2")
                                       .arg(entry.title, result.error),
                                   true);
                if (!jobId.isEmpty()) {
                    if (const JobEntry* job = m_jobStore->jobById(jobId))
                        m_hooks.offerManualInstall(*job);
                }
                return;
            }

            commitInstalledCatalogGame(entry, sourceId, savePath, libId, result.installPath, detectedKind);
            if (GameInstallSession* session = m_installSessions.contains(entry.id)
                                                  ? &m_installSessions[entry.id]
                                                  : nullptr) {
                session->gameInstallDone = true;
                session->installStep = 1;
                syncInstallSessionPhase(entry.id);
                advanceInstallSession(entry.id);
            } else if (jobId.isEmpty()) {
                for (const auto& addon : entry.addons) {
                    if (!m_hooks.isAddonInstalled(entry.id, addon.id)) {
                        const QString artifactPath = m_hooks.addonArtifactPath(entry.id, addon.id);
                        if (!artifactPath.isEmpty())
                            startPluginAddonInstall(entry, addon, sourceId, artifactPath, jobId);
                    }
                }
            } else {
                m_jobOrchestrator->setJobPhase(jobId, QStringLiteral("completed"),
                                               QStringLiteral("Installed"));
            }
            m_hooks.reconcileJobInstallState();
            m_hooks.showNotice(kind == JobKind::Update
                                   ? QCoreApplication::translate("Core", "Update installed: %1").arg(entry.title)
                                   : QCoreApplication::translate("Core", "Installed: %1").arg(entry.title),
                               true);
        });
}

void InstallSessionService::beginInstallSession(const QString& entryId, const QString& gameJobId,
                                                const QString& sourceId, const QStringList& addonIds)
{
    const auto active = m_installSessions.constFind(entryId);
    if (active != m_installSessions.cend()
        && (active->gameJobId != gameJobId || active->sourceId != sourceId))
        return;
    if (const JobEntry* current = m_jobStore->jobById(gameJobId)) {
        if (current->entryId != entryId || current->sourceId != sourceId)
            return;
        JobEntry updated = *current;
        updated.hasInstallSelection = true;
        updated.installSelection = addonIds;
        updated.installSelectionJobId = gameJobId;
        updated.installSelectionEntryId = entryId;
        updated.installSelectionSourceId = sourceId;
        m_jobStore->upsertJob(updated);
        m_jobStore->save();
    } else if (!gameJobId.isEmpty()) {
        return;
    }
    m_installSessions.insert(
        entryId, {gameJobId, sourceId, addonIds, 1, 1 + static_cast<int>(addonIds.size()), false});
    m_installSelectedAddons.insert(entryId, addonIds);
}

void InstallSessionService::syncInstallSessionPhase(const QString& entryId, const QString& stepTitle)
{
    const auto it = m_installSessions.constFind(entryId);
    if (it == m_installSessions.cend() || it->gameJobId.isEmpty())
        return;
    QString title = stepTitle;
    if (title.isEmpty()) {
        if (const CatalogEntry* entry = m_hooks.findCatalogEntry(entryId))
            title = entry->title;
    }
    const int step = qMax(1, it->installStep);
    const int total = qMax(1, it->installTotal);
    const QString detail = title.isEmpty()
                               ? QStringLiteral("Installing (%1/%2)").arg(step).arg(total)
                               : QStringLiteral("Installing (%1/%2) - %3").arg(step).arg(total).arg(title);
    m_jobOrchestrator->setJobPhase(it->gameJobId, QStringLiteral("installing"), detail);
}

void InstallSessionService::advanceInstallSession(const QString& entryId)
{
    auto it = m_installSessions.find(entryId);
    if (it == m_installSessions.end() || !it->gameInstallDone)
        return;
    const CatalogEntry* parent = m_hooks.findCatalogEntry(entryId);
    if (!parent)
        return;
    // Don't require isEntryPlayable here: job may still be settling, and Steam DLC
    // has no separate artifact - mark selected ids as soon as the game is committed.

    int installedCount = 1;
    for (const QString& addonId : it->selectedAddonIds) {
        if (m_hooks.isAddonInstalled(entryId, addonId))
            ++installedCount;
    }
    for (const QString& addonId : it->selectedAddonIds) {
        if (m_hooks.isAddonInstalled(entryId, addonId))
            continue;
        const CatalogComponent* addon = m_hooks.findCatalogAddon(*parent, addonId);
        const bool hasHttp =
            addon
            && ((!addon->downloadUrl.isEmpty()
                 && addon->downloadUrl.startsWith(QStringLiteral("http"), Qt::CaseInsensitive))
                || (!addon->magnetUris.isEmpty()
                    && addon->magnetUris.first().startsWith(QStringLiteral("http"),
                                                           Qt::CaseInsensitive)));
        const bool hasMagnet =
            addon && !addon->magnetUris.isEmpty()
            && addon->magnetUris.first().startsWith(QStringLiteral("magnet:"), Qt::CaseInsensitive);
        it->installStep = installedCount + 1;
        const QString stepTitle =
            (addon && !addon->title.isEmpty()) ? addon->title : addonId;
        syncInstallSessionPhase(entryId, stepTitle);
        if (!addon || (!hasHttp && !hasMagnet)) {
            // Owns_download / Steam DLC (or catalog row missing): already on disk with the game.
            m_hooks.markAddonInstalled(entryId, addonId, addon ? addon->uploadDate : QString());
            ++installedCount;
            continue;
        }
        const QString artifactPath = m_hooks.addonArtifactPath(entryId, addonId);
        if (artifactPath.isEmpty()) {
            bool addonJobActive = false;
            for (const JobEntry& job : m_jobStore->jobs()) {
                if (job.parentEntryId == entryId && job.entryId == addonId
                    && !isJobTerminal(job.status)) {
                    addonJobActive = true;
                    break;
                }
            }
            if (addonJobActive)
                return;
            // Stalled addon (no file, no job) - skip so the parent job can finish.
            m_hooks.markAddonInstalled(entryId, addonId, addon ? addon->uploadDate : QString());
            ++installedCount;
            continue;
        }
        const QString sessionJobId = it->gameJobId;
        const QString sessionSourceId = it->sourceId;
        startPluginAddonInstall(*parent, *addon, it->sourceId, artifactPath, it->gameJobId,
                                [this, entryId, sessionJobId, sessionSourceId](bool success) {
                                    const auto current = m_installSessions.constFind(entryId);
                                    if (current == m_installSessions.cend()
                                        || current->gameJobId != sessionJobId
                                        || current->sourceId != sessionSourceId)
                                        return;
                                    if (!success)
                                        clearSession(entryId);
                                    else
                                        advanceInstallSession(entryId);
                                });
        return;
    }
    m_jobOrchestrator->setJobPhase(it->gameJobId, QStringLiteral("completed"),
                                   QStringLiteral("Installed"));
    clearSession(entryId);
    m_hooks.reconcileJobInstallState();
}

void InstallSessionService::completePluginDownload(const CatalogEntry& entry, const QString& sourceId,
                                                   const QString& savePath, const QString& libraryId,
                                                   const QString& artifactPath, const QString& jobId)
{
    commitInstalledCatalogGame(entry, sourceId, savePath, libraryId, artifactPath, entry.installKind);
    if (GameInstallSession* session = m_installSessions.contains(entry.id) ? &m_installSessions[entry.id]
                                                                             : nullptr) {
        session->gameInstallDone = true;
        session->installStep = 1;
        syncInstallSessionPhase(entry.id);
        advanceInstallSession(entry.id);
    } else {
        m_jobOrchestrator->setJobPhase(jobId, QStringLiteral("completed"), QStringLiteral("Installed"));
    }
}

void InstallSessionService::cancelEntry(const QString& entryId)
{
    m_installGenerations.remove(entryId);
    m_installingEntries.remove(entryId);
    clearSession(entryId);
}

void InstallSessionService::clearSession(const QString& entryId)
{
    m_installSessions.remove(entryId);
    m_installSelectedAddons.remove(entryId);
}

} // namespace arachnel::core
