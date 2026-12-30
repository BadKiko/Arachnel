#include "plugin_host.h"
#include "plugin_value_detach.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFuture>
#include <QProcess>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QtConcurrent>

// The host logs through this; the real one writes into the user's data folder.
namespace arachnel {
void logDiagnostic(const QString&) {}
} // namespace arachnel

namespace arachnel::core {
static QString testRoot;
QString pluginHostTestRoot() { return testRoot; }
} // namespace arachnel::core

using namespace arachnel::core;

class TestPluginHost : public QObject
{
    Q_OBJECT

public:
    QString package;
    QString sandbox;

private slots:
    void initTestCase()
    {
        QCOMPARE(PluginHost::writablePluginsDir(), sandbox + QStringLiteral("/plugins"));
        QCOMPARE(PluginHost::pluginSearchRoots(),
                 (QStringList{sandbox + QStringLiteral("/plugins"),
                              sandbox + QStringLiteral("/legacy/plugins"),
                              sandbox + QStringLiteral("/sidecar/plugins")}));

        const QString bundle = sandbox + QStringLiteral("/bundle/fake");
        QVERIFY(QDir().mkpath(bundle));
        const QString library = QStringLiteral(FAKE_PLUGIN_FILE);
        QVERIFY(QFile::copy(library, bundle + QLatin1Char('/') + QFileInfo(library).fileName()));
        QVERIFY(QFile::copy(QStringLiteral(FAKE_PLUGIN_MANIFEST),
                            bundle + QStringLiteral("/plugin.json")));
        package = sandbox + QStringLiteral("/fake.arach");
        QProcess zip;
        zip.setWorkingDirectory(sandbox + QStringLiteral("/bundle"));
        zip.start(QStringLiteral(CMAKE_PROGRAM),
                  {QStringLiteral("-E"), QStringLiteral("tar"), QStringLiteral("cf"), package,
                   QStringLiteral("--format=zip"), QStringLiteral("fake")});
        QVERIFY(zip.waitForFinished());
        QCOMPARE(zip.exitCode(), 0);
    }

    void infoStringsOutliveTheLibrary()
    {
        PluginHost host;
        QVERIFY2(host.installFromArach(package), qPrintable(host.lastError()));
        const QVector<SourcePluginInfo> infos = host.pluginInfos();
        QCOMPARE(infos.size(), 1);

        QVERIFY2(host.installFromArach(package), qPrintable(host.lastError()));
        QVERIFY2(host.uninstallPlugin(QStringLiteral("fake")), qPrintable(host.lastError()));

        const SourcePluginInfo& info = infos.constFirst();
        QCOMPARE(info.id, QStringLiteral("fake"));
        QCOMPARE(info.name, QStringLiteral("Fake source"));
        QCOMPARE(info.description, QStringLiteral("Fake description"));
        QCOMPARE(info.pluginVersion, QStringLiteral("9.9.9"));
        QCOMPARE(info.capabilities, QStringList{QStringLiteral("owns_download")});
    }

    void workerResultsOutliveTheLibrary()
    {
        PluginHost host;
        QVERIFY2(host.installFromArach(package), qPrintable(host.lastError()));
        ISourcePlugin* plugin = host.plugin(QStringLiteral("fake"));
        QVERIFY(plugin);

        InstallResult installed;
        InstallResult owned;
        OwnedDownloadProgress progress;
        int finished = 0;
        host.runInstallAsync(plugin, {}, [&](const InstallResult& result) {
            installed = result;
            ++finished;
        });
        host.runOwnedDownloadAsync(
            plugin, {}, [&](const OwnedDownloadProgress& value) { progress = value; },
            [&](const InstallResult& result) {
                owned = result;
                ++finished;
            });
        QTRY_COMPARE(finished, 2);
        QVERIFY2(host.uninstallPlugin(QStringLiteral("fake")), qPrintable(host.lastError()));

        QCOMPARE(installed.installPath, QStringLiteral("C:/fake/game"));
        QCOMPARE(installed.error, QStringLiteral("Fake install error"));
        QCOMPARE(owned.installPath, QStringLiteral("C:/fake/owned"));
        QCOMPARE(progress.detail, QStringLiteral("Fake progress detail"));
        QCOMPARE(progress.status, QStringLiteral("downloading"));
    }

    void finalDrainCanDetachBeforeHostDestruction()
    {
        int barriers = 0;
        {
            PluginHost host;
            host.setBeforeUnloadHook([&](bool uninstallWithPostCheck) {
                QVERIFY(!uninstallWithPostCheck);
                ++barriers;
            });
            host.shutdownPlugins();
            host.shutdownPlugins(); // Repeat shutdown still drains before detaching.
            host.setBeforeUnloadHook({});
        }
        QCOMPARE(barriers, 2); // The child destructor cannot call back into its owner.
    }

