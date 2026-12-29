#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QPointer>
#include <QSet>
#include <QStandardPaths>
#include <QStringList>
#include <QTimer>
#include <QVector>

#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/alert_types.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/read_resume_data.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/session_params.hpp>
#include <libtorrent/settings_pack.hpp>
#include <libtorrent/torrent_handle.hpp>
#include <libtorrent/torrent_status.hpp>
#include <libtorrent/torrent_flags.hpp>
#include <libtorrent/write_resume_data.hpp>

namespace {

lt::session_params torrentSessionParams()
{
    lt::session_params params{};
#ifdef ARACHNEL_TORRENT_ISOLATED_TEST
    params.settings.set_str(lt::settings_pack::listen_interfaces, "");
    params.settings.set_bool(lt::settings_pack::enable_dht, false);
    params.settings.set_bool(lt::settings_pack::enable_lsd, false);
    params.settings.set_bool(lt::settings_pack::enable_upnp, false);
    params.settings.set_bool(lt::settings_pack::enable_natpmp, false);
    params.settings.set_bool(lt::settings_pack::enable_incoming_tcp, false);
    params.settings.set_bool(lt::settings_pack::enable_outgoing_tcp, false);
    params.settings.set_bool(lt::settings_pack::enable_incoming_utp, false);
    params.settings.set_bool(lt::settings_pack::enable_outgoing_utp, false);
#endif
    return params;
}

QString statusStateLabel(const lt::torrent_status& status)
{
    switch (status.state) {
    case lt::torrent_status::checking_files:
        return QStringLiteral("checking");
    case lt::torrent_status::downloading_metadata:
        return QStringLiteral("metadata");
    case lt::torrent_status::downloading:
        return QStringLiteral("downloading");
    case lt::torrent_status::finished:
        return QStringLiteral("finished");
    case lt::torrent_status::seeding:
        return QStringLiteral("seeding");
    default:
        // Magnets often sit in checking_resume_data / unknown before metadata arrives.
        if (!status.has_metadata)
            return QStringLiteral("metadata");
        return QStringLiteral("queued");
    }
}

QString libtorrentErrorMessage(const lt::error_code& ec)
{
    const std::string& msg = ec.message();
    if (msg.empty())
        return QCoreApplication::translate("Core", "Torrent error %1").arg(ec.value());

    QString text = QString::fromUtf8(msg.data(), static_cast<int>(msg.size()));
    if (text.contains(QChar::ReplacementCharacter))
        text = QString::fromLocal8Bit(msg.data(), static_cast<int>(msg.size()));
    if (text.isEmpty())
        return QCoreApplication::translate("Core", "Torrent error %1").arg(ec.value());
    return text;
}

} // namespace

namespace arachnel::core {

struct TorrentSession::Impl
{
    lt::session session{torrentSessionParams()};
    QHash<QString, lt::torrent_handle> handles;
    QHash<QString, QString> savePaths;
    QHash<QString, QString> magnetUris;
    QSet<QString> pausedJobs;
    QHash<QString, qint64> metadataStallSinceMs;
    QHash<QString, qint64> lastPeerRefreshMs;
    QHash<QString, quint64> jobGenerations;
    quint64 nextJobGeneration = 0;
    QVector<lt::torrent_handle> retiringHandles;
    struct ResumeRequest {
        lt::torrent_handle handle;
        quint64 generation = 0;
    };
    QHash<QString, ResumeRequest> pendingResume;
    QHash<QString, quint64> shutdownResumeRefresh;
#ifdef ARACHNEL_TORRENT_ISOLATED_TEST
    int testResumeWaitMs = 2000;
#endif

    // Last values sent through torrentProgress(): an unchanged tick (paused, stalled, idle
    // seeding) is not re-emitted.
    struct ProgressSnapshot
    {
        int progress = -1;
        qint64 downloaded = -1;
        qint64 total = -1;
        int downloadRate = -1;
        int peers = -1;
        QString state;

        bool operator==(const ProgressSnapshot& o) const
        {
            return progress == o.progress && downloaded == o.downloaded && total == o.total
                && downloadRate == o.downloadRate && peers == o.peers && state == o.state;
        }
    };
    QHash<QString, ProgressSnapshot> lastProgress;

    void forgetJob(const QString& jobId, bool keepGeneration = false)
    {
        handles.remove(jobId);
        savePaths.remove(jobId);
        magnetUris.remove(jobId);
        pausedJobs.remove(jobId);
        metadataStallSinceMs.remove(jobId);
        lastPeerRefreshMs.remove(jobId);
        lastProgress.remove(jobId);
        pendingResume.remove(jobId);
        shutdownResumeRefresh.remove(jobId);
        if (!keepGeneration)
            jobGenerations.remove(jobId);
    }

    bool hasHandle(const lt::torrent_handle& handle) const
    {
        for (auto it = handles.cbegin(); it != handles.cend(); ++it) {
            if (it.value() == handle)
                return true;
        }
        return false;
    }

    QStringList takeResumeJobs(const lt::torrent_handle& handle)
    {
        QStringList jobIds;
        for (auto it = pendingResume.begin(); it != pendingResume.end();) {
            if (it->handle != handle) {
                ++it;
                continue;
            }
            const QString jobId = it.key();
            const quint64 generation = it->generation;
            it = pendingResume.erase(it);
            if (handles.contains(jobId) && handles.value(jobId) == handle
                && jobGenerations.value(jobId) == generation && generation != 0)
                jobIds.append(jobId);
        }
        return jobIds;
    }

    QStringList takeFailedResumeJobs(const lt::torrent_handle& handle)
    {
        return takeResumeJobs(handle);
    }

    void pruneRetiringHandles()
    {
        for (qsizetype i = retiringHandles.size(); i > 0; --i) {
            if (!retiringHandles.at(i - 1).is_valid())
                retiringHandles.removeAt(i - 1);
        }
    }
};

namespace {

constexpr int kMetadataKickAfterMs = 3000;

// `status` is the tick's single handle.status() snapshot: every status() call is a blocking
// round trip to the libtorrent session thread.
void kickStalledMetadata(const QString& jobId, lt::torrent_handle handle,
                         const lt::torrent_status& status,
                         QHash<QString, qint64>& metadataStallSinceMs)
{
    if (!handle.is_valid())
        return;

    if (status.state != lt::torrent_status::downloading_metadata) {
        metadataStallSinceMs.remove(jobId);
        return;
    }

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 since = metadataStallSinceMs.value(jobId, now);
    if (!metadataStallSinceMs.contains(jobId))
        metadataStallSinceMs.insert(jobId, now);

    if (status.num_peers > 0 || status.download_rate > 0) {
        metadataStallSinceMs.remove(jobId);
        return;
    }

    if (now - since < kMetadataKickAfterMs)
        return;

    handle.resume();
    handle.force_reannounce(0, -1, lt::torrent_handle::ignore_min_interval);
    handle.force_dht_announce();
    metadataStallSinceMs.insert(jobId, now);
}

} // namespace
