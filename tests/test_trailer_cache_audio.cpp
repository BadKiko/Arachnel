#include "trailer_cache.h"

#include <QDir>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QHostAddress>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

using namespace arachnel::core;

#ifdef ARACHNEL_CACHE_REMUX_TESTING
namespace arachnel::core {
unsigned trailerCacheRemuxCallsForTest();
void trailerCacheFailNextRemuxForTest();
void trailerCacheHoldResultForTest();
bool trailerCacheResultHeldForTest();
void trailerCacheReleaseResultForTest();
bool trailerCacheReservedForTest();
void trailerCacheSetBudgetForTest(qint64 bytes);
}
#endif

class FixtureServer : public QTcpServer
{
public:
    QHash<QByteArray, QByteArray> files;
    QList<QByteArray> requests;

    FixtureServer()
    {
        connect(this, &QTcpServer::newConnection, this, [this]() {
            while (auto* socket = nextPendingConnection()) {
                connect(socket, &QTcpSocket::readyRead, socket, [this, socket]() {
                    QByteArray request = socket->property("request").toByteArray() + socket->readAll();
                    if (!request.contains("\r\n\r\n")) {
                        socket->setProperty("request", request);
                        return;
                    }
                    const QByteArray target = request.split(' ').value(1);
                    const QByteArray path = QUrl::fromEncoded(target).path().toUtf8();
                    requests.append(path);
                    const bool found = files.contains(path);
                    const QByteArray body = files.value(path);
                    socket->write(found ? "HTTP/1.1 200 OK\r\n" : "HTTP/1.1 404 Not Found\r\n");
                    socket->write("Content-Length: " + QByteArray::number(body.size())
                                  + "\r\nConnection: close\r\n\r\n" + body);
                    socket->disconnectFromHost();
                });
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
            }
        });
    }
};

static QByteArray media(const QByteArray& group, const QByteArray& uri, bool isDefault)
{
    QByteArray result = "#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID=\"" + group + "\",NAME=\"Track\",DEFAULT=";
    result += isDefault ? "YES" : "NO";
    if (!uri.isNull())
        result += ",URI=\"" + uri + "\"";
    return result + '\n';
}

static QByteArray variant(const QByteArray& uri, const QByteArray& group, int height = 720, bool audioFirst = false)
{
    QByteArray line = "#EXT-X-STREAM-INF:";
    if (audioFirst && !group.isEmpty())
        line += "AUDIO=\"" + group + "\",";
    line += "BANDWIDTH=400000,RESOLUTION=1280x" + QByteArray::number(height);
    if (!audioFirst && !group.isEmpty())
        line += ",AUDIO=\"" + group + "\"";
    return line + '\n' + uri + '\n';
}

class TrailerCacheAudioTest : public QObject
{
    Q_OBJECT
private slots:
    void selection_data();
    void selection();
    void discardRetry();
    void sharedKey();
    void discardDuringProgress();
#ifdef ARACHNEL_CACHE_REMUX_TESTING
    void remuxFixtures_data();
    void remuxFixtures();
    void remuxFailureRetry();
    void remuxRejectOutOfOrder();
    void remuxRejectUnknownAudio();
    void remuxNestedPaths();
    void remuxOldCache();
    void remuxRequiredTags_data();
    void remuxRequiredTags();
    void remuxBudgetAndAliases();
    void remuxCancellation();
    void remuxDestruction();
#endif
};

