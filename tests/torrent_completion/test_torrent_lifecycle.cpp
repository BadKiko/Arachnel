#include <QtTest>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QTemporaryDir>
#include <QTimer>
#include <libtorrent/torrent_info.hpp>
#include <memory>

#define private public
#include "torrent_session.h"
#undef private
#include "torrent_session_internal.h"
} // namespace arachnel::core

using namespace arachnel::core;

class TorrentLifecycleTest : public QObject
{
    Q_OBJECT
private slots:
    void activeTimersAreNotRestarted()
    {
        TorrentSession session;
        session.m_impl->handles.insert(QStringLiteral("job"), lt::torrent_handle{});
        session.updateIdleTimers();
        QVERIFY(session.m_pollTimer->isActive());
        QVERIFY(session.m_resumeTimer->isActive());
        const int pollId = session.m_pollTimer->timerId();
        const int resumeId = session.m_resumeTimer->timerId();
        session.updateIdleTimers();
        session.updateIdleTimers();
        QCOMPARE(session.m_pollTimer->timerId(), pollId);
        QCOMPARE(session.m_resumeTimer->timerId(), resumeId);
        session.m_impl->forgetJob(QStringLiteral("job"));
        session.updateIdleTimers();
        QVERIFY(!session.m_pollTimer->isActive());
        QVERIFY(!session.m_resumeTimer->isActive());
    }

    void duplicateHandleIsRejected()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString sentinelPath = dir.filePath(QStringLiteral("user-data"));
        QFile sentinel(sentinelPath);
        QVERIFY(sentinel.open(QIODevice::WriteOnly));
        QCOMPARE(sentinel.write("keep"), qint64(4));
        sentinel.close();

