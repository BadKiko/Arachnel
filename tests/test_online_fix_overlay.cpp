#include "online_fix_overlay.h"

#include <QDir>
#include <QFile>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QtTest>

namespace arachnel::core {
QString findSteamInstallPath() { return {}; }
} // namespace arachnel::core

using namespace arachnel::core;

namespace {

bool writeEmptyFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    file.write("test");
    return true;
}

} // namespace

class TestOnlineFixOverlay : public QObject
{
    Q_OBJECT

private slots:
    void detectsOnlineFix32Dll()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(writeEmptyFile(dir.filePath(QStringLiteral("OnlineFix32.dll"))));

        const OnlineFixOverlayState state = detectOnlineFixOverlay(dir.path());
        QVERIFY(state.present);
        QVERIFY(state.enabled);
    }

#if defined(Q_OS_LINUX)
    void onlineFix32SuppressesSteamOverlayPreload()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(writeEmptyFile(dir.filePath(QStringLiteral("OnlineFix32.dll"))));

        LaunchInfo info;
        info.executable = dir.filePath(QStringLiteral("game.exe"));
        info.workingDirectory = dir.path();
        info.environmentExtras.insert(QStringLiteral("LD_PRELOAD"),
                                      QStringLiteral("/fake/gameoverlayrenderer.so"));
        applyOnlineFixLaunchInfo(dir.path(), &info);

        QVERIFY(info.environmentExtras.contains(QStringLiteral("LD_PRELOAD")));
        QVERIFY(info.environmentExtras.value(QStringLiteral("LD_PRELOAD")).isEmpty());
        QCOMPARE(info.environmentExtras.value(QStringLiteral("ENABLE_VK_LAYER_VALVE_steam_overlay_1")),
                 QStringLiteral("0"));
    }

    void missingGameOverlayRendererDoesNotSetPreload()
    {
        QTemporaryDir emptyHome;
        QTemporaryDir gameDir;
        QVERIFY(emptyHome.isValid());
        QVERIFY(gameDir.isValid());
        QVERIFY(writeEmptyFile(gameDir.filePath(QStringLiteral("SteamFix64.dll"))));

        const QByteArray oldHome = qgetenv("HOME");
        const auto restoreHome = qScopeGuard([oldHome]() { qputenv("HOME", oldHome); });
        qputenv("HOME", emptyHome.path().toUtf8());

        LaunchInfo info;
        info.executable = gameDir.filePath(QStringLiteral("game.exe"));
        info.workingDirectory = gameDir.path();
        applyOnlineFixLaunchInfo(gameDir.path(), &info);

        QVERIFY(!info.environmentExtras.contains(QStringLiteral("LD_PRELOAD")));
        QVERIFY(!info.environmentExtras.contains(
            QStringLiteral("ENABLE_VK_LAYER_VALVE_steam_overlay_1")));
    }
#endif
};

QTEST_GUILESS_MAIN(TestOnlineFixOverlay)
#include "test_online_fix_overlay.moc"
