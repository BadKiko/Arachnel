#include "proton_requirement.h"
#include <QtTest>

using namespace arachnel::core;

class ProtonRequirementTest : public QObject
{
    Q_OBJECT
private slots:
    void archiveAndInstaller();
    void nativeAndWindowsLaunch();
};

void ProtonRequirementTest::archiveAndInstaller()
{
    QVERIFY(!installRequiresProton(false, false, InstallKind::PortableArchive));
    QVERIFY(!installRequiresProton(false, false, InstallKind::Installer));
    QVERIFY(!installRequiresProton(false, true, InstallKind::PortableArchive));
    QVERIFY(installRequiresProton(false, true, InstallKind::Installer));
    QVERIFY(installRequiresProton(true, false, InstallKind::PortableArchive));
}

void ProtonRequirementTest::nativeAndWindowsLaunch()
{
    QVERIFY(!executableRequiresProton(true, QStringLiteral("/game/native")));
    QVERIFY(!executableRequiresProton(true, QStringLiteral("/game/native.x86_64")));
    QVERIFY(!executableRequiresProton(true, QStringLiteral("/game/native.AppImage")));
    QVERIFY(executableRequiresProton(true, QStringLiteral("/game/game.exe")));
    QVERIFY(executableRequiresProton(true, QStringLiteral("/game/SETUP.EXE")));
    QVERIFY(!executableRequiresProton(false, QStringLiteral("C:/game/game.exe")));
    QVERIFY(!executableRequiresProton(true, QString()));
}

QTEST_GUILESS_MAIN(ProtonRequirementTest)
#include "test_proton_requirement.moc"