    void removalGuardChecksBeforeAndAfterUnloadHook()
    {
        const QString root = QDir::cleanPath(PluginHost::writablePluginsDir());
        QCOMPARE(root, QDir::cleanPath(sandbox + QStringLiteral("/plugins")));
        const QString target = QDir(root).filePath(QStringLiteral("fake"));
        // uninstallPlugin searches every plugin root, not just the writable one.
        for (const QString& candidate : PluginHost::pluginSearchRoots()) {
            if (QDir::cleanPath(candidate).compare(root, Qt::CaseInsensitive) != 0)
                QVERIFY2(!QFileInfo::exists(QDir(candidate).filePath(QStringLiteral("fake"))),
                         "A fake plugin outside the isolated writable directory would be removed");
        }

        // The callbacks must outlive host even if QVERIFY returns early.
        bool busy = true;
        bool becomeBusy = false;
        int uninstallHooks = 0;
        PluginHost host;
        QVERIFY2(host.installFromArach(package), qPrintable(host.lastError()));
        host.scan();
        ISourcePlugin* const original = host.plugin(QStringLiteral("fake"));
        QVERIFY(original);
        const QString manifestPath = QDir(target).filePath(QStringLiteral("plugin.json"));
        const QString libraryPath = QDir(target).filePath(QFileInfo(QStringLiteral(FAKE_PLUGIN_FILE)).fileName());
        QFile manifest(manifestPath);
        QFile library(libraryPath);
        QVERIFY(manifest.open(QIODevice::ReadOnly));
        const QByteArray manifestBytes = manifest.readAll();
        manifest.close();
        QVERIFY(library.open(QIODevice::ReadOnly));
        const QByteArray libraryBytes = library.readAll();
        library.close();
        QSignalSpy changed(&host, &PluginHost::pluginsChanged);
        host.setRemovalBlockedCheck([&busy]() { return busy; });
        host.setBeforeUnloadHook([&](bool uninstallWithPostCheck) {
            if (uninstallWithPostCheck) {
                ++uninstallHooks;
                if (becomeBusy)
                    busy = true;
            }
        });

        QVERIFY(!host.uninstallPlugin(QStringLiteral("fake")));
        QCOMPARE(uninstallHooks, 0);
        QCOMPARE(host.plugin(QStringLiteral("fake")), original);
        QCOMPARE(changed.count(), 0);
        QVERIFY(manifest.open(QIODevice::ReadOnly));
        QCOMPARE(manifest.readAll(), manifestBytes);
        manifest.close();
        QVERIFY(library.open(QIODevice::ReadOnly));
        QCOMPARE(library.readAll(), libraryBytes);
        library.close();

        busy = false;
        becomeBusy = true;
        QVERIFY(!host.uninstallPlugin(QStringLiteral("fake")));
        QCOMPARE(uninstallHooks, 1);
        QCOMPARE(host.plugin(QStringLiteral("fake")), original);
        QCOMPARE(changed.count(), 0);
        QVERIFY(manifest.open(QIODevice::ReadOnly));
        QCOMPARE(manifest.readAll(), manifestBytes);
        manifest.close();
        QVERIFY(library.open(QIODevice::ReadOnly));
        QCOMPARE(library.readAll(), libraryBytes);
        library.close();

        busy = false;
        becomeBusy = false;
        QVERIFY2(host.uninstallPlugin(QStringLiteral("fake")), qPrintable(host.lastError()));
        QCOMPARE(uninstallHooks, 2);
        QVERIFY(!host.plugin(QStringLiteral("fake")));
        QCOMPARE(changed.count(), 1);
        QVERIFY(!QFileInfo::exists(target));
    }

    void busyHostPostponesInsteadOfUnloading()
    {
        PluginHost host;
        QVERIFY2(host.installFromArach(package), qPrintable(host.lastError()));
        ISourcePlugin* before = host.plugin(QStringLiteral("fake"));
        bool unloadHookRan = false;
        host.setBeforeUnloadHook([&](bool) { unloadHookRan = true; });
        host.setUnloadBlockedCheck([]() { return true; });

        QVERIFY(!host.installFromArach(package));
        QVERIFY(host.lastInstallPostponed());
        QVERIFY(!unloadHookRan);
        QCOMPARE(host.plugin(QStringLiteral("fake")), before);
        QVERIFY(!QDir(PluginHost::writablePluginsDir() + QStringLiteral("/fake.staging")).exists());

        host.setUnloadBlockedCheck([]() { return false; });
        QVERIFY2(host.installFromArach(package), qPrintable(host.lastError()));
        QVERIFY(!host.lastInstallPostponed());
        host.setBeforeUnloadHook({});
    }

