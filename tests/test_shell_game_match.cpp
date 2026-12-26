#include "shell_game_match.h"

#include <QtTest>

using namespace arachnel::core;

class FakeLifecycle {
public:
    quint64 start(qint64 parent, quint64 created, const QString& path)
    {
        ++generation;
        match.reset(new ShellGameMatch(parent, created, path));
        pid = 0;
        ambiguous = false;
        running = true;
        return generation;
    }
    void snapshot(quint64 token, const QVector<ShellGameCandidate>& processes)
    {
        if (token != generation || !running || pid || ambiguous)
            return;
        const qint64 candidate = match->uniqueChild(processes);
        if (candidate < 0)
            ambiguous = true;
        else
            pid = candidate;
    }
    void exited(quint64 token, qint64 ended)
    {
        if (token == generation && pid && pid == ended)
            running = false;
    }
    void cancel() { ++generation; running = false; }
    quint64 generation = 0;
    qint64 pid = 0;
    bool running = false;
    bool ambiguous = false;
    std::unique_ptr<ShellGameMatch> match;
};

class ShellGameTest : public QObject {
    Q_OBJECT
private slots:
    void delayedGameAndExit();
    void absentOrAmbiguous();
    void restartAndStaleEvents();
};

void ShellGameTest::delayedGameAndExit()
{
    FakeLifecycle session;
    const auto token = session.start(8332, 100, QStringLiteral("C:/games/opensurge.exe"));
    session.snapshot(token, {{44, 99, 50, QStringLiteral("C:/games/opensurge.exe")},
                             {45, 8332, 101, QStringLiteral("C:/other/opensurge.exe")}});
    QVERIFY(session.running);
    QCOMPARE(session.pid, 0);
    session.exited(token, 8332);
    QVERIFY(session.running);
    session.snapshot(token, {{9616, 8332, 102, QStringLiteral("c:\\games\\opensurge.exe")}});
    QCOMPARE(session.pid, 9616);
    session.exited(token, 8332);
    QVERIFY(session.running);
    session.exited(token, 9616);
    QVERIFY(!session.running);
}

void ShellGameTest::absentOrAmbiguous()
{
    FakeLifecycle session;
    auto token = session.start(1512, 200, QStringLiteral("C:/games/game.exe"));
    session.snapshot(token, {});
    session.exited(token, 1512);
    QVERIFY(session.running);
    session.snapshot(token, {{7, 1512, 199, QStringLiteral("C:/games/game.exe")}});
    QCOMPARE(session.pid, 0);
    session.snapshot(token, {{7, 1512, 201, QStringLiteral("C:/games/game.exe")},
                             {8, 1512, 202, QStringLiteral("C:/games/game.exe")}});
    QVERIFY(session.ambiguous);
    session.snapshot(token, {{7, 1512, 201, QStringLiteral("C:/games/game.exe")}});
    QCOMPARE(session.pid, 0);
    session.cancel();
    QVERIFY(!session.running);
    token = session.start(0, 0, QStringLiteral("C:/games/game.exe"));
    session.snapshot(token, {{7, 0, 201, QStringLiteral("C:/games/game.exe")}});
    QCOMPARE(session.pid, 0);
}

void ShellGameTest::restartAndStaleEvents()
{
    FakeLifecycle session;
    const auto old = session.start(10, 100, QStringLiteral("C:/games/game.exe"));
    session.snapshot(old, {{11, 10, 101, QStringLiteral("C:/games/game.exe")}});
    session.exited(old, 11);
    QVERIFY(!session.running);
    const auto current = session.start(20, 200, QStringLiteral("C:/games/game.exe"));
    session.snapshot(old, {{11, 10, 101, QStringLiteral("C:/games/game.exe")}});
    session.exited(old, 11);
    QVERIFY(session.running);
    QCOMPARE(session.pid, 0);
    session.snapshot(current, {{21, 20, 201, QStringLiteral("C:/games/game.exe")}});
    QCOMPARE(session.pid, 21);
    session.exited(current, 21);
    QVERIFY(!session.running);
}

QTEST_GUILESS_MAIN(ShellGameTest)
#include "test_shell_game_match.moc"
