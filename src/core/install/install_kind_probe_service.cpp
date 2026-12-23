#include "install_kind_probe_service.h"
#include "install_analyzer.h"
#include "torrent_metadata_fetcher.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>

namespace arachnel::core {

namespace {

QString cacheFilePath()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + QStringLiteral("/install-kind-cache.json");
}

QString pickMagnet(const QStringList& uris)
{
    for (const QString& uri : uris) {
        if (uri.startsWith(QStringLiteral("magnet:"), Qt::CaseInsensitive))
            return uri;
    }
    return uris.value(0);
}

} // namespace

InstallKindProbeService::InstallKindProbeService(InstallAnalyzer* analyzer, QObject* parent)
    : QObject(parent)
    , m_analyzer(analyzer)
    , m_probeSession(std::make_unique<MagnetProbeSession>())
{
    m_pool.setMaxThreadCount(kMaxConcurrent);
    loadCache();

    m_persistTimer = new QTimer(this);
    m_persistTimer->setSingleShot(true);
    m_persistTimer->setInterval(5000);
    connect(m_persistTimer, &QTimer::timeout, this, &InstallKindProbeService::persistCache);
}

InstallKindProbeService::~InstallKindProbeService()
{
    shutdown();
}

void InstallKindProbeService::shutdown()
{
    if (m_shutDown)
        return;
    m_shutDown = true;
    m_queue.clear();
    m_queuedHashes.clear();
    m_probeSession->cancel();
    m_pool.waitForDone();
    m_pool.start([session = m_probeSession.get()]() { session->close(); });
    m_pool.waitForDone();
}

bool InstallKindProbeService::failedRecently(const QString& hashKey) const
{
    const auto it = m_failedAtMs.constFind(hashKey);
    return it != m_failedAtMs.constEnd()
        && QDateTime::currentMSecsSinceEpoch() - it.value() < kRetryFailedAfterMs;
}

std::optional<InstallKind> InstallKindProbeService::cachedKindForMagnet(
    const QString& magnetUri) const
{
    const QString hashKey = magnetInfoHashKey(magnetUri);
    if (hashKey.isEmpty())
        return std::nullopt;
    const auto it = m_cacheByHash.constFind(hashKey);
    if (it == m_cacheByHash.constEnd())
        return std::nullopt;
    return it.value();
}

void InstallKindProbeService::applyCachedKinds(QVector<CatalogEntry>& entries) const
{
    for (CatalogEntry& entry : entries) {
        const std::optional<InstallKind> cached = cachedKindForMagnet(pickMagnet(entry.magnetUris));
        if (cached)
            entry.installKind = *cached;
    }
}

void InstallKindProbeService::queueCatalog(const QString& sourceId,
                                           const QVector<CatalogEntry>& entries,
                                           const QString& priorityQuery)
{
    if (!m_analyzer)
        return;

    const QString needle = priorityQuery.trimmed().toLower();
    constexpr int kMaxNewTasks = 256;
    int enqueued = 0;

    // Priority pass: matching search titles first (no full-cache sort).
    auto enqueueEntry = [this, &sourceId, &enqueued](const CatalogEntry& entry, bool front) {
        if (enqueued >= kMaxNewTasks)
            return;
        if (entry.sourceId != sourceId)
            return;
        const QString magnet = pickMagnet(entry.magnetUris);
        const QString hashKey = magnetInfoHashKey(magnet);
        if (magnet.isEmpty() || hashKey.isEmpty())
            return;
        if (m_cacheByHash.contains(hashKey))
            return;
        // Still takes a slot, or every refresh would reach deeper and grow the queue.
        if (failedRecently(hashKey)) {
            ++enqueued;
            return;
        }

        ProbeTask task;
        task.entryId = entry.id;
        task.sourceId = sourceId;
        task.magnetUri = magnet;
        task.hashKey = hashKey;
        enqueueTask(task, front);
        ++enqueued;
    };

    if (!needle.isEmpty()) {
        for (const CatalogEntry& entry : entries) {
            if (enqueued >= kMaxNewTasks)
                break;
            if (entry.titleLower.contains(needle))
                enqueueEntry(entry, true);
        }
    }
    for (const CatalogEntry& entry : entries) {
        if (enqueued >= kMaxNewTasks)
            break;
        enqueueEntry(entry, false);
    }

    pumpQueue();
}