    void launchInfoStringsAreDetached()
    {
        LaunchInfo localRaw;
        localRaw.executable = QStringLiteral("C:/local/game.exe");
        localRaw.workingDirectory = QStringLiteral("C:/local");
        localRaw.arguments = {QStringLiteral("--arg")};
        localRaw.argumentsPrefix = {QStringLiteral("--prefix")};
        localRaw.wineDllOverrides = QStringLiteral("winmm=n,b");
        const QString rawKey = QStringLiteral("KEY");
        const QString rawVal = QStringLiteral("VAL");
        localRaw.environmentExtras.insert(rawKey, rawVal);

        const LaunchInfo localCopy = detachedCopy(localRaw);
        QVERIFY(localCopy.executable.constData() != localRaw.executable.constData());
        QVERIFY(localCopy.workingDirectory.constData() != localRaw.workingDirectory.constData());
        QVERIFY(localCopy.arguments.constFirst().constData()
                != localRaw.arguments.constFirst().constData());
        QVERIFY(localCopy.argumentsPrefix.constFirst().constData()
                != localRaw.argumentsPrefix.constFirst().constData());
        QVERIFY(localCopy.wineDllOverrides.constData() != localRaw.wineDllOverrides.constData());
        const auto envIt = localCopy.environmentExtras.constFind(rawKey);
        QVERIFY(envIt != localCopy.environmentExtras.constEnd());
        QVERIFY(envIt.key().constData() != rawKey.constData());
        QVERIFY(envIt.value().constData() != rawVal.constData());

        PluginHost host;
        QVERIFY2(host.installFromArach(package), qPrintable(host.lastError()));
        ISourcePlugin* plugin = host.plugin(QStringLiteral("fake"));
        QVERIFY(plugin);

        const LaunchInfo info = detachedCopy(plugin->launchInfo({}));
        QVERIFY2(host.uninstallPlugin(QStringLiteral("fake")), qPrintable(host.lastError()));

        QCOMPARE(info.executable, QStringLiteral("C:/fake/game/bin/game.exe"));
        QCOMPARE(info.workingDirectory, QStringLiteral("C:/fake/game"));
        QCOMPARE(info.arguments,
                 (QStringList{QStringLiteral("--windowed"), QStringLiteral("--skip-intro")}));
        QCOMPARE(info.argumentsPrefix, (QStringList{QStringLiteral("env"), QStringLiteral("TEST=1")}));
        QCOMPARE(info.wineDllOverrides, QStringLiteral("winmm=n,b"));
        QCOMPARE(info.environmentExtras.size(), 1);
        QCOMPARE(info.environmentExtras.value(QStringLiteral("FAKE_KEY")),
                 QStringLiteral("FAKE_VAL"));
    }

    void concurrentPluginHostReads()
    {
        PluginHost host;
        QVERIFY2(host.installFromArach(package), qPrintable(host.lastError()));
        const QString id = QStringLiteral("fake");

        // Phase A: concurrent reads including catalog payload through ActivePluginCallGuard.
        QList<QFuture<bool>> readers;
        for (int t = 0; t < 4; ++t) {
            readers.append(QtConcurrent::run([&host, id]() {
                for (int i = 0; i < 100; ++i) {
                    if (!host.hasPlugin(id) || host.count() != 1)
                        return false;
                    if (host.pluginIds() != QStringList{id})
                        return false;
                    if (!host.pluginOwnsDownload(id) || host.pluginApiVersion(id) <= 0)
                        return false;
                    if (!host.pluginCatalogEntryLayoutTrusted(id) || host.pluginHasCatalogSource(id))
                        return false;
                    if (host.pluginInfos().size() != 1 || !host.plugin(id))
                        return false;
                    if (host.loadPluginCatalogPayload(id, nullptr, false).isEmpty())
                        return false;
                }
                return true;
            }));
        }
        for (QFuture<bool>& future : readers) {
            future.waitForFinished();
            QVERIFY(future.result());
        }
        QVERIFY(!host.hasInFlightPluginWorkers());

        // Phase B: metadata reads guarded by m_pluginsLock racing with host.scan().
        std::atomic<bool> stop{false};
        QList<QFuture<void>> metaReaders;
        for (int t = 0; t < 4; ++t) {
            metaReaders.append(QtConcurrent::run([&host, &stop, id]() {
                while (!stop.load(std::memory_order_acquire)) {
                    (void)host.pluginInfos();
                    (void)host.hasPlugin(id);
                    (void)host.pluginIds();
                    (void)host.count();
                    (void)host.pluginOwnsDownload(id);
                    (void)host.pluginApiVersion(id);
                    (void)host.pluginCatalogEntryLayoutTrusted(id);
                    (void)host.pluginHasCatalogSource(id);
                }
            }));
        }
        for (int i = 0; i < 5; ++i)
            host.scan();
        stop.store(true, std::memory_order_release);
        for (QFuture<void>& future : metaReaders)
            future.waitForFinished();

        QVERIFY(host.hasPlugin(id));
        QCOMPARE(host.count(), 1);
    }
};

int main(int argc, char** argv)
{
    QTemporaryDir sandbox;
    if (!sandbox.isValid())
        return 1;
    arachnel::core::testRoot = QDir::cleanPath(sandbox.path());

    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("arachnel_plugin_tests"));
    TestPluginHost test;
    test.sandbox = arachnel::core::testRoot;
    return QTest::qExec(&test, argc, argv);
}

#include "test_plugin_host.moc"