void TrailerCacheAudioTest::selection_data()
{
    QTest::addColumn<QByteArray>("master");
    QTest::addColumn<QByteArray>("selectedAudio");
    QTest::addColumn<QByteArray>("selectedVideo");
    const auto wanted = media("wanted", "wanted.m3u8", true);
    const auto other = media("other", "other.m3u8", true);
    const auto chosen = variant("v720.m3u8", "wanted");
    QTest::newRow("other-after") << (wanted + other + chosen) << QByteArray("wanted.m3u8") << QByteArray("v720.m3u8");
    QTest::newRow("variant-first") << (chosen + other + wanted) << QByteArray("wanted.m3u8") << QByteArray("v720.m3u8");
    QTest::newRow("no-default") << (media("wanted", "first.m3u8", false) + other
                                      + media("wanted", "second.m3u8", false) + chosen)
                                 << QByteArray("first.m3u8") << QByteArray("v720.m3u8");
    QTest::newRow("default-in-group") << (media("wanted", "first.m3u8", false) + other + wanted + chosen)
                                       << QByteArray("wanted.m3u8") << QByteArray("v720.m3u8");
    QTest::newRow("embedded-default") << (media("wanted", "first.m3u8", false)
                                           + media("wanted", QByteArray(), true) + other + chosen)
                                       << QByteArray() << QByteArray("v720.m3u8");
    QTest::newRow("embedded-first-no-default") << (media("wanted", QByteArray(), false)
                                                    + media("wanted", "first.m3u8", false) + chosen)
                                                << QByteArray() << QByteArray("v720.m3u8");
    QTest::newRow("missing-group-first-attribute") << (other + variant("v720.m3u8", "missing", 720, true))
                                                    << QByteArray() << QByteArray("v720.m3u8");
    QTest::newRow("no-group") << (other + variant("v720.m3u8", {})) << QByteArray() << QByteArray("v720.m3u8");
    QTest::newRow("extension-is-not-audio")
        << (other + QByteArray("#EXT-X-STREAM-INF:BANDWIDTH=400000,RESOLUTION=1280x720,X-AUDIO=\"other\"\nv720.m3u8\n"))
        << QByteArray() << QByteArray("v720.m3u8");
    QTest::newRow("video-policy") << (variant("v1080.m3u8", "other", 1080) + other
                                       + variant("v480.m3u8", "other", 480) + wanted + chosen)
                                   << QByteArray("wanted.m3u8") << QByteArray("v720.m3u8");
    QTest::newRow("smallest-above-720") << (variant("v1080.m3u8", "other", 1080) + other + wanted
                                              + variant("v900.m3u8", "wanted", 900))
                                          << QByteArray("wanted.m3u8") << QByteArray("v900.m3u8");
}

void TrailerCacheAudioTest::selection()
{
    QFETCH(QByteArray, master);
    QFETCH(QByteArray, selectedAudio);
    QFETCH(QByteArray, selectedVideo);
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    FixtureServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.files.insert("/master.m3u8", "#EXTM3U\n" + master);
    const QByteArray playlist = "#EXTM3U\n#EXT-X-VERSION:7\n#EXT-X-MAP:URI=\"init.mp4\"\n"
                                "#EXTINF:2.0,\nsegment.m4s\n#EXT-X-ENDLIST\n";
    for (const auto& name : {"v480.m3u8", "v720.m3u8", "v900.m3u8", "v1080.m3u8",
                             "wanted.m3u8", "other.m3u8", "first.m3u8", "second.m3u8"})
        server.files.insert(QByteArray("/") + name, playlist);
    server.files.insert("/init.mp4", "synthetic-init");
    server.files.insert("/segment.m4s", "synthetic-segment");
    TrailerCache cache(nullptr, directory.path());
    QSignalSpy ready(&cache, &TrailerCache::ready);
    QSignalSpy failed(&cache, &TrailerCache::failed);
    const QString remote = QStringLiteral("http://127.0.0.1:%1/master.m3u8").arg(server.serverPort());
    cache.prefetch(remote);
    QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 10000);
    QCOMPARE(failed.size(), 0);
    QVERIFY(server.requests.contains('/' + selectedVideo));
    for (const auto& name : {"wanted.m3u8", "other.m3u8", "first.m3u8", "second.m3u8"})
        QCOMPARE(server.requests.contains(QByteArray("/") + name), !selectedAudio.isEmpty() && selectedAudio == name);
    const QFileInfo masterInfo(QUrl(cache.localUrlFor(remote)).toLocalFile());
    QVERIFY(masterInfo.exists());
    QFile local(masterInfo.absoluteFilePath());
    QVERIFY(local.open(QIODevice::ReadOnly));
    const QByteArray result = local.readAll();
    QVERIFY(result.contains("video.m3u8"));
    if (selectedAudio.isEmpty()) {
        QVERIFY(!QRegularExpression(QStringLiteral("(?<=[,:])AUDIO=")).match(QString::fromUtf8(result)).hasMatch());
        QVERIFY(!result.contains("TYPE=AUDIO"));
        QVERIFY(!QFileInfo::exists(masterInfo.dir().filePath("audio.m3u8")));
    } else {
        QVERIFY(result.contains("AUDIO=\"audio\""));
        QVERIFY(result.contains("URI=\"audio.m3u8\""));
        QVERIFY(QFileInfo::exists(masterInfo.dir().filePath("audio.m3u8")));
    }
}

