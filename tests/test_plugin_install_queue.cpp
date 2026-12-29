#include "plugin_install_queue.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTest>

using namespace arachnel::core;

namespace {

struct Fake {
    bool busy = false;
    bool downloading = false;
    PluginInstallOutcome outcome = PluginInstallOutcome::Installed;
    QStringList installed; // file contents, in install order
    int postponed = 0;
    int drained = 0;
    std::function<void()> duringInstall;

    PluginInstallQueue::Hooks hooks()
    {
        return {[this]() { return busy; },
                [this]() { return downloading; },
                [this](const PluginInstallRequest& request) {
                    QFile file(request.path);
                    installed.append(file.open(QIODevice::ReadOnly)
                                         ? QString::fromUtf8(file.readAll())
                                         : QStringLiteral("<missing>"));
                    file.close();
                    if (duringInstall)
                        std::exchange(duringInstall, {})();
                    return std::exchange(outcome, PluginInstallOutcome::Installed);
                },
                [this]() { ++postponed; },
                [this]() { ++drained; }};
    }
};

} // namespace

class TestPluginInstallQueue : public QObject
{
    Q_OBJECT

    QTemporaryDir m_dir;

    QString write(const QString& name, const QByteArray& content)
    {
        QFile file(m_dir.filePath(name));
        if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
            file.write(content);
        return file.fileName();
    }

    static PluginInstallRequest store(const QString& path, bool autoUpdate = false)
    {
        return {path, QStringLiteral("steam"), true, autoUpdate, !autoUpdate};
    }

    int fileCount() const { return QDir(m_dir.path()).entryList(QDir::Files).size(); }

private slots:
    void init()
    {
        for (const QString& name : QDir(m_dir.path()).entryList(QDir::Files))
            QFile::remove(m_dir.filePath(name));
    }

    void removalWaitsForEverySource()
    {
        PluginRemovalActivity activity;
        QCOMPARE(pluginRemovalDecision(activity, 0), PluginRemovalDecision::Remove);
        bool PluginRemovalActivity::* sources[] = {
            &PluginRemovalActivity::installing, &PluginRemovalActivity::catalog,
            &PluginRemovalActivity::drainingCatalog, &PluginRemovalActivity::addons,
            &PluginRemovalActivity::workers
        };
        for (auto source : sources) {
            PluginRemovalActivity busy;
            busy.*source = true;
            QCOMPARE(pluginRemovalDecision(busy, 0), PluginRemovalDecision::Wait);
            QCOMPARE(pluginRemovalDecision(busy, 29999), PluginRemovalDecision::Wait);
            QCOMPARE(pluginRemovalDecision(busy, 30000), PluginRemovalDecision::TimedOut);
        }
        activity.shutdown = true;
        QCOMPARE(pluginRemovalDecision(activity, 0), PluginRemovalDecision::Cancel);
    }

    void shutdownWhileRemovalWaitsForWorkerRequiresFullBarrier()
    {
        PluginRemovalActivity activity;
        activity.workers = true;
        QCOMPARE(pluginRemovalDecision(activity, 0), PluginRemovalDecision::Wait);
        QVERIFY(pluginUnloadMayDefer(true, false, activity.workInFlight()));
        // A shutdown/unloadAll hook has no post-check, even while removal is pending.
        activity.shutdown = true;
        QCOMPARE(pluginRemovalDecision(activity, 0), PluginRemovalDecision::Cancel);
        QVERIFY(!pluginUnloadMayDefer(false, activity.shutdown, activity.workInFlight()));
        // Shutdown can also begin during the uninstall hook itself.
        QVERIFY(!pluginUnloadMayDefer(true, activity.shutdown, activity.workInFlight()));
        QVERIFY(!pluginUnloadMayDefer(false, false, activity.workInFlight()));
    }

    void removalRechecksAfterCallbackAndKeepsQueuedWork()
    {
        Fake fake;
        fake.busy = true;
        PluginInstallQueue queue(fake.hooks(), nullptr, 100000);
        queue.enqueue(store(write(QStringLiteral("pending.arach"), "pending"), true));
        PluginRemovalActivity activity;
        activity.catalog = true;
        QCOMPARE(pluginRemovalDecision(activity, 30000), PluginRemovalDecision::TimedOut);
        QVERIFY(queue.hasAutoUpdate());
        QCOMPARE(fileCount(), 1);
        activity.catalog = false;
        QCOMPARE(pluginRemovalDecision(activity, 30000), PluginRemovalDecision::Remove);
        // A callback between the initial check and unload can start detached work.
        activity.drainingCatalog = true;
        QCOMPARE(pluginRemovalDecision(activity, 0), PluginRemovalDecision::Wait);
        activity.shutdown = true;
        QCOMPARE(pluginRemovalDecision(activity, 0), PluginRemovalDecision::Cancel);
        QVERIFY(queue.hasAutoUpdate());
    }