void InstallKindProbeService::prioritizeEntry(const QString& sourceId, const QString& entryId,
                                              const QString& magnetUri)
{
    if (!m_analyzer)
        return;

    const QString hashKey = magnetInfoHashKey(magnetUri);
    if (magnetUri.isEmpty() || hashKey.isEmpty())
        return;

    const auto cached = m_cacheByHash.constFind(hashKey);
    if (cached != m_cacheByHash.constEnd()) {
        emit installKindResolved(entryId, cached.value());
        return;
    }

    ProbeTask task;
    task.entryId = entryId;
    task.sourceId = sourceId;
    task.magnetUri = magnetUri;
    task.hashKey = hashKey;
    enqueueTask(task, true);
    pumpQueue();
}

void InstallKindProbeService::setBackgroundProbesEnabled(bool enabled)
{
    if (m_probesEnabled == enabled)
        return;
    m_probesEnabled = enabled;
    if (enabled)
        pumpQueue();
}

void InstallKindProbeService::enqueueTask(ProbeTask task, bool front)
{
    if (m_queuedHashes.contains(task.hashKey) || m_inFlightHashes.contains(task.hashKey))
        return;

    m_queuedHashes.insert(task.hashKey);
    if (front)
        m_queue.prepend(task);
    else
        m_queue.enqueue(task);
}

void InstallKindProbeService::pumpQueue()
{
    if (!m_probesEnabled || m_shutDown)
        return;

    while (m_activeTasks < kMaxConcurrent && !m_queue.isEmpty()) {
        const ProbeTask task = m_queue.dequeue();
        m_queuedHashes.remove(task.hashKey);
        m_inFlightHashes.insert(task.hashKey);
        ++m_activeTasks;

        // `this` and the session outlive the worker: shutdown() waits for the pool.
        m_pool.start([this, session = m_probeSession.get(), task]() {
            const ProbeResult result = session->probe(task.magnetUri);

            QMetaObject::invokeMethod(
                this, [this, task, result]() { finishTask(task, result.fileNames, result.conclusive); },
                Qt::QueuedConnection);
        });
    }
}

void InstallKindProbeService::finishTask(const ProbeTask& task, const QStringList& fileNames,
                                         bool conclusive)
{
    if (m_shutDown)
        return;

    m_inFlightHashes.remove(task.hashKey);
    --m_activeTasks;

    InstallKind kind = InstallKind::PortableArchive;
    bool resolved = false;
    if (!fileNames.isEmpty() && m_analyzer) {
        const InstallPlan plan = m_analyzer->resolveFileNames(task.sourceId, fileNames);
        kind = plan.analysis.kind;
        resolved = plan.analysis.confidence > 0;
    }

    if (resolved) {
        m_failedAtMs.remove(task.hashKey);
        m_cacheByHash.insert(task.hashKey, kind);
        m_persistTimer->start();
        emit installKindResolved(task.entryId, kind);
    } else if (conclusive) {
        m_failedAtMs.insert(task.hashKey, QDateTime::currentMSecsSinceEpoch());
    }

    pumpQueue();

    // Drained or disabled: silence the idle DHT node.
    if (m_activeTasks == 0)
        m_pool.start([session = m_probeSession.get()]() { session->park(); });
}

void InstallKindProbeService::persistCache() const
{
    QJsonObject root;
    for (auto it = m_cacheByHash.constBegin(); it != m_cacheByHash.constEnd(); ++it)
        root.insert(it.key(), static_cast<int>(it.value()));

    QFile file(cacheFilePath());
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return;
    file.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
}

void InstallKindProbeService::loadCache()
{
    QFile file(cacheFilePath());
    if (!file.open(QIODevice::ReadOnly))
        return;

    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject())
        return;

    const QJsonObject root = document.object();
    for (auto it = root.begin(); it != root.end(); ++it) {
        const int raw = it.value().toInt(static_cast<int>(InstallKind::PortableArchive));
        if (raw >= static_cast<int>(InstallKind::PortableArchive)
            && raw <= static_cast<int>(InstallKind::FixDownload)) {
            m_cacheByHash.insert(it.key(), static_cast<InstallKind>(raw));
        }
    }
}

} // namespace arachnel::core
