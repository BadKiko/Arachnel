#include "shell_discovery_state.h"
#include "shell_game_match.h"
#include <QtTest>

using namespace arachnel::core;
using Action = ShellDiscoveryState::Action;
using Phase = ShellDiscoveryState::Phase;

class ShellGameTest : public QObject {
    Q_OBJECT
private slots:
    void delayedGameAndExit();
    void stopWhileWaiting();
    void noGameAndRetry();
    void errorsAndStaleEvents();
    void candidateIdentity();
    void dismissAndRetry();
    void lostIdentityAndNoPid();
    void coldStart_data();
    void coldStart();
    void shellExitFinalProbe();
    void boundedExtensionAndRetry();
    void stopDuringExtension();
};

void ShellGameTest::delayedGameAndExit()
{
    ShellDiscoveryState state;
    const auto token = state.begin(0);
    QCOMPARE(state.tick(token, 0), Action::Probe);
    QCOMPARE(state.result(token, 0, false), Action::None);
    QCOMPARE(state.tick(token, 1800), Action::Probe);
    QCOMPARE(state.result(token, 9616, false), Action::Adopt);
    QCOMPARE(state.phase(), Phase::Tracked);
    QCOMPARE(state.exited(token, 8332), Action::None);
    QCOMPARE(state.exited(token, 9616), Action::Exited);
    QCOMPARE(state.phase(), Phase::Exited);
}

void ShellGameTest::stopWhileWaiting()
{
    ShellDiscoveryState state;
    const auto token = state.begin(10);
    QCOMPARE(state.requestStop(11), Action::Probe);
    QCOMPARE(state.result(token, 0, false), Action::None);
    QCOMPARE(state.phase(), Phase::Searching);
    QCOMPARE(state.result(token, 9628, false), Action::Terminate);
    QCOMPARE(state.phase(), Phase::Tracked);
    QCOMPARE(state.requestStop(20), Action::Terminate);
    QCOMPARE(state.exited(token, 9628), Action::Exited);
}

void ShellGameTest::noGameAndRetry()
{
    ShellDiscoveryState state;
    const auto token = state.begin(0);
    QCOMPARE(state.tick(token, ShellDiscoveryState::WindowMs - 1), Action::Probe);
    QCOMPARE(state.tick(token, ShellDiscoveryState::WindowMs), Action::Probe);
    QCOMPARE(state.afterNoMatch(token, ShellDiscoveryState::WindowMs, false, true), Action::Untracked);
    QCOMPARE(state.phase(), Phase::Untracked);
    QVERIFY(state.canRetry(true));
    QVERIFY(!state.canRetry(false));
    QCOMPARE(state.tick(token, 9000), Action::None);
    QCOMPARE(state.requestStop(10000), Action::Probe);
    const auto retry = state.generation();
    QVERIFY(retry != token);
    QCOMPARE(state.result(token, 7, false), Action::None);
    QCOMPARE(state.result(retry, 8, false), Action::Terminate);
    QCOMPARE(state.exited(retry, 8), Action::Exited);
}

void ShellGameTest::errorsAndStaleEvents()
{
    ShellDiscoveryState state;
    const auto old = state.begin(0);
    QCOMPARE(state.result(old, -1, true), Action::Untracked);
    QCOMPARE(state.phase(), Phase::Untracked);
    const auto current = state.begin(200);
    QCOMPARE(state.result(old, 99, false), Action::None);
    QCOMPARE(state.exited(old, 99), Action::None);
    QCOMPARE(state.result(current, 22, false), Action::Adopt);
    QCOMPARE(state.exited(old, 22), Action::None);
    QCOMPARE(state.exited(current, 22), Action::Exited);
}

