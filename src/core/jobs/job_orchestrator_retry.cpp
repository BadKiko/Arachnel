#include "job_orchestrator.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QtConcurrentRun>

namespace arachnel::core {
namespace {

bool matchesArtifact(const JobEntry& job)
{
    const QFileInfo info(job.artifactPath);
    const QString parent = QFileInfo(info.absolutePath()).canonicalFilePath();
    const QString expectedParent = QFileInfo(job.savePath).canonicalFilePath();
    if (info.isSymLink() || !info.isFile() || parent.isEmpty() || parent != expectedParent
        || info.size() != job.httpArtifactSize)
        return false;
    QFile file(job.artifactPath);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file) || file.error() != QFileDevice::NoError)
        return false;
    const QFileInfo after(job.artifactPath);
    return !after.isSymLink() && after.size() == info.size()
           && after.lastModified() == info.lastModified()
           && after.canonicalFilePath() == info.canonicalFilePath()
           && hash.result() == job.httpArtifactSha256;
}

} // namespace

void JobOrchestrator::verifyHttpInstallRetry(const JobEntry& job)
{
    if (m_httpRetryChecks.contains(job.id))
        return;
    m_httpRetryChecks.insert(job.id);
    auto* watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcher<bool>::finished, this, [this, watcher, job] {
        m_httpRetryChecks.remove(job.id);
        const bool valid = watcher->result();
        watcher->deleteLater();
        const JobEntry* current = m_jobStore->jobById(job.id);
        if (!current || current->status != QStringLiteral("failed")
            || current->installRetryReason != QStringLiteral("proton-required-v1")
            || current->entryId != job.entryId || current->sourceId != job.sourceId
            || current->artifactPath != job.artifactPath || current->savePath != job.savePath
            || current->httpArtifactSha256 != job.httpArtifactSha256
            || current->httpArtifactSize != job.httpArtifactSize)
            return;
        if (!valid) {
            JobEntry rejected = *current;
            rejected.installRetryReason.clear();
            rejected.detail = QStringLiteral("Install failed: downloaded file changed; retry download");
            updateJobInModel(rejected);
            persistJob(rejected);
            flushPersistence();
            return;
        }
        emit downloadCompleted(job.id, job.entryId, job.sourceId, job.artifactPath,
                               job.kind, job.libraryId);
    });
    watcher->setFuture(QtConcurrent::run([job] { return matchesArtifact(job); }));
}

} // namespace arachnel::core
