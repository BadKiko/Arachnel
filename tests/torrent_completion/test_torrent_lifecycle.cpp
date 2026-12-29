#include <QtTest>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QTemporaryDir>
#include <QTimer>
#include <libtorrent/torrent_info.hpp>
#include <limits>
#include <memory>
#include <vector>

#include "torrent_resume_io.h"
#include "torrent_probe_timing.h"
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
    void probeWaitUsesBoundedSlices()
    {
        qint64 now = 0;
        int calls = 0;
        bool cancelled = false;
        bool slicesValid = true;
        const bool ready = waitForProbe(250, [&] { return now; }, [&] { return cancelled; },
            [&](int slice) {
                ++calls;
                slicesValid &= slice > 0 && slice <= 100;
                now += slice;
                return false;
            });
        QVERIFY(!ready);
        QVERIFY(slicesValid);
        QCOMPARE(now, qint64(250));
        QCOMPARE(calls, 3);

        now = 0;
        calls = 0;
        const bool cancelledResult = waitForProbe(1000, [&] { return now; },
            [&] { return cancelled; }, [&](int slice) {
                ++calls;
                now += slice;
                cancelled = true;
                return true;
            });
        QVERIFY(!cancelledResult);
        QCOMPARE(calls, 1);
        calls = 0;
        QVERIFY(!waitForProbe(1000, [&] { return now; }, [] { return true; },
                              [&](int) { ++calls; return true; }));
        QCOMPARE(calls, 0);
        QVERIFY(!waitForProbe(0, [&] { return now; }, [] { return false; },
                              [](int) { return true; }));
        QVERIFY(!waitForProbe(-1, [&] { return now; }, [] { return false; },
                              [](int) { return true; }));
        now = 0;
        QVERIFY(!waitForProbe(1000, [&] { return now; }, [] { return false; },
                              [&](int) { now = -1; return false; }));
    }

    void probeMetricBoundsAndUnavailableStats()
    {
        const std::vector<qint64> counters{12, 34};
        const std::vector<qint64> empty;
        QCOMPARE(checkedProbeMetric(counters, -1), qint64(-1));
        QCOMPARE(checkedProbeMetric(empty, 0), qint64(-1));
        QCOMPARE(checkedProbeMetric(counters, 0), qint64(12));
        QCOMPARE(checkedProbeMetric(counters, 1), qint64(34));
        QCOMPARE(checkedProbeMetric(counters, 2), qint64(-1));
        QCOMPARE(checkedProbeMetric(counters, std::numeric_limits<int>::max()), qint64(-1));
        QVERIFY(!probeMissConclusive(-1, -1, false, false, false));
        QVERIFY(!probeMissConclusive(10, -1, false, false, false));
        QVERIFY(!probeMissConclusive(10, 9, false, false, false));
        QVERIFY(probeMissConclusive(-1, -1, true, false, false));
        QVERIFY(probeMissConclusive(-1, -1, false, true, false));
        QVERIFY(probeMissConclusive(10, -1, true, false, false));
        QVERIFY(probeMissConclusive(10, 9, false, true, false));
        QVERIFY(!probeMissConclusive(10, 10, false, false, false));
        QVERIFY(probeMissConclusive(10, 11, false, false, false));
        QVERIFY(probeMissConclusive(10, 10, true, false, false));
        QVERIFY(!probeMissConclusive(10, 11, true, true, true));
        QVERIFY(!probeMissConclusive(-1, -1, true, true, true));
    }

    void resumeAtomicWritePreservesOldData()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("old.resume"));
        QFile old(path);
        QVERIFY(old.open(QIODevice::WriteOnly));
        QCOMPARE(old.write("old"), qint64(3));
        old.close();

        const QByteArray replacement("replacement");
        QVERIFY(!writeResumeAtomically(path, replacement,
            [](QIODevice& file, const QByteArray& bytes) { return file.write(bytes.constData(), 2); }));
        QVERIFY(old.open(QIODevice::ReadOnly));
        QCOMPARE(old.readAll(), QByteArray("old"));
        old.close();

        const QString occupied = dir.filePath(QStringLiteral("occupied"));
        QVERIFY(QDir().mkpath(occupied));
        QFile marker(QDir(occupied).filePath(QStringLiteral("marker")));
        QVERIFY(marker.open(QIODevice::WriteOnly));
        QCOMPARE(marker.write("keep"), qint64(4));
        marker.close();
        QVERIFY(!writeResumeAtomically(occupied, replacement));
        QVERIFY(marker.open(QIODevice::ReadOnly));
        QCOMPARE(marker.readAll(), QByteArray("keep"));
        marker.close();

        QVERIFY(writeResumeAtomically(path, replacement));
        QVERIFY(old.open(QIODevice::ReadOnly));
        QCOMPARE(old.readAll(), replacement);
    }

    void pendingResumeTracksAttemptAndCancellation()
    {
        TorrentSession session;
        const QString id = QStringLiteral("resume-attempt-test");
        const lt::torrent_handle handle;
        session.m_impl->handles.insert(id, handle);
        session.m_impl->jobGenerations.insert(id, 1);
        session.m_impl->pendingResume.insert(id, {handle, 1});
        QCOMPARE(session.m_impl->takeResumeJobs(handle), QStringList({id}));
        QVERIFY(session.m_impl->pendingResume.isEmpty());

        // The failure-alert path must consume a request exactly once.
        session.m_impl->pendingResume.insert(id, {handle, 1});
        QCOMPARE(session.m_impl->takeFailedResumeJobs(handle), QStringList({id}));
        QVERIFY(session.m_impl->takeFailedResumeJobs(handle).isEmpty());
        QVERIFY(session.m_impl->pendingResume.isEmpty());

        session.m_impl->pendingResume.insert(id, {handle, 1});
        session.m_impl->jobGenerations.insert(id, 2);
        QVERIFY(session.m_impl->takeResumeJobs(handle).isEmpty());
        QVERIFY(session.m_impl->pendingResume.isEmpty());

        const QString resumePath = session.resumeFilePath(id);
        QFile resume(resumePath);
        QVERIFY(resume.open(QIODevice::WriteOnly));
        QCOMPARE(resume.write("old"), qint64(3));
        resume.close();
        session.m_impl->pendingResume.insert(id, {handle, 2});
        session.cancel(id, false);
        QVERIFY(session.m_impl->pendingResume.isEmpty());
        QVERIFY(session.m_impl->takeResumeJobs(handle).isEmpty());
        QVERIFY(!QFile::exists(resumePath));
    }

    void shutdownTimesOutOnlyOutstandingRequest()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        TorrentSession session;
        const QString id = QStringLiteral("resume-timeout-test");
        const QString magnet = QStringLiteral(
            "magnet:?xt=urn:btih:1123456789012345678901234567890123456789");
        QVERIFY(session.addJob(id, magnet, dir.path()));
        const lt::torrent_handle handle = session.m_impl->handles.value(id);
        QVERIFY(handle.is_valid());
        const quint64 generation = session.m_impl->jobGenerations.value(id);
        QFile old(session.resumeFilePath(id));
        QVERIFY(old.open(QIODevice::WriteOnly));
        QCOMPARE(old.write("old"), qint64(3));
        old.close();
        // Simulate an outstanding libtorrent request that never produces an alert.
        session.m_impl->pendingResume.insert(id, {handle, generation});
        session.m_impl->testResumeWaitMs = 30;
        bool guiEventProcessed = false;
        QTimer::singleShot(0, &session, [&] { guiEventProcessed = true; });
        QElapsedTimer elapsed;
        elapsed.start();
        session.shutdown();
        QVERIFY(elapsed.elapsed() < 5000);
        QVERIFY(!guiEventProcessed);
        QVERIFY(old.open(QIODevice::ReadOnly));
        QCOMPARE(old.readAll(), QByteArray("old"));
    }

    void resumeAlertForAnotherHandleDoesNotConsumeRequest()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        TorrentSession session;
        const QString first = QStringLiteral("resume-handle-first");
        const QString second = QStringLiteral("resume-handle-second");
        QVERIFY(session.addJob(first, QStringLiteral(
            "magnet:?xt=urn:btih:2123456789012345678901234567890123456789"), dir.path()));
        QVERIFY(session.addJob(second, QStringLiteral(
            "magnet:?xt=urn:btih:3123456789012345678901234567890123456789"), dir.path()));
        const auto firstHandle = session.m_impl->handles.value(first);
        const auto secondHandle = session.m_impl->handles.value(second);
        QVERIFY(firstHandle.is_valid());
        QVERIFY(secondHandle.is_valid());
        session.m_impl->pendingResume.insert(
            first, {firstHandle, session.m_impl->jobGenerations.value(first)});
        QVERIFY(session.m_impl->takeResumeJobs(secondHandle).isEmpty());
        QVERIFY(session.m_impl->pendingResume.contains(first));
        session.cancel(first, false);
        QVERIFY(session.m_impl->takeResumeJobs(firstHandle).isEmpty());
        session.cancel(second, false);
    }

    void shutdownWaitsForResumeAlert()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QByteArray payload("resume fixture");
        QByteArray metainfo("d4:infod6:lengthi");
        metainfo += QByteArray::number(payload.size());
        metainfo += "e4:name11:payload.bin12:piece lengthi16384e6:pieces20:";
        metainfo += QCryptographicHash::hash(payload, QCryptographicHash::Sha1);
        metainfo += "ee";
        const QString torrentPath = dir.filePath(QStringLiteral("resume.torrent"));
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
        params.flags |= lt::torrent_flags::paused;
        params.flags &= ~lt::torrent_flags::auto_managed;
        const auto handle = session.m_impl->session.add_torrent(params, error);
        QVERIFY(!error);
        QVERIFY(handle.is_valid());
        const QString id = QStringLiteral("resume-success-test");
        session.m_impl->handles.insert(id, handle);
        session.m_impl->jobGenerations.insert(id, ++session.m_impl->nextJobGeneration);
        session.m_impl->pausedJobs.insert(id);
        const QString resumePath = session.resumeFilePath(id);
        QFile old(resumePath);
        QVERIFY(old.open(QIODevice::WriteOnly));
        QCOMPARE(old.write("old"), qint64(3));
        old.close();
        session.requestResumeSave(id);
        QCOMPARE(session.m_testResumeRequests, 1);
        session.shutdown();
        // The outstanding periodic request is followed by a fresh shutdown request.
        QCOMPARE(session.m_testResumeRequests, 2);

        QVERIFY(old.open(QIODevice::ReadOnly));
        const QByteArray data = old.readAll();
        old.close();
        QVERIFY(data != QByteArray("old"));
        auto saved = lt::read_resume_data(lt::span<char const>(data.constData(), data.size()), error);
        QVERIFY(!error);
        QVERIFY(saved.info_hashes.has_v1());
    }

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

    void completedTorrentIsReleasedOnce_data()
    {
        QTest::addColumn<bool>("shutdownDuringCallback");
        QTest::newRow("reentrant-poll") << false;
        QTest::newRow("reentrant-shutdown") << true;
    }

    void completedTorrentIsReleasedOnce()
    {
        QFETCH(bool, shutdownDuringCallback);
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
                    if (shutdownDuringCallback)
                        session.shutdown();
                });
        session.pollAlerts();
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished.at(0).at(0).toString(), id);
        QCOMPARE(finished.at(0).at(1).toString(), dir.path());
        QVERIFY(detachedBeforeSignal);
        QCOMPARE(failed.size(), 0);
        session.pollAlerts();
        QCOMPARE(finished.size(), 1);
        if (shutdownDuringCallback) {
            QVERIFY(!session.isAvailable());
        } else {
            QTRY_VERIFY_WITH_TIMEOUT(session.m_impl->session.get_torrents().empty(), 5000);
        }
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
