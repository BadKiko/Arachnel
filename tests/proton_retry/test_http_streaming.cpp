#include "http_download_session.h"
#include "http_stream_write.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

using namespace arachnel::core;

class StreamingServer : public QTcpServer
{
public:
    QPointer<QTcpSocket> held;
    QByteArray tail;

    StreamingServer()
    {
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (auto* socket = nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                    if (!socket->canReadLine() || socket->property("served").toBool())
                        return;
                    const QByteArray firstLine = socket->readLine();
                    socket->readAll();
                    socket->setProperty("served", true);
                    const QByteArray path = firstLine.split(' ').value(1);
                    if (path == "/redirect") {
                        socket->write("HTTP/1.1 302 Found\r\nLocation: /parts\r\n"
                                      "Content-Disposition: attachment; filename=wrong.bin\r\n"
                                      "Content-Length: 0\r\nConnection: close\r\n\r\n");
                        socket->disconnectFromHost();
                    } else if (path == "/parts" || path == "/hold") {
                        socket->write("HTTP/1.1 200 OK\r\n"
                                      "Content-Disposition: attachment; filename=result.bin\r\n"
                                      "Content-Length: 10\r\nConnection: close\r\n\r\nfirst-");
                        held = socket;
                        tail = "last";
                    } else if (path == "/truncated") {
                        socket->write("HTTP/1.1 200 OK\r\n"
                                      "Content-Disposition: attachment; filename=result.bin\r\n"
                                      "Content-Length: 100\r\nConnection: close\r\n\r\nshort");
                        socket->disconnectFromHost();
                    } else if (path == "/not-found") {
                        socket->write("HTTP/1.1 404 Not Found\r\nContent-Length: 9\r\n"
                                      "Connection: close\r\n\r\nNot Found");
                        socket->disconnectFromHost();
                    } else if (path == "/bad-target") {
                        socket->write("HTTP/1.1 200 OK\r\n"
                                      "Content-Disposition: attachment; filename=occupied\r\n"
                                      "Content-Length: 4\r\nConnection: close\r\n\r\ndata");
                        socket->disconnectFromHost();
                    } else if (path == "/empty.bin") {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 0\r\n"
                                      "Connection: close\r\n\r\n");
                        socket->disconnectFromHost();
                    } else if (path == "/large.bin") {
                        const QByteArray body(1024 * 1024 + 13, 'x');
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: "
                                      + QByteArray::number(body.size())
                                      + "\r\nConnection: close\r\n\r\n");
                        socket->write(body);
                        socket->disconnectFromHost();
                    } else {
                        socket->write("HTTP/1.1 200 OK\r\nContent-Length: 4\r\n"
                                      "Connection: close\r\n\r\ndata");
                        socket->disconnectFromHost();
                    }
                });
            }
        });
    }

    QString url(const QString& path) const
    {
        return QStringLiteral("http://127.0.0.1:%1%2").arg(serverPort()).arg(path);
    }

    void release()
    {
        if (held) {
            held->write(tail);
            held->disconnectFromHost();
            held.clear();
        }
    }
};

class ShortWriter : public QIODevice
{
public:
    QByteArray bytes;
    bool failAfterFirst = false;
    bool zeroAfterFirst = false;
    ShortWriter() { open(QIODevice::WriteOnly | QIODevice::Unbuffered); }

protected:
    qint64 readData(char*, qint64) override { return -1; }
    qint64 writeData(const char* data, qint64 size) override
    {
        if (failAfterFirst && !bytes.isEmpty())
            return -1;
        if (zeroAfterFirst && !bytes.isEmpty())
            return 0;
        const qint64 count = qMin(size, qint64(3));
        bytes.append(data, count);
        return count;
    }
};

static QByteArray readFile(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return file.readAll();
}

static bool writeFile(const QString& path, const QByteArray& data)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
}

