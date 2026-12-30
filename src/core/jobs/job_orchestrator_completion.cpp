#include "job_orchestrator.h"

#include "http_download_session.h"
#include "job_status.h"
#include "torrent_session.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>

namespace arachnel::core {
namespace {
QString isoNow() { return QDateTime::currentDateTimeUtc().toString(Qt::ISODate); }
} // namespace

void JobOrchestrator::completePluginDownload(const QString& jobId, const QString& installPath)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;
    JobEntry job = jobFromModelRow(row);
    job.status = QStringLiteral("completed");
    job.progress = 100;
    job.detail = QStringLiteral("Installed");
    job.artifactPath = installPath;
    job.completedAt = isoNow();
    updateJobInModel(job);
    persistJob(job);
    const JobKind kind = m_jobKinds.value(jobId, job.kind);
    m_jobKinds.remove(jobId);
    m_pluginSpeed.remove(jobId);
    m_pluginEstimatedTotal.remove(jobId);
    emit downloadCompleted(jobId, job.entryId, job.sourceId, installPath, kind, job.libraryId);
}

void JobOrchestrator::failPluginDownload(const QString& jobId, const QString& error)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;
    JobEntry job = jobFromModelRow(row);
    job.status = QStringLiteral("failed");
    job.detail = error.isEmpty() ? QStringLiteral("Failed") : error;
    job.completedAt = isoNow();
    updateJobInModel(job);
    persistJob(job);
    m_jobKinds.remove(jobId);
    m_pluginSpeed.remove(jobId);
    m_pluginEstimatedTotal.remove(jobId);
    emit downloadFailed(jobId, job.detail);
}

QString JobOrchestrator::startAddonDownload(const CatalogEntry& parent,
                                            const CatalogComponent& addon)
{
    const QString existing = findExistingJobId(addon.id, parent.id);
    if (!existing.isEmpty()) {
        const int row = m_jobs->indexOfJob(existing);
        if (row >= 0) {
            const QString status = m_jobs->data(m_jobs->index(row, 0), JobModel::StatusRole).toString();
            if (status != QStringLiteral("failed") && status != QStringLiteral("cancelled"))
                return existing;
        }
    }

    const QString saveSubdir = QStringLiteral("addons/%1/%2").arg(parent.id, addon.id);
    const QString title = QStringLiteral("Add-on %1 - %2").arg(parent.title, addon.title);
    const QString libId = m_settings->defaultLibraryId();

    if (addon.delivery == ComponentDelivery::Direct) {
        QString url = addon.downloadUrl;
        if (url.isEmpty())
            url = addon.magnetUris.value(0);
        if (url.isEmpty() || !url.startsWith(QStringLiteral("http"), Qt::CaseInsensitive))
            return {};

        QString referer = addon.referer;
        if (referer.isEmpty() && !addon.getfileUrl.isEmpty())
            referer = addon.getfileUrl;

        return createJob(title, JobKind::Download, addon.id, parent.sourceId, url, saveSubdir,
                         parent.coverUrl, libId, parent.id, true, referer);
    }

    const QString magnet = pickMagnet(addon.magnetUris);
    if (magnet.isEmpty())
        return {};

    return createJob(title, JobKind::Download, addon.id, parent.sourceId, magnet, saveSubdir,
                     parent.coverUrl, libId, parent.id);
}

void JobOrchestrator::cancelJob(const QString& jobId)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;

    JobEntry job = jobFromModelRow(row);
    if (isJobTerminal(job.status))
        return;
    // Copy/move between drives can't be aborted cleanly mid-flight.
    if (job.kind == JobKind::Move)
        return;

    if (job.pluginDownload) {
        // CoreController/PluginHost cancel the plugin work; mark job here.
    } else if (job.httpDownload) {
        m_http->cancel(jobId);
    } else if (isJobRunning(job.status) || job.status == QStringLiteral("starting")) {
        m_torrent->cancel(jobId, true);
    } else {
        m_torrent->removeResumeFile(jobId);
    }

    job.status = QStringLiteral("cancelled");
    job.detail = QStringLiteral("Cancelled");
    job.completedAt = isoNow();
    updateJobInModel(job);
    persistJob(job);
    m_jobKinds.remove(jobId);
    m_pluginSpeed.remove(jobId);
    m_pluginEstimatedTotal.remove(jobId);
}

void JobOrchestrator::toggleJobPause(const QString& jobId)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;

    JobEntry job = jobFromModelRow(row);
    if (isJobTerminal(job.status) || job.httpDownload)
        return;
    // Plugin-owned pause is driven by CoreController -> PluginHost; this path is torrents only.
    if (job.pluginDownload)
        return;

    if (job.status == QStringLiteral("paused")) {
        m_torrent->setPaused(jobId, false);
        job.status = QStringLiteral("starting");
        job.detail = QStringLiteral("Resuming…");
    } else if (isJobRunning(job.status)) {
        m_torrent->setPaused(jobId, true);
        job.status = QStringLiteral("paused");
        job.detail = QStringLiteral("Paused");
    } else {
        return;
    }

    updateJobInModel(job);
    persistJob(job);
}