void ShellGameTest::candidateIdentity()
{
    ShellGameMatch match(8332, 100, QStringLiteral("C:/games/opensurge.exe"));
    QCOMPARE(match.uniqueChild({{44, 99, 50, QStringLiteral("C:/games/opensurge.exe")},
                                {45, 8332, 101, QStringLiteral("C:/other/opensurge.exe")}}), 0);
    QCOMPARE(match.uniqueChild({{9616, 8332, 102, QStringLiteral("c:\\games\\opensurge.exe")}}), 9616);
    QCOMPARE(match.uniqueChild({{1, 8332, 101, QStringLiteral("C:/games/opensurge.exe")},
                                {2, 8332, 102, QStringLiteral("C:/games/opensurge.exe")}}), -1);
    ShellGameMatch reversed(8332, 100, QStringLiteral("C:\\games\\opensurge.exe"));
    QCOMPARE(reversed.uniqueChild({{9616, 8332, 102, QStringLiteral("c:/games/opensurge.exe")}}), 9616);
    QCOMPARE(reversed.uniqueChild({{9616, 8332, 102, QStringLiteral("c:/games/extra/opensurge.exe")}}), 0);
    QCOMPARE(reversed.uniqueChild({{9616, 8333, 102, QStringLiteral("c:/games/opensurge.exe")}}), 0);
    QCOMPARE(reversed.uniqueChild({{9616, 8332, 99, QStringLiteral("c:/games/opensurge.exe")}}), 0);
    QCOMPARE(reversed.uniqueChild({{1, 8332, 101, QStringLiteral("C:/games/opensurge.exe")},
                                   {2, 8332, 102, QStringLiteral("c:\\games\\opensurge.exe")}}), -1);
    QCOMPARE(ShellGameMatch(0, 0, QStringLiteral("C:/games/opensurge.exe"))
                 .uniqueChild({{1, 0, 101, QStringLiteral("C:/games/opensurge.exe")}}), 0);
}

void ShellGameTest::dismissAndRetry()
{
    ShellDiscoveryState state;
    const auto first = state.begin(0);
    QCOMPARE(state.requestStop(1), Action::Probe);
    QCOMPARE(state.tick(first, ShellDiscoveryState::WindowMs), Action::Probe);
    QCOMPARE(state.afterNoMatch(first, ShellDiscoveryState::WindowMs, false, true), Action::Untracked);
    QCOMPARE(state.phase(), Phase::Untracked); // Cancel leaves the session untouched.
    QCOMPARE(state.retry(6000), Action::Probe);
    const auto retry = state.generation();
    QVERIFY(!state.dismiss(first));
    QCOMPARE(state.result(retry, 123, false), Action::Adopt);
    QVERIFY(!state.dismiss(retry));
    QCOMPARE(state.phase(), Phase::Tracked);
    QCOMPARE(state.exited(retry, 123), Action::Exited);
    const auto next = state.begin(7000);
    QVERIFY(!state.dismiss(first));
    QCOMPARE(state.tick(next, 12000), Action::Probe);
    QCOMPARE(state.afterNoMatch(next, 12000, false, true), Action::Untracked);
    QVERIFY(!state.dismiss(first));
    QCOMPARE(state.phase(), Phase::Untracked);
    QVERIFY(state.dismiss(next));
    QCOMPARE(state.phase(), Phase::Idle);
    QVERIFY(!state.dismiss(next));
    const auto newest = state.begin(13000);
    QCOMPARE(state.result(newest, 456, false), Action::Adopt);
    QVERIFY(!state.dismiss(next));
    QCOMPARE(state.phase(), Phase::Tracked);
}

void ShellGameTest::lostIdentityAndNoPid()
{
    ShellDiscoveryState state;
    const auto first = state.begin(0);
    QCOMPARE(state.result(first, 77, false), Action::Adopt);
    QCOMPARE(state.lost(first, 78), Action::None);
    QCOMPARE(state.lost(first, 77), Action::Untracked);
    QCOMPARE(state.phase(), Phase::Untracked);
    QCOMPARE(state.pid(), 0);
    QVERIFY(state.identityLost());
    QVERIFY(!state.canRetry(true));
    QVERIFY(!state.canRetry(false));
    QCOMPARE(state.retry(1), Action::None);
    QCOMPARE(state.requestStop(1), Action::None);
    QVERIFY(!state.dismiss(first));
    const auto lost = state.generation();
    QCOMPARE(state.exited(first, 77), Action::None);
    QVERIFY(state.dismiss(lost));
    const auto next = state.begin(10);
    QCOMPARE(state.noIdentity(first), Action::None);
    QCOMPARE(state.noIdentity(next), Action::Untracked);
    QVERIFY(!state.canRetry(false));
    QVERIFY(!state.dismiss(lost));
    QVERIFY(state.dismiss(next));
    const auto newest = state.begin(20);
    QCOMPARE(state.result(newest, 88, false), Action::Adopt);
    QCOMPARE(state.lost(first, 77), Action::None);
    QCOMPARE(state.phase(), Phase::Tracked);
}

void ShellGameTest::coldStart_data()
{
    QTest::addColumn<qint64>("appearedAt");
    QTest::newRow("bitrot-5850") << qint64(5850);
    QTest::newRow("cartographer-6010") << qint64(6010);
}