        TorrentSession session;
        const QString magnet = QStringLiteral(
            "magnet:?xt=urn:btih:0123456789012345678901234567890123456789");
        QVERIFY(session.addJob(QStringLiteral("first"), magnet, dir.path()));
        QVERIFY(session.m_impl->handles.value(QStringLiteral("first")).trackers().empty());
        session.setPaused(QStringLiteral("first"), true);
        QVERIFY(session.isPaused(QStringLiteral("first")));
        QVERIFY(!session.addJob(QStringLiteral("second"), magnet, dir.path()));
        QTemporaryDir otherDir;
        QVERIFY(otherDir.isValid());
        QVERIFY(!session.addJob(QStringLiteral("third"), magnet, otherDir.path()));
        QVERIFY(session.isPaused(QStringLiteral("first")));
        QVERIFY(session.m_impl->handles.contains(QStringLiteral("first")));
        QVERIFY(!session.m_impl->handles.contains(QStringLiteral("second")));
        QVERIFY(!session.m_impl->handles.contains(QStringLiteral("third")));
        session.cancel(QStringLiteral("first"), false);
        QVERIFY(!session.isPaused(QStringLiteral("first")));
        QVERIFY(session.m_impl->handles.isEmpty());
        QVERIFY(QFile::exists(sentinelPath));
    }

    void isolatedSettingsAreAppliedAtConstruction()
    {
        TorrentSession session;
        const auto settings = session.m_impl->session.get_settings();
        QVERIFY(settings.get_str(lt::settings_pack::listen_interfaces).empty());
        QVERIFY(!settings.get_bool(lt::settings_pack::enable_dht));
        QVERIFY(!settings.get_bool(lt::settings_pack::enable_lsd));
        QVERIFY(!settings.get_bool(lt::settings_pack::enable_upnp));
        QVERIFY(!settings.get_bool(lt::settings_pack::enable_natpmp));
        QVERIFY(!settings.get_bool(lt::settings_pack::enable_incoming_tcp));
        QVERIFY(!settings.get_bool(lt::settings_pack::enable_outgoing_tcp));
        QVERIFY(!settings.get_bool(lt::settings_pack::enable_incoming_utp));
        QVERIFY(!settings.get_bool(lt::settings_pack::enable_outgoing_utp));
    }

    void completedTorrentIsReleasedOnce()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QByteArray payload("local synthetic torrent payload");
        QFile payloadFile(dir.filePath(QStringLiteral("payload.bin")));
        QVERIFY(payloadFile.open(QIODevice::WriteOnly));
        QCOMPARE(payloadFile.write(payload), qint64(payload.size()));
        payloadFile.close();

        QByteArray metainfo("d4:infod6:lengthi");
        metainfo += QByteArray::number(payload.size());
        metainfo += "e4:name11:payload.bin12:piece lengthi16384e6:pieces20:";
        metainfo += QCryptographicHash::hash(payload, QCryptographicHash::Sha1);
        metainfo += "ee";
        const QString torrentPath = dir.filePath(QStringLiteral("fixture.torrent"));
        QFile torrentFile(torrentPath);
        QVERIFY(torrentFile.open(QIODevice::WriteOnly));
        QCOMPARE(torrentFile.write(metainfo), qint64(metainfo.size()));
        torrentFile.close();

        TorrentSession session;
        lt::error_code error;
        auto info = std::make_shared<lt::torrent_info>(torrentPath.toStdString(), error);
        QVERIFY(!error);
        lt::add_torrent_params params;
        params.ti = info;
        params.save_path = dir.path().toStdString();
        params.flags |= lt::torrent_flags::seed_mode;
        params.flags &= ~lt::torrent_flags::paused;
        params.flags &= ~lt::torrent_flags::auto_managed;
        const lt::torrent_handle handle = session.m_impl->session.add_torrent(params, error);
        QVERIFY(!error);
        QVERIFY(handle.is_valid());
        QTRY_VERIFY_WITH_TIMEOUT((handle.status().state == lt::torrent_status::seeding
                                  || handle.status().state == lt::torrent_status::finished)
                                 && handle.status().total_wanted > 0
                                 && handle.status().total_wanted_done >= handle.status().total_wanted,
                                 10000);

        const QString id = QStringLiteral("finished-fixture");
        session.m_impl->handles.insert(id, handle);
        session.m_impl->savePaths.insert(id, dir.path());
        session.m_impl->jobGenerations.insert(id, ++session.m_impl->nextJobGeneration);
        session.m_impl->metadataStallSinceMs.insert(id, 1);
        session.m_impl->lastPeerRefreshMs.insert(id, 1);
        session.m_impl->lastProgress.insert(id, TorrentSession::Impl::ProgressSnapshot{});
        QSignalSpy finished(&session, &TorrentSession::torrentFinished);
        QSignalSpy failed(&session, &TorrentSession::torrentFailed);
        bool detachedBeforeSignal = false;
        connect(&session, &TorrentSession::torrentFinished, &session,
                [&](const QString& jobId, const QString&) {
                    detachedBeforeSignal = !session.m_impl->handles.contains(jobId)
                        && !session.m_impl->lastProgress.contains(jobId)
                        && !session.m_impl->lastPeerRefreshMs.contains(jobId)
                        && !session.m_impl->metadataStallSinceMs.contains(jobId);
                    session.pollAlerts();
                });
        session.pollAlerts();
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished.at(0).at(0).toString(), id);
        QCOMPARE(finished.at(0).at(1).toString(), dir.path());
        QVERIFY(detachedBeforeSignal);
        QCOMPARE(failed.size(), 0);
        session.pollAlerts();
        QCOMPARE(finished.size(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(session.m_impl->session.get_torrents().empty(), 5000);
        QVERIFY(payloadFile.open(QIODevice::ReadOnly));
        QCOMPARE(payloadFile.readAll(), payload);
        QVERIFY(QFile::exists(torrentPath));
    }

    void stoppedSessionIgnoresPolling()
    {
        TorrentSession session;
        session.shutdown();
        QVERIFY(!session.isAvailable());
        session.pollAlerts();
        session.cancel(QStringLiteral("missing"), false);
        QVERIFY(!session.m_pollTimer->isActive());
        QVERIFY(!session.m_resumeTimer->isActive());
    }
};

int main(int argc, char** argv)
{
    QTemporaryDir profile;
    if (!profile.isValid())
        return 1;
    qputenv("APPDATA", profile.path().toUtf8());
    qputenv("LOCALAPPDATA", profile.path().toUtf8());
    qputenv("XDG_DATA_HOME", profile.path().toUtf8());
    QCoreApplication app(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("ArachnelTorrentTest"));
    QCoreApplication::setApplicationName(QStringLiteral("torrent-lifecycle"));
    TorrentSession::setTestResumeDirectory(profile);
    TorrentLifecycleTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_torrent_lifecycle.moc"
