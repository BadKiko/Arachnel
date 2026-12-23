#include "torrent_metadata_fetcher.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QThread>

#include <libtorrent/add_torrent_params.hpp>
#include <libtorrent/alert_types.hpp>
#include <libtorrent/magnet_uri.hpp>
#include <libtorrent/session.hpp>
#include <libtorrent/session_params.hpp>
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
    if (m_session && m_running == 0)
        setDhtEnabled(m_session->session, false);
}

void MagnetProbeSession::close()
{
    const std::lock_guard lock(m_mutex);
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

std::optional<QStringList> MagnetProbeSession::fetchFileNames(const QString& magnetUri,
                                                             int timeoutMs)
{
    if (magnetUri.isEmpty() || m_cancelled)
        return std::nullopt;

    lt::error_code ec;
    lt::add_torrent_params params = lt::parse_magnet_uri(magnetUri.toStdString(), ec);
    if (ec)
        return std::nullopt;

    // libtorrent reports failures by throwing; an escaping exception would stall the probe queue.
    try {
        Session* probe = nullptr;
        {
            const std::lock_guard lock(m_mutex);
            if (!m_session)
                m_session = std::make_unique<Session>();
            probe = m_session.get();
            setDhtEnabled(probe->session, true);
            ++m_running;
        }
        // Declared before the remover, so parking waits until the torrent is gone.
        const auto done = qScopeGuard([this] {
            const std::lock_guard lock(m_mutex);
            --m_running;
        });
        if (!probe->saveDir.isValid())
            return std::nullopt;

        params.save_path = probe->saveDir.path().toStdString();
        params.flags |= lt::torrent_flags::auto_managed;
        params.flags |= lt::torrent_flags::stop_when_ready;

        const lt::torrent_handle handle = probe->session.add_torrent(params, ec);
        if (ec || !handle.is_valid())
            return std::nullopt;
        const TorrentRemover remover{probe->session, handle};

        handle.resume();
        handle.force_reannounce(0, -1, lt::torrent_handle::ignore_min_interval);

        const qint64 deadline = QDateTime::currentMSecsSinceEpoch() + timeoutMs;
        bool hasMetadata = false;
        while (!m_cancelled && QDateTime::currentMSecsSinceEpoch() < deadline) {
            // Drain only: alerts may belong to an earlier torrent, so trust the handle's status.
            std::vector<lt::alert*> alerts;
            probe->session.pop_alerts(&alerts);

            if (handle.status().has_metadata) {
                hasMetadata = true;
                break;
            }
            QThread::msleep(100);
        }

        QStringList names;
        if (hasMetadata) {
            if (const std::shared_ptr<const lt::torrent_info> info = handle.torrent_file()) {
                const lt::file_storage& files = info->files();
                names.reserve(static_cast<int>(files.num_files()));
                for (lt::file_index_t i : files.file_range()) {
                    const std::string path = files.file_path(i);
                    if (!path.empty())
                        names.append(QString::fromStdString(path));
                }
            }
        }

        if (names.isEmpty())
            return std::nullopt;
        return names;
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

} // namespace arachnel::core