class HttpStreamingTest : public QObject
{
    Q_OBJECT
private slots:
    void shortWrites()
    {
        ShortWriter writer;
        QVERIFY(writeHttpChunk(writer, QByteArray("abcdefgh")));
        QCOMPARE(writer.bytes, QByteArray("abcdefgh"));
        ShortWriter failing;
        failing.failAfterFirst = true;
        QVERIFY(!writeHttpChunk(failing, QByteArray("abcdefgh")));
        QCOMPARE(failing.bytes, QByteArray("abc"));
        ShortWriter stalled;
        stalled.zeroAfterFirst = true;
        QVERIFY(!writeHttpChunk(stalled, QByteArray("abcdefgh")));
        QCOMPARE(stalled.bytes, QByteArray("abc"));
    }

    void redirectAndAtomicPublication()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath("result.bin");
        QVERIFY(writeFile(path, "original"));
        StreamingServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        HttpDownloadSession session;
        QSignalSpy done(&session, &HttpDownloadSession::httpFinished);
        QSignalSpy failed(&session, &HttpDownloadSession::httpFailed);
        QVERIFY(session.addJob("job", server.url("/redirect"), {}, dir.path()));
        QTRY_VERIFY_WITH_TIMEOUT(server.held, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(session.testStagedBytes("job"), qint64(6), 5000);
        QCOMPARE(readFile(path), QByteArray("original"));
        QCOMPARE(done.size(), 0);
        server.release();
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 5000);
        QCOMPARE(failed.size(), 0);
        QCOMPARE(done.at(0).at(1).toString(), path);
        QCOMPARE(done.at(0).at(2).toByteArray(),
                 QCryptographicHash::hash(QByteArray("first-last"), QCryptographicHash::Sha256));
        QCOMPARE(done.at(0).at(3).toLongLong(), qint64(10));
        QCOMPARE(readFile(path), QByteArray("first-last"));
        QVERIFY(!QFile::exists(dir.filePath("wrong.bin")));
    }

    void emptyAndUrlName()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        StreamingServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        HttpDownloadSession session;
        QSignalSpy done(&session, &HttpDownloadSession::httpFinished);
        QVERIFY(session.addJob("empty", server.url("/empty.bin"), {}, dir.path()));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 5000);
        QCOMPARE(done.at(0).at(1).toString(), dir.filePath("empty.bin"));
        QCOMPARE(done.at(0).at(2).toByteArray(),
                 QCryptographicHash::hash(QByteArray(), QCryptographicHash::Sha256));
        QCOMPARE(done.at(0).at(3).toLongLong(), qint64(0));
        QVERIFY(QFile::exists(dir.filePath("empty.bin")));
        QVERIFY(session.addJob("url", server.url("/from-url.bin"), {}, dir.path()));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 2, 5000);
        QCOMPARE(done.at(1).at(1).toString(), dir.filePath("from-url.bin"));
        QCOMPARE(readFile(dir.filePath("from-url.bin")), QByteArray("data"));
    }

    void largePayload()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        StreamingServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        HttpDownloadSession session;
        QSignalSpy done(&session, &HttpDownloadSession::httpFinished);
        QSignalSpy failed(&session, &HttpDownloadSession::httpFailed);
        QVERIFY(session.addJob("large", server.url("/large.bin"), {}, dir.path()));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 10000);
        QCOMPARE(failed.size(), 0);
        const QByteArray expected(1024 * 1024 + 13, 'x');
        QCOMPARE(done.at(0).at(2).toByteArray(),
                 QCryptographicHash::hash(expected, QCryptographicHash::Sha256));
        QCOMPARE(done.at(0).at(3).toLongLong(), qint64(expected.size()));
        QCOMPARE(readFile(dir.filePath("large.bin")), expected);
    }

    void truncatedAndWriteFailure()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(writeFile(dir.filePath("result.bin"), "original"));
        QVERIFY(QDir().mkpath(dir.filePath("occupied")));
        QVERIFY(writeFile(dir.filePath("occupied/sentinel"), "keep"));
        StreamingServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        HttpDownloadSession session;
        QSignalSpy done(&session, &HttpDownloadSession::httpFinished);
        QSignalSpy failed(&session, &HttpDownloadSession::httpFailed);
        QVERIFY(session.addJob("truncated", server.url("/truncated"), {}, dir.path()));
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 5000);
        QCOMPARE(readFile(dir.filePath("result.bin")), QByteArray("original"));
        QVERIFY(session.addJob("write", server.url("/bad-target"), {}, dir.path()));
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 2, 5000);
        QCOMPARE(readFile(dir.filePath("occupied/sentinel")), QByteArray("keep"));
        QCOMPARE(done.size(), 0);
    }

    void cancelRetryAndShutdown()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath("result.bin");
        QVERIFY(writeFile(path, "original"));
        StreamingServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        HttpDownloadSession session;
        QSignalSpy done(&session, &HttpDownloadSession::httpFinished);
        QSignalSpy failed(&session, &HttpDownloadSession::httpFailed);
        QVERIFY(session.addJob("same", server.url("/hold"), {}, dir.path()));
        QTRY_VERIFY_WITH_TIMEOUT(server.held, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(session.testStagedBytes("same"), qint64(6), 5000);
        session.cancel("same");
        QCOMPARE(session.testStagedBytes("same"), qint64(-1));
        server.held.clear();
        QVERIFY(session.addJob("same", server.url("/empty.bin"), {}, dir.path()));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 5000);
        QCOMPARE(done.at(0).at(0).toString(), QStringLiteral("same"));
        QCOMPARE(readFile(path), QByteArray("original"));
        QCOMPARE(failed.size(), 0);
        QVERIFY(session.addJob("shutdown", server.url("/hold"), {}, dir.path()));
        QTRY_VERIFY_WITH_TIMEOUT(server.held, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(session.testStagedBytes("shutdown"), qint64(6), 5000);
        session.shutdown();
        QCOMPARE(session.testStagedBytes("shutdown"), qint64(-1));
        QCOMPARE(readFile(path), QByteArray("original"));
        QCOMPARE(done.size(), 1);
        QCOMPARE(failed.size(), 0);
    }

    void cancelCleansPartialAndEmptyDir()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString saveDir = dir.filePath("cancel-sub");
        StreamingServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        HttpDownloadSession session;
        QSignalSpy done(&session, &HttpDownloadSession::httpFinished);
        QSignalSpy failed(&session, &HttpDownloadSession::httpFailed);
        QVERIFY(session.addJob("cancel-sub", server.url("/hold"), {}, saveDir));
        QTRY_VERIFY_WITH_TIMEOUT(server.held, 5000);
        QTRY_COMPARE_WITH_TIMEOUT(session.testStagedBytes("cancel-sub"), qint64(6), 5000);
        session.cancel("cancel-sub");
        QCOMPARE(session.testStagedBytes("cancel-sub"), qint64(-1));
        QVERIFY(!QFile::exists(QDir(saveDir).filePath("result.bin")));
        QVERIFY(!QDir(saveDir).exists());
        QCOMPARE(done.size(), 0);
        QCOMPARE(failed.size(), 0);
    }

    void truncatedContentLengthNoPartialFile()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString saveDir = dir.filePath("trunc-sub");
        StreamingServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        HttpDownloadSession session;
        QSignalSpy done(&session, &HttpDownloadSession::httpFinished);
        QSignalSpy failed(&session, &HttpDownloadSession::httpFailed);
        QVERIFY(session.addJob("trunc-sub", server.url("/truncated"), {}, saveDir));
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 5000);
        QCOMPARE(done.size(), 0);
        QVERIFY(!QFile::exists(QDir(saveDir).filePath("result.bin")));
        QVERIFY(!QDir(saveDir).exists());
    }

    void http404DoesNotReportProgressOrLeaveDir()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString saveDir = dir.filePath("not-found-sub");
        StreamingServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        HttpDownloadSession session;
        QSignalSpy progress(&session, &HttpDownloadSession::httpProgress);
        QSignalSpy done(&session, &HttpDownloadSession::httpFinished);
        QSignalSpy failed(&session, &HttpDownloadSession::httpFailed);
        QVERIFY(session.addJob("not-found", server.url("/not-found"), {}, saveDir));
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 5000);
        QCOMPARE(progress.size(), 0);
        QCOMPARE(done.size(), 0);
        QVERIFY(!QDir(saveDir).exists());
    }
};

QTEST_GUILESS_MAIN(HttpStreamingTest)
#include "test_http_streaming.moc"