void ShellGameTest::coldStart()
{
    QFETCH(qint64, appearedAt);
    ShellDiscoveryState state;
    const auto token = state.begin(0);
    QCOMPARE(state.tick(token, 5000), Action::Probe);
    QCOMPARE(state.result(token, 0, false), Action::None);
    QCOMPARE(state.afterNoMatch(token, 5000, true, true), Action::None);
    QCOMPARE(state.tick(token, appearedAt), Action::Probe);
    QCOMPARE(state.result(token, 123, false), Action::Adopt);
    QCOMPARE(state.phase(), Phase::Tracked);
    QCOMPARE(state.exited(token, 123), Action::Exited);
}

void ShellGameTest::shellExitFinalProbe()
{
    ShellDiscoveryState state;
    const auto token = state.begin(0);
    QCOMPARE(state.tick(token, 5000), Action::Probe);
    QCOMPARE(state.afterNoMatch(token, 5000, true, true), Action::None);
    // The shell was observed exited before this final identity probe.
    QCOMPARE(state.tick(token, 6000), Action::Probe);
    QCOMPARE(state.result(token, 456, false), Action::Adopt);
    QCOMPARE(state.exited(token, 456), Action::Exited);

    const auto missing = state.begin(7000);
    QCOMPARE(state.tick(missing, 12000), Action::Probe);
    QCOMPARE(state.afterNoMatch(missing, 12000, false, true), Action::Untracked);
    QCOMPARE(state.phase(), Phase::Untracked);
}

void ShellGameTest::boundedExtensionAndRetry()
{
    ShellDiscoveryState state;
    const auto first = state.begin(100);
    QCOMPARE(state.tick(first, 5100), Action::Probe);
    QCOMPARE(state.afterNoMatch(first, 5100, true, true), Action::None);
    QCOMPARE(state.tick(first, 15099), Action::Probe);
    QCOMPARE(state.afterNoMatch(first, 15099, true, true), Action::None);
    QCOMPARE(state.tick(first, 15100), Action::Probe);
    QCOMPARE(state.afterNoMatch(first, 15100, true, true), Action::Untracked);
    QCOMPARE(state.retry(16000), Action::Probe);
    const auto retry = state.generation();
    QCOMPARE(state.afterNoMatch(first, 16001, true, true), Action::None);
    QCOMPARE(state.tick(retry, 21000), Action::Probe);
    // Explicit retries retain the original five-second window.
    QCOMPARE(state.afterNoMatch(retry, 21000, true, true), Action::Untracked);
    QVERIFY(!state.dismiss(first));
    QVERIFY(state.dismiss(retry));

    // At the limit the final probe can still identify an existing child.
    const auto finalProbe = state.begin(0);
    QCOMPARE(state.tick(finalProbe, 15000), Action::Probe);
    QCOMPARE(state.result(finalProbe, 444, false), Action::Adopt);
    QCOMPARE(state.exited(finalProbe, 444), Action::Exited);

    const auto nonMatchError = state.begin(22000);
    QCOMPARE(state.tick(nonMatchError, 27000), Action::Probe);
    QCOMPARE(state.afterNoMatch(nonMatchError, 27000, true, false), Action::Untracked);
    const auto noIdentity = state.begin(28000);
    QCOMPARE(state.result(noIdentity, -1, true), Action::Untracked);
}

void ShellGameTest::stopDuringExtension()
{
    ShellDiscoveryState state;
    const auto token = state.begin(0);
    QCOMPARE(state.tick(token, 5000), Action::Probe);
    QCOMPARE(state.afterNoMatch(token, 5000, true, true), Action::None);
    QCOMPARE(state.requestStop(5500), Action::Probe);
    QCOMPARE(state.tick(token, 6010), Action::Probe);
    QCOMPARE(state.result(token, 999, false), Action::Terminate);
    QCOMPARE(state.exited(token, 999), Action::Exited);
    const auto next = state.begin(7000);
    QCOMPARE(state.afterNoMatch(token, 9000, true, true), Action::None);
    QCOMPARE(state.result(token, 998, false), Action::None);
    QCOMPARE(state.phase(), Phase::Searching);
    QCOMPARE(state.result(next, 997, false), Action::Adopt);
    QCOMPARE(state.lost(next, 997), Action::Untracked);
    QVERIFY(!state.canRetry(true));
    QCOMPARE(state.requestStop(8000), Action::None);
}

QTEST_GUILESS_MAIN(ShellGameTest)
#include "test_shell_game_match.moc"