    void idleInstallsAtOnceAndKeepsUserFile()
    {
        Fake fake;
        PluginInstallQueue queue(fake.hooks(), nullptr, 5);
        const QString path = write(QStringLiteral("mine.arach"), "mine");
        queue.enqueue({path, {}, false, false, true});
        QCOMPARE(fake.installed, QStringList{QStringLiteral("mine")});
        QVERIFY(QFile::exists(path));
        QCOMPARE(fake.postponed, 0);
    }

    void busyWaitsAndSurvivesRedownload()
    {
        Fake fake;
        fake.busy = fake.downloading = true;
        PluginInstallQueue queue(fake.hooks(), nullptr, 5);
        queue.enqueue(store(write(QStringLiteral("steam.arach"), "v1"), true));
        // The store deletes its temp path before downloading again.
        QFile::remove(m_dir.filePath(QStringLiteral("steam.arach")));
        QVERIFY(fake.installed.isEmpty());
        QVERIFY(queue.hasAutoUpdate());
        QCOMPARE(fileCount(), 1);

        fake.busy = false;
        QTRY_COMPARE(fake.drained, 1);
        QCOMPARE(fake.installed, QStringList{QStringLiteral("v1")});
        QVERIFY(!queue.hasAutoUpdate());
        QCOMPARE(fileCount(), 0);
    }

    void newestPackageWinsAndNoticeIsShownOnce()
    {
        Fake fake;
        fake.busy = fake.downloading = true;
        PluginInstallQueue queue(fake.hooks(), nullptr, 5);
        queue.enqueue(store(write(QStringLiteral("steam.arach"), "v1")));
        queue.enqueue(store(write(QStringLiteral("steam.arach"), "v2")));
        QCOMPARE(fileCount(), 1);
        QTest::qWait(30);
        QCOMPARE(fake.postponed, 1);
        fake.busy = false;
        QTRY_COMPARE(fake.drained, 1);
        QCOMPARE(fake.installed, QStringList{QStringLiteral("v2")});
    }

    void busyOutcomeRetries()
    {
        Fake fake;
        fake.outcome = PluginInstallOutcome::Busy;
        PluginInstallQueue queue(fake.hooks(), nullptr, 5);
        queue.enqueue(store(write(QStringLiteral("steam.arach"), "v1"), true));
        QCOMPARE(fake.drained, 0);
        QVERIFY(queue.hasAutoUpdate());
        QTRY_COMPARE(fake.drained, 1);
        QCOMPARE(fake.installed.size(), 2);
        QCOMPARE(fileCount(), 0);
    }

    void newerPackageDuringInstallReplacesPostponedOne()
    {
        Fake fake;
        fake.outcome = PluginInstallOutcome::Busy;
        PluginInstallQueue queue(fake.hooks(), nullptr, 5);
        fake.duringInstall = [&]() {
            queue.enqueue(store(write(QStringLiteral("steam.arach"), "v2")));
            QCOMPARE(fake.installed.size(), 1); // no nested install
        };
        queue.enqueue(store(write(QStringLiteral("steam.arach"), "v1")));
        QTRY_COMPARE(fake.drained, 1);
        QCOMPARE(fake.installed, (QStringList{QStringLiteral("v1"), QStringLiteral("v2")}));
        QCOMPARE(fileCount(), 0);
    }

    void discardAndStopDropPackages()
    {
        Fake fake;
        fake.busy = true;
        PluginInstallQueue queue(fake.hooks(), nullptr, 5);
        queue.enqueue(store(write(QStringLiteral("steam.arach"), "v1"), true));
        queue.discard(QStringLiteral("steam"));
        QCOMPARE(fake.drained, 1);
        QCOMPARE(fileCount(), 0);

        const QString mine = write(QStringLiteral("mine.arach"), "mine");
        queue.enqueue({mine, {}, false, false, true});
        queue.stop();
        fake.busy = false;
        queue.enqueue(store(write(QStringLiteral("steam.arach"), "v2")));
        QTest::qWait(30);
        QVERIFY(fake.installed.isEmpty());
        QVERIFY(QFile::exists(mine));
        QCOMPARE(fileCount(), 1);
    }
};

QTEST_GUILESS_MAIN(TestPluginInstallQueue)
#include "test_plugin_install_queue.moc"
