#include "install_heuristics.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace arachnel::core;

class ManualInstallTest : public QObject {
    Q_OBJECT
private slots:
    void titleAndPlayerChoice();
    void nestedAndFallback();
    void staleAndOtherInstalls();
#ifdef Q_OS_LINUX
    void nativeSavedChoice();
    void nativeExplicitSelection();
#endif
};

static bool makeFile(const QString& path, qint64 size)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.resize(size);
}

void ManualInstallTest::titleAndPlayerChoice()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString target = dir.filePath(QStringLiteral("stargame.exe"));
    const QString neighbor = dir.filePath(QStringLiteral("starputt.exe"));
    QVERIFY(makeFile(target, 100000));
    QVERIFY(makeFile(neighbor, 110000));
    QCOMPARE(findGameExecutableInTree(dir.path()), neighbor);
    QCOMPARE(selectManualInstallExecutable(dir.path(), QStringLiteral("Star Game"), {}, {}), target);
    QCOMPARE(selectManualInstallExecutable(dir.path(), QStringLiteral("Star Game"), neighbor, dir.path()), neighbor);
}

void ManualInstallTest::nestedAndFallback()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString target = dir.filePath(QStringLiteral("bin/supertux2.exe"));
    QVERIFY(makeFile(target, 1024 * 1024));
    QVERIFY(makeFile(dir.filePath(QStringLiteral("setup.exe")), 100 * 1024 * 1024));
    QCOMPARE(selectManualInstallExecutable(dir.path(), QStringLiteral("SuperTux 2"), {}, {}), target);
    QCOMPARE(selectManualInstallExecutable(dir.path(), QStringLiteral("Unrelated"), {}, {}), target);
}

void ManualInstallTest::staleAndOtherInstalls()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString oldDir = dir.filePath(QStringLiteral("old"));
    const QString newDir = dir.filePath(QStringLiteral("new"));
    const QString oldExe = oldDir + QStringLiteral("/old.exe");
    const QString newExe = newDir + QStringLiteral("/new.exe");
    QVERIFY(makeFile(oldExe, 1000));
    QVERIFY(makeFile(newExe, 1000));
    QCOMPARE(selectManualInstallExecutable(newDir, QStringLiteral("New"), oldExe, oldDir), newExe);
    QVERIFY(QFile::remove(newExe));
    QVERIFY(selectManualInstallExecutable(newDir, QStringLiteral("New"), oldExe, oldDir).isEmpty());
    QVERIFY(QFile::remove(oldExe));
    QVERIFY(selectManualInstallExecutable(oldDir, QStringLiteral("Old"), oldExe, oldDir).isEmpty());
    const QString excluded = oldDir + QStringLiteral("/setup.exe");
    QVERIFY(makeFile(excluded, 1000));
    QVERIFY(selectManualInstallExecutable(oldDir, QStringLiteral("Old"), excluded, oldDir).isEmpty());
    QVERIFY(QDir().mkpath(oldDir + QStringLiteral("/folder.exe")));
    QVERIFY(selectManualInstallExecutable(oldDir, QStringLiteral("Old"), oldDir + QStringLiteral("/folder.exe"), oldDir).isEmpty());
}

#ifdef Q_OS_LINUX
void ManualInstallTest::nativeSavedChoice()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString native = dir.filePath(QStringLiteral("game"));
    QVERIFY(makeFile(native, 1000));
    QVERIFY(QFile::setPermissions(native, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                           | QFileDevice::ExeOwner));
    QCOMPARE(selectManualLinuxExecutable(dir.path(), QStringLiteral("Game"), native, dir.path()), native);
    const QString other = dir.filePath(QStringLiteral("other"));
    QVERIFY(QDir().mkpath(other));
    QVERIFY(selectManualLinuxExecutable(dir.path(), QStringLiteral("Game"), native, other).isEmpty());
}
void ManualInstallTest::nativeExplicitSelection()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString root = dir.filePath(QStringLiteral("install"));
    const QString native = root + QStringLiteral("/bin/game");
    const QString image = root + QStringLiteral("/Game.AppImage");
    const QString outside = dir.filePath(QStringLiteral("outside"));
    const QString noExec = root + QStringLiteral("/noexec");
    const QString excluded = root + QStringLiteral("/setup.exe");
    const QString oldExe = root + QStringLiteral("/game.exe");
    const QString helper = root + QStringLiteral("/ffmpeg");
    const QString sibling = root + QStringLiteral("-other/game");
    const auto execPermissions = QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner;
    const auto noExecPermissions = QFileDevice::ReadOwner | QFileDevice::WriteOwner;
    QVERIFY(makeFile(native, 1000));
    QVERIFY(makeFile(image, 1000));
    QVERIFY(makeFile(outside, 1000));
    QVERIFY(makeFile(noExec, 1000));
    QVERIFY(makeFile(excluded, 1000));
    QVERIFY(makeFile(helper, 1000));
    QVERIFY(makeFile(sibling, 1000));
    QVERIFY(QFile::setPermissions(helper, execPermissions));
    QVERIFY(QFile::setPermissions(sibling, execPermissions));
    QVERIFY(QFile::setPermissions(native, execPermissions));
    QVERIFY(QFile::setPermissions(image, execPermissions));
    QVERIFY(QFile::setPermissions(outside, execPermissions));
    QVERIFY(QFile::setPermissions(noExec, noExecPermissions));
    QVERIFY(QFile::setPermissions(excluded, execPermissions));
    QVERIFY(selectManualLinuxExecutable(root, QStringLiteral("Game"), {}, {}).isEmpty());
    QCOMPARE(selectManualLinuxExecutable(root, QStringLiteral("Game"), {}, {}, native), native);
    QCOMPARE(selectManualLinuxExecutable(root, QStringLiteral("Game"), {}, {}, image), image);
    QVERIFY(selectManualLinuxExecutable(root, QStringLiteral("Game"), {}, {}, noExec).isEmpty());
    QVERIFY(selectManualLinuxExecutable(root, QStringLiteral("Game"), {}, {}, outside).isEmpty());
    QVERIFY(selectManualLinuxExecutable(root, QStringLiteral("Game"), {}, {}, excluded).isEmpty());
    QVERIFY(selectManualLinuxExecutable(root, QStringLiteral("Game"), {}, {}, helper).isEmpty());
    QVERIFY(selectManualLinuxExecutable(root, QStringLiteral("Game"), {}, {}, sibling).isEmpty());
    QVERIFY(selectManualLinuxExecutable(root, QStringLiteral("Game"), {}, {}, root).isEmpty());
    const QString escape = root + QStringLiteral("/escape");
    QVERIFY(QFile::link(outside, escape));
    QVERIFY(selectManualLinuxExecutable(root, QStringLiteral("Game"), {}, {}, escape).isEmpty());
    const QString alias = root + QStringLiteral("/alias");
    QVERIFY(QFile::link(excluded, alias));
    QVERIFY(selectManualLinuxExecutable(root, QStringLiteral("Game"), {}, {}, alias).isEmpty());
    QVERIFY(makeFile(oldExe, 1000));
    QVERIFY(QFile::setPermissions(oldExe, noExecPermissions));
    QCOMPARE(selectManualLinuxExecutable(root, QStringLiteral("Game"), {}, {}), oldExe);
    QCOMPARE(selectManualLinuxExecutable(root, QStringLiteral("Game"), native, root), native);
    QCOMPARE(selectManualLinuxExecutable(root, QStringLiteral("Game"), {}, {}, image), image);
}

#endif

QTEST_GUILESS_MAIN(ManualInstallTest)
#include "test_manual_install_executable.moc"