void JobOrchestrator::setPluginDownloadPaused(const QString& jobId, bool paused)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;
    JobEntry job = jobFromModelRow(row);
    if (!job.pluginDownload || isJobTerminal(job.status))
        return;
    if (paused) {
        job.status = QStringLiteral("paused");
        m_pluginSpeed.remove(jobId);
        if (job.bytesDownloaded > 0 || job.totalBytes > 0)
            job.detail = buildTransferDetail(job.bytesDownloaded, job.totalBytes, 0);
        else
            job.detail = QStringLiteral("Paused");
    } else {
        job.status = QStringLiteral("downloading");
        job.detail = QStringLiteral("Resuming…");
    }
    updateJobInModel(job);
    persistJob(job);
}

void JobOrchestrator::removeJob(const QString& jobId)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;

    JobEntry job = jobFromModelRow(row);
    if (!isJobTerminal(job.status)) {
        if (job.pluginDownload) {
            // cancelled via cancelJob path when user cancels first
        } else if (job.httpDownload) {
            if (isJobRunning(job.status) || job.status == QStringLiteral("starting"))
                m_http->cancel(jobId);
        } else if (isJobRunning(job.status) || job.status == QStringLiteral("starting")) {
            m_torrent->cancel(jobId, false);
        } else {
            m_torrent->removeResumeFile(jobId);
        }
    } else if (!job.httpDownload && !job.pluginDownload) {
        m_torrent->removeResumeFile(jobId);
    }

    m_jobs->removeJob(jobId);
    m_jobStore->removeJob(jobId);
    m_jobKinds.remove(jobId);
}

void JobOrchestrator::retryJob(const QString& jobId)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;

    JobEntry job = jobFromModelRow(row);
    if (job.status != QStringLiteral("failed") && job.status != QStringLiteral("cancelled"))
        return;
    if (job.pluginDownload) {
        preparePluginJobResume(jobId);
        emit pluginDownloadResumeRequested(jobId);
        return;
    }
    // Older jobs without integrity metadata follow the ordinary download retry.
    if (job.httpDownload && job.status == QStringLiteral("failed")
        && job.installRetryReason == QStringLiteral("proton-required-v1")
        && job.httpArtifactSha256.size() == 32 && job.httpArtifactSize > 0) {
        if (!QFileInfo::exists(job.artifactPath) && !QFileInfo(job.artifactPath).isSymLink()) {
            job.installRetryReason.clear();
            persistJob(job);
            retryJob(jobId);
            return;
        }
        verifyHttpInstallRetry(job);
        return;
    }
    if (job.magnetUri.isEmpty())
        return;

    if (!job.httpDownload)
        m_torrent->removeResumeFile(jobId);

    job.status = QStringLiteral("starting");
    job.progress = 0;
    job.detail = job.httpDownload ? QStringLiteral("Downloading…") : QStringLiteral("Connecting…");
    job.bytesDownloaded = 0;
    job.totalBytes = 0;
    job.artifactPath.clear();
    job.httpArtifactSha256.clear();
    job.httpArtifactSize = -1;
    job.installRetryReason.clear();
    job.completedAt.clear();
    m_jobKinds.insert(jobId, job.kind);
    updateJobInModel(job);
    persistJob(job);
    if (job.httpDownload)
        startHttp(job);
    else
        startTorrent(job);
}

void JobOrchestrator::preparePluginJobResume(const QString& jobId)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;
    JobEntry job = jobFromModelRow(row);
    if (!job.pluginDownload)
        return;
    job.status = QStringLiteral("starting");
    job.detail = QStringLiteral("Resuming…");
    job.completedAt.clear();
    // Keep progress/bytes so the bar doesn't jump to 0 on resume.
    m_jobKinds.insert(jobId, job.kind);
    updateJobInModel(job);
    persistJob(job);
}

QVector<QString> JobOrchestrator::pluginJobsNeedingResume() const
{
    QVector<QString> out;
    for (int i = 0; i < m_jobs->rowCount(); ++i) {
        const JobEntry job = jobFromModelRow(i);
        if (!job.pluginDownload || isJobTerminal(job.status))
            continue;
        out.append(job.id);
    }
    return out;
}

void JobOrchestrator::clearFinishedJobs()
{
    QVector<JobEntry> remaining;
    remaining.reserve(m_jobs->rowCount());
    for (int i = 0; i < m_jobs->rowCount(); ++i) {
        const JobEntry job = jobFromModelRow(i);
        if (isJobTerminal(job.status))
            m_jobKinds.remove(job.id);
        else
            remaining.append(job);
    }
    m_jobs->setJobs(remaining);
    m_jobStore->setJobs(remaining);
}

void JobOrchestrator::setFinishedJobKeepPredicate(std::function<bool(const JobEntry&)> keep)
{
    m_keepFinishedJob = std::move(keep);
}

