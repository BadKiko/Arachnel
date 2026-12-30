#include "torrent_metadata_fetcher.h"
#include "torrent_probe_timing.h"

#include <QElapsedTimer>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>

#include <chrono>

#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/alert_types.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/session_params.hpp>
#include <libtorrent/session_stats.hpp>
#include <libtorrent/settings_pack.hpp>
#include <libtorrent/torrent_flags.hpp>
#include <libtorrent/torrent_handle.hpp>
#include <libtorrent/torrent_status.hpp>

namespace arachnel::core {

namespace {

void applyProbeSessionDefaults(lt::session& session)
{
    lt::settings_pack pack;
    pack.set_int(lt::settings_pack::active_downloads, 1);
    pack.set_int(lt::settings_pack::active_seeds, 0);
    pack.set_bool(lt::settings_pack::enable_dht, true);
    pack.set_bool(lt::settings_pack::enable_lsd, false);
    pack.set_bool(lt::settings_pack::enable_upnp, false);
    pack.set_bool(lt::settings_pack::enable_natpmp, false);
    session.apply_settings(pack);
}

// Removes the probe torrent on every exit path.
struct TorrentRemover
{
    lt::session& session;
    lt::torrent_handle handle;

    ~TorrentRemover()
    {
        try {
            if (handle.is_valid())
                session.remove_torrent(handle);
        } catch (const std::exception&) {
        }
    }
};

void setDhtEnabled(lt::session& session, bool enabled)
{
    lt::settings_pack pack;
    pack.set_bool(lt::settings_pack::enable_dht, enabled);
    session.apply_settings(pack);
}

} // namespace

struct MagnetProbeSession::Session
{
    QTemporaryDir saveDir; // declared first: must outlive the session
    lt::session session{lt::session_params{}};

    Session() { applyProbeSessionDefaults(session); }

    ~Session()
    {
        // Tracker "stopped" announces must not stall app exit.
        lt::settings_pack pack;
        pack.set_int(lt::settings_pack::stop_tracker_timeout, 1);
        session.apply_settings(pack);
    }
};

MagnetProbeSession::MagnetProbeSession() = default;
MagnetProbeSession::~MagnetProbeSession() = default;

void MagnetProbeSession::park()
{
    const std::lock_guard lock(m_mutex);
    if (m_session && m_running == 0 && !m_closing)
        setDhtEnabled(m_session->session, false);
}

void MagnetProbeSession::close()
{
    std::unique_lock lock(m_mutex);
    m_cancelled = true;
    m_closing = true;
    m_idleCv.wait(lock, [this] { return m_running == 0; });
    m_session.reset();
}

QString magnetInfoHashKey(const QString& magnetUri)
{
    static const QRegularExpression re(
        QStringLiteral(R"(btih:([a-fA-F0-9]{40}|[A-Z2-7]{32}))"),
        QRegularExpression::CaseInsensitiveOption);
    const auto match = re.match(magnetUri);
    if (!match.hasMatch())
        return {};
    return match.captured(1).toLower();
}

// Cumulative DHT bytes received, or -1; also empties the alert queue.
qint64 MagnetProbeSession::dhtBytesIn()
{
    static const int metric = lt::find_metric_idx("dht.dht_bytes_in");
    if (metric < 0 || m_cancelled)
        return -1;

    Session* probe = nullptr;
    {
        const std::lock_guard lock(m_mutex);
        if (!m_session || m_cancelled)
            return -1;
        probe = m_session.get();
    }
    // Caller (probe) holds m_running > 0 so close() cannot destroy m_session while in use.
    const std::lock_guard statsLock(m_statsMutex);
    if (m_cancelled)
        return -1;
    lt::session& session = probe->session;
    session.post_session_stats();

    QElapsedTimer timer;
    timer.start();
    qint64 value = -1;
    const bool received = waitForProbe(1000, [&timer] { return timer.elapsed(); },
                                      [this] { return m_cancelled.load(); },
                                      [&](int sliceMs) {
        session.wait_for_alert(std::chrono::milliseconds(sliceMs));
        if (m_cancelled)
            return false;
        std::vector<lt::alert*> alerts;
        session.pop_alerts(&alerts);
        for (lt::alert* alert : alerts) {
            if (const auto* stats = lt::alert_cast<lt::session_stats_alert>(alert)) {
                value = checkedProbeMetric(stats->counters(), metric);
                return true;
            }
        }
        return false;
    });
    return received ? value : -1;
}

ProbeResult MagnetProbeSession::probe(const QString& magnetUri, int timeoutMs)
{
    ProbeResult result;
    if (magnetUri.isEmpty() || m_cancelled)
        return result;

    lt::error_code ec;
    lt::add_torrent_params params = lt::parse_magnet_uri(magnetUri.toStdString(), ec);
    if (ec) {
        result.conclusive = !m_cancelled;
        return result;
    }

    // libtorrent reports failures by throwing; an escaping exception would stall the probe queue.
    try {
        Session* probe = nullptr;
        {
            const std::lock_guard lock(m_mutex);
            if (m_closing || m_cancelled)
                return result;
            if (!m_session)
                m_session = std::make_unique<Session>();
            probe = m_session.get();
            setDhtEnabled(probe->session, true);
            ++m_running;
        }
        // Declared before the remover, so close/parking wait until the torrent is gone.
        const auto done = qScopeGuard([this] {
            const std::lock_guard lock(m_mutex);
            if (--m_running == 0)
                m_idleCv.notify_all();
        });
        if (!probe->saveDir.isValid())
            return result;

        params.save_path = probe->saveDir.path().toStdString();
        params.flags |= lt::torrent_flags::auto_managed;
        params.flags |= lt::torrent_flags::stop_when_ready;

        const lt::torrent_handle handle = probe->session.add_torrent(params, ec);
        if (ec || !handle.is_valid())
            return result;
        const TorrentRemover remover{probe->session, handle};

        const qint64 bytesBefore = dhtBytesIn();
        if (m_cancelled)
            return result;
        handle.resume();
        handle.force_reannounce(0, -1, lt::torrent_handle::ignore_min_interval);

        QElapsedTimer timer;
        timer.start();
        const bool hasMetadata = waitForProbe(timeoutMs, [&timer] { return timer.elapsed(); },
                                              [this] { return m_cancelled.load(); },
                                              [&](int sliceMs) {
            // Alerts may belong to an earlier torrent, so trust only the handle's status.
            if (handle.status().has_metadata)
                return true;
            if (!m_cancelled)
                QThread::msleep(static_cast<unsigned long>(sliceMs));
            return false;
        });

        if (hasMetadata) {
            const std::shared_ptr<const lt::torrent_info> info = handle.torrent_file();
            if (!info)
                return result;
            const lt::file_storage& files = info->files();
            result.fileNames.reserve(static_cast<int>(files.num_files()));
            for (lt::file_index_t i : files.file_range()) {
                if (m_cancelled)
                    return {};
                const std::string path = files.file_path(i);
                if (!path.empty())
                    result.fileNames.append(QString::fromStdString(path));
            }
            if (m_cancelled)
                return {};
            result.conclusive = true;
        } else if (!m_cancelled) {
            // A miss counts only if the DHT, a tracker or a peer answered at all.
            const lt::torrent_status status = handle.status();
            const qint64 bytesAfter = bytesBefore >= 0 ? dhtBytesIn() : -1;
            result.conclusive = probeMissConclusive(bytesBefore, bytesAfter,
                !status.current_tracker.empty(), status.total_download > 0, m_cancelled.load());
        }
    } catch (const std::exception&) {
    }
    return result;
}

} // namespace arachnel::core
