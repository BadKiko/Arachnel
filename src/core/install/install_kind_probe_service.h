#pragma once

#include "catalog_types.h"
#include "install_kind.h"

#include <QObject>
#include <QHash>
#include <QQueue>
#include <QSet>
#include <QString>
#include <QThreadPool>

#include <memory>

class QTimer;

namespace arachnel::core {

class InstallAnalyzer;
class MagnetProbeSession;

class InstallKindProbeService : public QObject
{
    Q_OBJECT

public:
    explicit InstallKindProbeService(InstallAnalyzer* analyzer, QObject* parent = nullptr);
    ~InstallKindProbeService() override;

    std::optional<InstallKind> cachedKindForMagnet(const QString& magnetUri) const;
    void applyCachedKinds(QVector<CatalogEntry>& entries) const;

    void queueCatalog(const QString& sourceId, const QVector<CatalogEntry>& entries,
                      const QString& priorityQuery = {});
    void prioritizeEntry(const QString& sourceId, const QString& entryId,
                         const QString& magnetUri);

    void setBackgroundProbesEnabled(bool enabled);

    // Cancels probes and waits for the worker; nothing runs afterwards.
    void shutdown();

signals:
    void installKindResolved(const QString& entryId, InstallKind kind);

private:
    struct ProbeTask {
        QString entryId;
        QString sourceId;
        QString magnetUri;
        QString hashKey;
    };

    void enqueueTask(ProbeTask task, bool front = false);
    void pumpQueue();
    void finishTask(const ProbeTask& task, const QStringList& fileNames, bool conclusive);
    bool failedRecently(const QString& hashKey) const;
    void persistCache() const;
    void loadCache();

    InstallAnalyzer* m_analyzer = nullptr;
    QQueue<ProbeTask> m_queue;
    QSet<QString> m_queuedHashes;
    QSet<QString> m_inFlightHashes;
    QHash<QString, InstallKind> m_cacheByHash;
    QHash<QString, qint64> m_failedAtMs; // this run only
    std::unique_ptr<MagnetProbeSession> m_probeSession;
    QThreadPool m_pool; // own pool, so shutdown() waits for probes only
    bool m_shutDown = false;
    int m_activeTasks = 0;
    bool m_probesEnabled = true;
    QTimer* m_persistTimer = nullptr;

    static constexpr int kMaxConcurrent = 1;
    static constexpr qint64 kRetryFailedAfterMs = 6 * 60 * 60 * 1000;
};

} // namespace arachnel::core
