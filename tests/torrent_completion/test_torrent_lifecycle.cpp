#include <QtTest>
#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>
#include <QTimer>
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

    void cancellingOneSharedHandleKeepsTheOther()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString sentinelPath = dir.filePath(QStringLiteral("user-data"));
        QFile sentinel(sentinelPath);
        QVERIFY(sentinel.open(QIODevice::WriteOnly));
        QCOMPARE(sentinel.write("keep"), qint64(4));
        sentinel.close();

        TorrentSession session;
        lt::settings_pack settings;
        settings.set_str(lt::settings_pack::listen_interfaces, "127.0.0.1:0");
        settings.set_bool(lt::settings_pack::enable_dht, false);
        settings.set_bool(lt::settings_pack::enable_lsd, false);
        settings.set_bool(lt::settings_pack::enable_upnp, false);
        settings.set_bool(lt::settings_pack::enable_natpmp, false);
        session.m_impl->session.apply_settings(settings);
        session.m_impl->session.pause();

        lt::error_code error;
        auto params = lt::parse_magnet_uri(
            "magnet:?xt=urn:btih:0123456789012345678901234567890123456789", error);
        QVERIFY(!error);
        params.save_path = dir.path().toStdString();
        params.flags |= lt::torrent_flags::paused;
        const auto handle = session.m_impl->session.add_torrent(params, error);
        QVERIFY(!error);
        QVERIFY(handle.is_valid());

        for (const QString& id : {QStringLiteral("first"), QStringLiteral("second")}) {
            session.m_impl->handles.insert(id, handle);
            session.m_impl->savePaths.insert(id, dir.path());
            session.m_impl->magnetUris.insert(id, QStringLiteral("synthetic"));
            session.m_impl->jobGenerations.insert(id, ++session.m_impl->nextJobGeneration);
            session.m_impl->metadataStallSinceMs.insert(id, 1);
            session.m_impl->lastPeerRefreshMs.insert(id, 1);
            session.m_impl->lastProgress.insert(id, TorrentSession::Impl::ProgressSnapshot{});
        }
        session.cancel(QStringLiteral("first"), true);
        QVERIFY(handle.is_valid());
        QVERIFY(session.m_impl->handles.contains(QStringLiteral("second")));
        QVERIFY(!session.m_impl->handles.contains(QStringLiteral("first")));
        QVERIFY(!session.m_impl->lastProgress.contains(QStringLiteral("first")));
        QVERIFY(!session.m_impl->lastPeerRefreshMs.contains(QStringLiteral("first")));
        QVERIFY(!session.m_impl->metadataStallSinceMs.contains(QStringLiteral("first")));
        QVERIFY(QFile::exists(sentinelPath));
        session.cancel(QStringLiteral("second"), false);
        QVERIFY(QFile::exists(sentinelPath));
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
    TorrentLifecycleTest test;
    return QTest::qExec(&test, argc, argv);
}

#include "test_torrent_lifecycle.moc"
