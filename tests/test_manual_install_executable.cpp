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

QTEST_GUILESS_MAIN(ManualInstallTest)
#include "test_manual_install_executable.moc"
