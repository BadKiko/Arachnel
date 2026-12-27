#include "catalog/trailer_cache_remux_input.h"

#include <QDir>
#include <QFile>
#include <QtTest>

using namespace arachnel::core;

class TrailerCacheRemuxInputTest : public QObject
{
    Q_OBJECT
private slots:
    void acceptsCompleteSnapshots();
    void rejectsUnsupportedSnapshots();
    void requiredTags_data();
    void requiredTags();
    void actualFixture();
};

static TrailerRemuxSnapshot sample();

static QByteArray playlist(const QByteArray& init, const QByteArray& first, const QByteArray& second)
{
    return "#EXTM3U\n#EXT-X-VERSION:7\n#EXT-X-TARGETDURATION:2\n"
           "#EXT-X-MEDIA-SEQUENCE:0\n#EXT-X-PLAYLIST-TYPE:VOD\n#EXT-X-MAP:URI=\""
        + init + "\"\n#EXTINF:2.000000,\n" + first + "\n#EXTINF:2.000000,\n" + second
        + "\n#EXT-X-ENDLIST\n";
}

void TrailerCacheRemuxInputTest::requiredTags_data()
{
    QTest::addColumn<QByteArray>("tag");
    QTest::addColumn<bool>("duplicate");
    QTest::addColumn<bool>("audio");
    for (bool audio : {false, true}) {
        for (const QByteArray& tag : {QByteArray("#EXT-X-VERSION:7\n"),
                                      QByteArray("#EXT-X-TARGETDURATION:2\n")}) {
            for (bool duplicate : {false, true}) {
                const QByteArray name = (audio ? "audio-" : "video-") + tag.trimmed()
                    + (duplicate ? "-duplicate" : "-missing");
                QTest::newRow(name.constData()) << tag << duplicate << audio;
            }
        }
    }
}

void TrailerCacheRemuxInputTest::requiredTags()
{
    QFETCH(QByteArray, tag);
    QFETCH(bool, duplicate);
    QFETCH(bool, audio);
    auto s = sample();
    QByteArray& playlist = audio ? s.audioPlaylist : s.videoPlaylist;
    playlist.replace(tag, duplicate ? tag + tag : QByteArray());
    TrailerRemuxInput result;
    QVERIFY(!assembleTrailerRemuxInput(s, result));
}

static TrailerRemuxSnapshot sample()
{
    TrailerRemuxSnapshot s;
    s.videoPlaylist = playlist("i.mp4", "v1.m4s", "v2.m4s");
    s.audioPlaylist = playlist("a.mp4", "a1.m4s", "a2.m4s");
    s.audioExpected = true;
    s.files = {{"i.mp4", "I"}, {"v1.m4s", "1"}, {"v2.m4s", "2"},
               {"a.mp4", "A"}, {"a1.m4s", "3"}, {"a2.m4s", "4"}};
    return s;
}

void TrailerCacheRemuxInputTest::acceptsCompleteSnapshots()
{
    auto s = sample();
    TrailerRemuxInput result;
    QVERIFY(assembleTrailerRemuxInput(s, result));
    QCOMPARE(result.video, QByteArray("I12"));
    QCOMPARE(result.audio, QByteArray("A34"));
    QCOMPARE(result.durationUs, 4000000);
    s.audioExpected = false;
    s.audioPlaylist.clear();
    QVERIFY(assembleTrailerRemuxInput(s, result));
    QVERIFY(result.audio.isEmpty());
}

void TrailerCacheRemuxInputTest::rejectsUnsupportedSnapshots()
{
    TrailerRemuxInput result;
    auto s = sample();
    s.files.remove("a2.m4s");
    QVERIFY(!assembleTrailerRemuxInput(s, result));
    s = sample();
    s.videoPlaylist.replace("v1.m4s", "../v1.m4s");
    QVERIFY(!assembleTrailerRemuxInput(s, result));
    s = sample();
    s.videoPlaylist.replace("#EXT-X-ENDLIST", "#EXT-X-DISCONTINUITY\n#EXT-X-ENDLIST");
    QVERIFY(!assembleTrailerRemuxInput(s, result));
    s = sample();
    s.videoPlaylist.replace("v2.m4s", "v1.m4s");
    QVERIFY(!assembleTrailerRemuxInput(s, result));
    s = sample();
    s.audioPlaylist.replace("2.000000", "2.100000");
    QVERIFY(!assembleTrailerRemuxInput(s, result));
    s = sample();
    s.audioExpected = false;
    QVERIFY(!assembleTrailerRemuxInput(s, result));
    s = sample();
    s.videoPlaylist.replace("#EXT-X-ENDLIST", "");
    QVERIFY(!assembleTrailerRemuxInput(s, result));
}

void TrailerCacheRemuxInputTest::actualFixture()
{
    const QString fixture = qEnvironmentVariable("ARACHNEL_CACHE_FIXTURE_DIR");
    if (fixture.isEmpty())
        QSKIP("Set ARACHNEL_CACHE_FIXTURE_DIR to the local synthetic fixture");
    const QDir directory(fixture);
    TrailerRemuxSnapshot s;
    for (const QString& name : directory.entryList(QDir::Files)) {
        QFile file(directory.filePath(name));
        QVERIFY(file.open(QIODevice::ReadOnly));
        s.files.insert(name, file.readAll());
    }
    s.videoPlaylist = s.files.value(QStringLiteral("stream_0.m3u8"));
    s.audioPlaylist = s.files.value(QStringLiteral("stream_1.m3u8"));
    s.audioExpected = true;
    TrailerRemuxInput input;
    QVERIFY(assembleTrailerRemuxInput(s, input));
    QVERIFY(!input.video.isEmpty());
    QVERIFY(!input.audio.isEmpty());
    QCOMPARE(input.durationUs, 14000000);
}

QTEST_GUILESS_MAIN(TrailerCacheRemuxInputTest)
#include "test_trailer_cache_remux_input.moc"