void TrailerCacheAudioTest::discardRetry()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    FixtureServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    server.files.insert("/master.m3u8", "#EXTM3U\n" + media("wanted", "wanted.m3u8", true)
                                       + variant("v720.m3u8", "wanted"));
    const QByteArray playlist = "#EXTM3U\n#EXTINF:2.0,\nsegment.m4s\n#EXT-X-ENDLIST\n";
    server.files.insert("/v720.m3u8", playlist);
    server.files.insert("/wanted.m3u8", playlist);
    server.files.insert("/segment.m4s", "synthetic-segment");
    TrailerCache cache(nullptr, directory.path());
    QSignalSpy ready(&cache, &TrailerCache::ready);
    QSignalSpy failed(&cache, &TrailerCache::failed);
    const QString remote = QStringLiteral("http://127.0.0.1:%1/master.m3u8").arg(server.serverPort());
    cache.prefetch(remote);
    QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 10000);
    const QString path = QUrl(cache.localUrlFor(remote)).toLocalFile();
    QVERIFY(QFileInfo::exists(path));
    cache.discard(remote);
    QVERIFY(cache.localUrlFor(remote).isEmpty());
    QVERIFY(!QFileInfo::exists(path));
    cache.prefetch(remote);
    QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 2, 10000);
    QVERIFY(QFileInfo::exists(QUrl(cache.localUrlFor(remote)).toLocalFile()));
    QCOMPARE(failed.size(), 0);
    QCOMPARE(server.requests.count("/wanted.m3u8"), 2);
}

static void addSimpleFixture(FixtureServer& server)
{
    server.files.insert("/master.m3u8", "#EXTM3U\n" + variant("v720.m3u8", {}));
    server.files.insert("/v720.m3u8", "#EXTM3U\n#EXTINF:2.0,\nsegment.m4s\n"
                                         "#EXTINF:2.0,\nsegment2.m4s\n#EXT-X-ENDLIST\n");
    server.files.insert("/segment.m4s", "synthetic-segment");
    server.files.insert("/segment2.m4s", "synthetic-segment-2");
}

void TrailerCacheAudioTest::sharedKey()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    FixtureServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    addSimpleFixture(server);
    TrailerCache cache(nullptr, directory.path());
    QSignalSpy ready(&cache, &TrailerCache::ready);
    QSignalSpy failed(&cache, &TrailerCache::failed);
    const QString base = QStringLiteral("http://127.0.0.1:%1/master.m3u8").arg(server.serverPort());
    const QString first = base + QStringLiteral("?token=first");
    const QString second = base + QStringLiteral("?token=second");
    cache.prefetch(first);
    cache.prefetch(second);
    QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 2, 10000);
    QCOMPARE(failed.size(), 0);
    QCOMPARE(server.requests.count("/master.m3u8"), 1);
    QCOMPARE(cache.localUrlFor(first), cache.localUrlFor(second));
    QVERIFY(!cache.localUrlFor(first).isEmpty());
    QSet<QString> notified;
    for (const auto& args : ready) {
        notified.insert(args.at(0).toString());
        QCOMPARE(args.at(1).toString(), cache.localUrlFor(first));
    }
    QCOMPARE(notified, (QSet<QString>{first, second}));
    cache.discard(second);
    QVERIFY(cache.localUrlFor(first).isEmpty());
    QVERIFY(cache.localUrlFor(second).isEmpty());
}

void TrailerCacheAudioTest::discardDuringProgress()
{
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    FixtureServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    addSimpleFixture(server);
    TrailerCache cache(nullptr, directory.path());
    QSignalSpy ready(&cache, &TrailerCache::ready);
    QSignalSpy failed(&cache, &TrailerCache::failed);
    const QString base = QStringLiteral("http://127.0.0.1:%1/master.m3u8").arg(server.serverPort());
    const QString first = base + QStringLiteral("?token=first");
    const QString second = base + QStringLiteral("?token=second");
    bool restarted = false;
    connect(&cache, &TrailerCache::progress, &cache, [&](const QString&, double) {
        if (restarted)
            return;
        restarted = true;
        cache.discard(second);
        cache.prefetch(second);
    });
    cache.prefetch(first);
    cache.prefetch(second);
    QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 10000);
    QVERIFY(restarted);
    QCOMPARE(failed.size(), 0);
    QCOMPARE(ready.at(0).at(0).toString(), second);
    QCOMPARE(server.requests.count("/master.m3u8"), 2);
    const QFileInfo master(QUrl(cache.localUrlFor(second)).toLocalFile());
    QVERIFY(master.exists());
    QVERIFY(QFileInfo::exists(master.dir().filePath("segment.m4s")));
    QVERIFY(QFileInfo::exists(master.dir().filePath("segment2.m4s")));
    QTest::qWait(100);
    QCOMPARE(ready.size(), 1);
}

#ifdef ARACHNEL_CACHE_REMUX_TESTING
#include "trailer_cache_remux_cases.inc"
#endif

QTEST_GUILESS_MAIN(TrailerCacheAudioTest)
#include "test_trailer_cache_audio.moc"
