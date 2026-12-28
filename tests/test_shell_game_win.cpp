#include "process_launcher.h"
#include "process_tracker.h"
#include <QFile>
#include <QDir>
#include <QTemporaryDir>
#include <QtTest>
namespace arachnel { void logDiagnostic(const QString&) {} }
using namespace arachnel::core;
class WindowsRealLaunch : public QObject {
    Q_OBJECT
private slots:
    void normalExitAndRepeat();
    void missingShellIdentity();
};
void WindowsRealLaunch::normalExitAndRepeat()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString helper = QCoreApplication::applicationDirPath() + QStringLiteral("/test_shell_game_fixture.exe");
    QVERIFY(QFileInfo::exists(helper));
    for (int attempt = 0; attempt < 2; ++attempt) {
        const QString marker = dir.filePath(QStringLiteral("pid%1.txt").arg(attempt));
        const QString releasePath = dir.filePath(QStringLiteral("release%1.txt").arg(attempt));
        ResolvedLaunch launch;
        launch.program = helper;
        launch.workingDirectory = dir.path();
        launch.arguments = {marker, releasePath};
        qint64 initial = -1;
        QString error;
        QSharedPointer<ShellGameLaunch> shell;
        QVERIFY2(ProcessLauncher::launch(launch, &error, &initial, {}, true, &shell), qPrintable(error));
        QVERIFY(shell);
        QVERIFY(shell->canProbeAgain());
        QCOMPARE(initial, 0);
        qint64 adopted = 0;
        QElapsedTimer clock; clock.start();
        while (adopted == 0 && clock.elapsed() < 5000) {
            adopted = shell->tryAdoptGame();
            if (!adopted) QTest::qWait(50);
        }
        QVERIFY2(adopted > 0, qPrintable(shell->diagnosticSummary()));
        const QString shellStatus = shell->shellStatusSummary();
        QVERIFY(!shellStatus.contains(helper, Qt::CaseInsensitive));
        QVERIFY(shellStatus.startsWith(QStringLiteral("shell_status=")));
        const QString diagnostics = shell->diagnosticSummary();
        qInfo().noquote() << "Tracking diagnostic:" << diagnostics;
        QVERIFY(diagnostics.contains(QStringLiteral("reason=adopted")));
        QVERIFY(!diagnostics.contains(helper, Qt::CaseInsensitive));
        QVERIFY(!diagnostics.contains(dir.path(), Qt::CaseInsensitive));
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(marker), 1500);
        QFile f(marker); QVERIFY(f.open(QIODevice::ReadOnly));
        const qint64 actual = f.readAll().trimmed().toLongLong();
        QCOMPARE(adopted, actual);
        int exitCode = -1;
        QVERIFY(ProcessTracker::isProcessRunning(adopted, &exitCode));
        QFile release(releasePath); QVERIFY(release.open(QIODevice::WriteOnly)); release.close();
        QElapsedTimer exitClock; exitClock.start();
        bool running = true;
        while (running && exitClock.elapsed() < 5000) {
            running = ProcessTracker::isProcessRunning(adopted, &exitCode);
            if (running) QTest::qWait(50);
        }
        QVERIFY(!running);
        QCOMPARE(exitCode, 23);
        QTRY_VERIFY_WITH_TIMEOUT(shell->shellStatusSummary().startsWith(QStringLiteral("shell_status=exited")), 2000);
        qInfo("Fixture identified and exited normally (iteration %d)", attempt + 1);
    }
}
void WindowsRealLaunch::missingShellIdentity()
{
    const QString privatePath = QStringLiteral("C:/private/fixture.exe");
    ShellGameLaunch launch(0, 0, 0, privatePath);
    QVERIFY(!launch.canProbeAgain());
    QCOMPARE(launch.tryAdoptGame(), qint64(-1));
    QCOMPARE(launch.shellStatusSummary(), QStringLiteral("shell_status=unavailable"));
    const QString diagnostics = launch.diagnosticSummary();
    QVERIFY(diagnostics.contains(QStringLiteral("shell_pid=0")));
    QVERIFY(diagnostics.contains(QStringLiteral("reason=shell_identity_missing")));
    QVERIFY(!diagnostics.contains(privatePath, Qt::CaseInsensitive));
}
QTEST_GUILESS_MAIN(WindowsRealLaunch)
#include "test_shell_game_win.moc"
