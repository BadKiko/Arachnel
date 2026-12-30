#include "plugin_host.h"
#include "plugin_value_detach.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

// The host logs through this; the real one writes into the user's data folder.
namespace arachnel {
void logDiagnostic(const QString&) {}
} // namespace arachnel

using namespace arachnel::core;

class TestPluginHost : public QObject
{
    Q_OBJECT

public:
    QString package;
    QString realAppData;
    QString sandbox;

private slots:
    void initTestCase()
    {
        // Nothing may touch the file system before this check passes.
        const QString appDir = QCoreApplication::applicationDirPath();
        const QStringList roots = PluginHost::pluginSearchRoots();
        for (const QString& root : roots) {
            const QString path = QDir::fromNativeSeparators(root);
            QVERIFY2(path.startsWith(sandbox) || path.startsWith(appDir)
                         || path.contains(QStringLiteral("qttest")),
                     qPrintable(path));
            QVERIFY2(realAppData.isEmpty()
                         || !path.startsWith(realAppData + QStringLiteral("/Arachnel"),
                                             Qt::CaseInsensitive),
                     qPrintable(path));
        }
        QVERIFY(PluginHost::writablePluginsDir().contains(QStringLiteral("qttest")));
        QDir(PluginHost::writablePluginsDir()).removeRecursively();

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

    void cleanupTestCase()
    {
        const QString dir = PluginHost::writablePluginsDir();
        if (dir.contains(QStringLiteral("qttest")))
            QDir(dir).removeRecursively();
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
        QVERIFY(root.contains(QStringLiteral("qttest")));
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
};

int main(int argc, char** argv)
{
    QStandardPaths::setTestModeEnabled(true);
    const QString realAppData = QDir::fromNativeSeparators(qEnvironmentVariable("APPDATA"));
    QTemporaryDir sandbox;
    if (!sandbox.isValid())
        return 1;
    qputenv("APPDATA", QDir::toNativeSeparators(sandbox.path()).toLocal8Bit());

    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("arachnel_plugin_tests"));
    TestPluginHost test;
    test.realAppData = realAppData;
    test.sandbox = sandbox.path();
    return QTest::qExec(&test, argc, argv);
}

#include "test_plugin_host.moc"