void JobOrchestrator::pruneFinishedJobs()
{
    const QDateTime cutoff = QDateTime::currentDateTimeUtc().addMSecs(-kFinishedJobTtlMs);
    QVector<QString> expired;
    for (int i = 0; i < m_jobs->rowCount(); ++i) {
        const JobEntry job = jobFromModelRow(i);
        if (!isJobTerminal(job.status))
            continue;
        // Do not expire jobs that still offer install/folder actions (#77).
        if (m_keepFinishedJob && m_keepFinishedJob(job))
            continue;

        QDateTime done = QDateTime::fromString(job.completedAt, Qt::ISODate);
        if (!done.isValid())
            done = QDateTime::fromString(job.createdAt, Qt::ISODate);
        if (!done.isValid() || done.toUTC() <= cutoff)
            expired.append(job.id);
    }
    for (const QString& jobId : expired)
        removeJob(jobId);
}

void JobOrchestrator::setJobPhase(const QString& jobId, const QString& status,
                                  const QString& detail)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;

    JobEntry job = jobFromModelRow(row);
    job.status = status;
    job.detail = detail;
    job.installRetryReason.clear();
    if (isJobTerminal(status))
        job.completedAt = isoNow();
    else
        job.completedAt.clear();
    updateJobInModel(job);
    persistJob(job);
}

void JobOrchestrator::setProtonRequired(const QString& jobId)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;
    JobEntry job = jobFromModelRow(row);
    job.installRetryReason = QStringLiteral("proton-required-v1");
    job.status = QStringLiteral("failed");
    job.detail = QStringLiteral("Install failed: Proton required");
    job.completedAt = isoNow();
    updateJobInModel(job);
    persistJob(job);
    flushPersistence();
}

void JobOrchestrator::onTorrentFinished(const QString& jobId, const QString& savePath)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;

    JobEntry job = jobFromModelRow(row);
    const JobKind kind = m_jobKinds.value(jobId, JobKind::Download);

    job.status = QStringLiteral("completed");
    job.progress = 100;
    job.detail = QStringLiteral("Download complete");
    job.artifactPath = savePath;
    job.completedAt = isoNow();
    updateJobInModel(job);
    persistJob(job);

    emit downloadCompleted(jobId, job.entryId, job.sourceId, savePath, kind, job.libraryId);
    m_jobKinds.remove(jobId);
}

void JobOrchestrator::onTorrentFailed(const QString& jobId, const QString& error)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row >= 0) {
        JobEntry job = jobFromModelRow(row);
        job.status = QStringLiteral("failed");
        job.detail = error;
        job.completedAt = isoNow();
        updateJobInModel(job);
        persistJob(job);
    }

    emit downloadFailed(jobId, error);
    m_jobKinds.remove(jobId);
}

void JobOrchestrator::onHttpProgress(const QString& jobId, int progress, qint64 downloaded,
                                     qint64 total)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;

    JobEntry job = jobFromModelRow(row);
    job.progress = progress;
    job.bytesDownloaded = downloaded;
    job.totalBytes = total;
    job.status = QStringLiteral("downloading");

    int rate = 0;
    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    const auto it = m_pluginSpeed.constFind(jobId);
    if (it != m_pluginSpeed.cend() && nowMs > it->ms && downloaded >= it->bytes) {
        const qint64 dt = nowMs - it->ms;
        if (dt >= 200)
            rate = static_cast<int>((downloaded - it->bytes) * 1000 / dt);
    }
    m_pluginSpeed.insert(jobId, {downloaded, nowMs});

    job.detail = buildTransferDetail(downloaded, total, rate);
    updateJobInModel(job);
    persistJob(job);
}

void JobOrchestrator::onHttpFinished(const QString& jobId, const QString& filePath,
                                     const QByteArray& sha256, qint64 size)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row < 0)
        return;

    JobEntry job = jobFromModelRow(row);
    const JobKind kind = m_jobKinds.value(jobId, JobKind::Download);

    job.status = QStringLiteral("completed");
    job.progress = 100;
    job.detail = QStringLiteral("Download complete");
    job.artifactPath = filePath;
    job.httpArtifactSha256 = sha256;
    job.httpArtifactSize = size;
    job.installRetryReason.clear();
    job.completedAt = isoNow();
    updateJobInModel(job);
    persistJob(job);

    emit downloadCompleted(jobId, job.entryId, job.sourceId, filePath, kind, job.libraryId);
    m_jobKinds.remove(jobId);
}

void JobOrchestrator::onHttpFailed(const QString& jobId, const QString& error)
{
    const int row = m_jobs->indexOfJob(jobId);
    if (row >= 0) {
        JobEntry job = jobFromModelRow(row);
        if (!job.savePath.isEmpty())
            QDir().rmdir(job.savePath);
        job.status = QStringLiteral("failed");
        job.detail = error;
        job.completedAt = isoNow();
        updateJobInModel(job);
        persistJob(job);
    }

    emit downloadFailed(jobId, error);
    m_jobKinds.remove(jobId);
}

} // namespace arachnel::core
