static bool loadFixture(FixtureServer& server, const QString& directory)
{
    const QDir dir(directory);
    if (!dir.exists())
        return false;
    for (const QString& name : dir.entryList(QDir::Files)) {
        QFile file(dir.filePath(name));
        if (!file.open(QIODevice::ReadOnly))
            return false;
        server.files.insert('/' + name.toUtf8(), file.readAll());
    }
    return server.files.contains("/master.m3u8");
}

void TrailerCacheAudioTest::remuxNestedPaths()
{
    const QString root = qEnvironmentVariable("ARACHNEL_CACHE_FIXTURES");
    if (root.isEmpty())
        QSKIP("Set ARACHNEL_CACHE_FIXTURES to the local synthetic fixture root");
    QTemporaryDir directory;
    FixtureServer server;
    QVERIFY(directory.isValid());
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QVERIFY(loadFixture(server, root + "/separate"));
    const auto files = server.files;
    for (auto it = files.cbegin(); it != files.cend(); ++it) {
        if (it.key() != "/master.m3u8")
            server.files.insert("/nested" + it.key(), it.value());
    }
    server.files["/master.m3u8"].replace("stream_0.m3u8", "nested/stream_0.m3u8");
    server.files["/master.m3u8"].replace("stream_1.m3u8", "nested/stream_1.m3u8");
    TrailerCache cache(nullptr, directory.path());
    QSignalSpy ready(&cache, &TrailerCache::ready);
    const unsigned before = trailerCacheRemuxCallsForTest();
    const QString url = QStringLiteral("http://127.0.0.1:%1/master.m3u8").arg(server.serverPort());
    cache.prefetch(url);
    QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 20000);
    QCOMPARE(trailerCacheRemuxCallsForTest(), before);
    const QString local = cache.localUrlFor(url);
    QVERIFY(local.endsWith(QStringLiteral("/master.m3u8")));
    QCOMPARE(ready.at(0).at(1).toString(), local);
    const QDir cached = QFileInfo(QUrl(local).toLocalFile()).dir();
    QVERIFY(QFileInfo::exists(cached.filePath("nested/init_0.mp4")));
    QVERIFY(QFileInfo::exists(cached.filePath("nested/seg_1_000.m4s")));
}

void TrailerCacheAudioTest::remuxOldCache()
{
    const QString root = qEnvironmentVariable("ARACHNEL_CACHE_FIXTURES");
    if (root.isEmpty())
        QSKIP("Set ARACHNEL_CACHE_FIXTURES to the local synthetic fixture root");
    QTemporaryDir directory;
    FixtureServer server;
    QVERIFY(directory.isValid());
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QVERIFY(loadFixture(server, root + "/separate"));
    const QString url = QStringLiteral("http://127.0.0.1:%1/master.m3u8").arg(server.serverPort());
    QString master;
    {
        TrailerCache cache(nullptr, directory.path());
        QSignalSpy ready(&cache, &TrailerCache::ready);
        cache.prefetch(url);
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 20000);
        const QString mp4 = QUrl(cache.localUrlFor(url)).toLocalFile();
        QVERIFY(mp4.endsWith(QStringLiteral("/remux.mp4")));
        master = QFileInfo(mp4).dir().filePath(QStringLiteral("master.m3u8"));
        QVERIFY(QFile::remove(mp4));
    }
    const unsigned before = trailerCacheRemuxCallsForTest();
    const qsizetype requests = server.requests.size();
    TrailerCache cache(nullptr, directory.path());
    QSignalSpy ready(&cache, &TrailerCache::ready);
    QCOMPARE(cache.localUrlFor(url), QUrl::fromLocalFile(master).toString());
    cache.prefetch(url);
    QTest::qWait(150);
    QCOMPARE(server.requests.size(), requests);
    QCOMPARE(trailerCacheRemuxCallsForTest(), before);
    QCOMPARE(ready.size(), 0);
    QVERIFY(!QFileInfo::exists(QFileInfo(master).dir().filePath(QStringLiteral("remux.mp4"))));
}

void TrailerCacheAudioTest::remuxRequiredTags_data()
{
    QTest::addColumn<QByteArray>("tag");
    QTest::addColumn<bool>("duplicate");
    for (const QByteArray& tag : {QByteArray("#EXT-X-VERSION:7\n"),
                                  QByteArray("#EXT-X-TARGETDURATION:2\n")}) {
        for (bool duplicate : {false, true}) {
            const QByteArray name = tag.trimmed() + (duplicate ? "-duplicate" : "-missing");
            QTest::newRow(name.constData()) << tag << duplicate;
        }
    }
}

void TrailerCacheAudioTest::remuxRequiredTags()
{
    QFETCH(QByteArray, tag);
    QFETCH(bool, duplicate);
    const QString root = qEnvironmentVariable("ARACHNEL_CACHE_FIXTURES");
    if (root.isEmpty())
        QSKIP("Set ARACHNEL_CACHE_FIXTURES to the local synthetic fixture root");
    QTemporaryDir directory;
    FixtureServer server;
    QVERIFY(directory.isValid());
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QVERIFY(loadFixture(server, root + "/separate"));
    server.files["/stream_0.m3u8"].replace(tag, duplicate ? tag + tag : QByteArray());
    TrailerCache cache(nullptr, directory.path());
    QSignalSpy ready(&cache, &TrailerCache::ready);
    QSignalSpy failed(&cache, &TrailerCache::failed);
    const unsigned before = trailerCacheRemuxCallsForTest();
    const QString url = QStringLiteral("http://127.0.0.1:%1/master.m3u8").arg(server.serverPort());
    cache.prefetch(url);
    QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 20000);
    QCOMPARE(failed.size(), 0);
    QCOMPARE(trailerCacheRemuxCallsForTest(), before);
    const QString local = cache.localUrlFor(url);
    QVERIFY(local.endsWith(QStringLiteral("/master.m3u8")));
    QCOMPARE(ready.at(0).at(1).toString(), local);
    QTest::qWait(100);
    QCOMPARE(ready.size(), 1);
}

void TrailerCacheAudioTest::remuxFixtures_data()
{
    QTest::addColumn<QString>("fixture");
    const QString root = qEnvironmentVariable("ARACHNEL_CACHE_FIXTURES");
    QTest::newRow("separate-aac") << (root.isEmpty() ? QString() : root + "/separate");
    QTest::newRow("video-only") << (root.isEmpty() ? QString() : root + "/fixture");
}

void TrailerCacheAudioTest::remuxFixtures()
{
    QFETCH(QString, fixture);
    if (fixture.isEmpty())
        QSKIP("Set ARACHNEL_CACHE_FIXTURES to the local synthetic fixture root");
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    FixtureServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QVERIFY(loadFixture(server, fixture));
    TrailerCache cache(nullptr, directory.path());
    QSignalSpy ready(&cache, &TrailerCache::ready);
    QSignalSpy failed(&cache, &TrailerCache::failed);
    const QString url = QStringLiteral("http://127.0.0.1:%1/master.m3u8").arg(server.serverPort());
    const unsigned before = trailerCacheRemuxCallsForTest();
    cache.prefetch(url);
    QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 20000);
    QCOMPARE(failed.size(), 0);
    QCOMPARE(trailerCacheRemuxCallsForTest(), before + 1);
    const QString local = ready.at(0).at(1).toString();
    QVERIFY(local.endsWith(QStringLiteral("/remux.mp4")));
    QCOMPARE(cache.localUrlFor(url), local);
    QVERIFY(QFileInfo::exists(QFileInfo(QUrl(local).toLocalFile()).dir().filePath("master.m3u8")));
    const QString outputDir = qEnvironmentVariable("ARACHNEL_CACHE_OUTPUT_DIR");
    if (!outputDir.isEmpty()) {
        QVERIFY(QDir().mkpath(outputDir));
        const QString copy = QDir(outputDir).filePath(QString::fromLatin1(QTest::currentDataTag()) + ".mp4");
        QFile::remove(copy);
        QVERIFY(QFile::copy(QUrl(local).toLocalFile(), copy));
    }
    QTest::qWait(100);
    QCOMPARE(ready.size(), 1);
}

void TrailerCacheAudioTest::remuxFailureRetry()
{
    const QString root = qEnvironmentVariable("ARACHNEL_CACHE_FIXTURES");
    if (root.isEmpty())
        QSKIP("Set ARACHNEL_CACHE_FIXTURES to the local synthetic fixture root");
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    FixtureServer server;
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QVERIFY(loadFixture(server, root + "/separate"));
    TrailerCache cache(nullptr, directory.path());
    QSignalSpy ready(&cache, &TrailerCache::ready);
    QSignalSpy failed(&cache, &TrailerCache::failed);
    const QString url = QStringLiteral("http://127.0.0.1:%1/master.m3u8").arg(server.serverPort());
    const unsigned before = trailerCacheRemuxCallsForTest();
    trailerCacheFailNextRemuxForTest();
    cache.prefetch(url);
    QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 20000);
    QCOMPARE(trailerCacheRemuxCallsForTest(), before + 1);
    QCOMPARE(failed.size(), 0);
    const QString local = ready.at(0).at(1).toString();
    QVERIFY(local.endsWith(QStringLiteral("/master.m3u8")));
    QCOMPARE(cache.localUrlFor(url), local);
    const QDir cached = QFileInfo(QUrl(local).toLocalFile()).dir();
    QVERIFY(QFileInfo::exists(cached.filePath("video.m3u8")));
    for (const QString& name : {QStringLiteral("init_0.mp4"), QStringLiteral("init_1.mp4"),
                                QStringLiteral("seg_0_000.m4s"), QStringLiteral("seg_1_000.m4s")}) {
        QFile file(cached.filePath(name));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), server.files.value('/' + name.toUtf8()));
    }
    const QString outputDir = qEnvironmentVariable("ARACHNEL_CACHE_OUTPUT_DIR");
    if (!outputDir.isEmpty()) {
        const QDir fallback(outputDir + "/fallback");
        QVERIFY(QDir().mkpath(fallback.path()));
        for (const QString& name : cached.entryList(QDir::Files)) {
            QFile::remove(fallback.filePath(name));
            QVERIFY(QFile::copy(cached.filePath(name), fallback.filePath(name)));
        }
    }
    QTest::qWait(100);
    QCOMPARE(ready.size(), 1);
    cache.discard(url);
    cache.prefetch(url);
    QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 2, 20000);
    QCOMPARE(trailerCacheRemuxCallsForTest(), before + 2);
    QVERIFY(cache.localUrlFor(url).endsWith(QStringLiteral("/remux.mp4")));
    QCOMPARE(ready.at(1).at(1).toString(), cache.localUrlFor(url));
    QCOMPARE(failed.size(), 0);
}

void TrailerCacheAudioTest::remuxCancellation()
{
    const QString root = qEnvironmentVariable("ARACHNEL_CACHE_FIXTURES");
    if (root.isEmpty())
        QSKIP("Set ARACHNEL_CACHE_FIXTURES to the local synthetic fixture root");
    QTemporaryDir directory;
    FixtureServer server;
    QVERIFY(directory.isValid());
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QVERIFY(loadFixture(server, root + "/separate"));
    TrailerCache cache(nullptr, directory.path());
    QSignalSpy ready(&cache, &TrailerCache::ready);
    const QString base = QStringLiteral("http://127.0.0.1:%1/master.m3u8").arg(server.serverPort());
    const QString first = base + "?a=1";
    const QString second = base + "?a=2";
    trailerCacheHoldResultForTest();
    cache.prefetch(first);
    QTRY_VERIFY_WITH_TIMEOUT(trailerCacheResultHeldForTest(), 20000);
    QCOMPARE(QDir(directory.path()).entryList({QStringLiteral("remux-work-*")}, QDir::Files).size(), 1);
    QVERIFY(cache.localUrlFor(second).isEmpty());
    cache.discard(second);
    cache.prefetch(second);
    QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 20000);
    QCOMPARE(ready.at(0).at(0).toString(), second);
    QCOMPARE(ready.at(0).at(1).toString(), cache.localUrlFor(second));
    QTest::qWait(100);
    QCOMPARE(ready.size(), 1);
    QTRY_VERIFY_WITH_TIMEOUT(!trailerCacheReservedForTest(), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(QDir(directory.path()).entryList({QStringLiteral("remux-work-*")}, QDir::Files).isEmpty(), 10000);
    cache.discard(second);
    cache.prefetch(second);
    QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 2, 20000);
    QVERIFY(cache.localUrlFor(second).endsWith(QStringLiteral("/remux.mp4")));
}

void TrailerCacheAudioTest::remuxRejectOutOfOrder()
{
    const QString root = qEnvironmentVariable("ARACHNEL_CACHE_FIXTURES");
    if (root.isEmpty())
        QSKIP("Set ARACHNEL_CACHE_FIXTURES to the local synthetic fixture root");
    QTemporaryDir directory;
    FixtureServer server;
    QVERIFY(directory.isValid());
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QVERIFY(loadFixture(server, root + "/separate"));
    QByteArray& video = server.files["/stream_0.m3u8"];
    video.replace("seg_0_000.m4s", "swap-temp.m4s");
    video.replace("seg_0_001.m4s", "seg_0_000.m4s");
    video.replace("swap-temp.m4s", "seg_0_001.m4s");
    TrailerCache cache(nullptr, directory.path());
    QSignalSpy ready(&cache, &TrailerCache::ready);
    const unsigned before = trailerCacheRemuxCallsForTest();
    const QString url = QStringLiteral("http://127.0.0.1:%1/master.m3u8").arg(server.serverPort());
    cache.prefetch(url);
    QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 20000);
    QCOMPARE(trailerCacheRemuxCallsForTest(), before + 1);
    QVERIFY(cache.localUrlFor(url).endsWith(QStringLiteral("/master.m3u8")));
    QCOMPARE(ready.at(0).at(1).toString(), cache.localUrlFor(url));
}

void TrailerCacheAudioTest::remuxRejectUnknownAudio()
{
    const QString root = qEnvironmentVariable("ARACHNEL_CACHE_FIXTURES");
    if (root.isEmpty())
        QSKIP("Set ARACHNEL_CACHE_FIXTURES to the local synthetic fixture root");
    QTemporaryDir directory;
    FixtureServer server;
    QVERIFY(directory.isValid());
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QVERIFY(loadFixture(server, root + "/separate"));
    server.files["/master.m3u8"].replace("AUDIO=\"group_aud\"", "AUDIO=\"missing\"");
    TrailerCache cache(nullptr, directory.path());
    QSignalSpy ready(&cache, &TrailerCache::ready);
    const unsigned before = trailerCacheRemuxCallsForTest();
    const QString url = QStringLiteral("http://127.0.0.1:%1/master.m3u8").arg(server.serverPort());
    cache.prefetch(url);
    QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 20000);
    QCOMPARE(trailerCacheRemuxCallsForTest(), before);
    QVERIFY(cache.localUrlFor(url).endsWith(QStringLiteral("/master.m3u8")));
    QCOMPARE(ready.at(0).at(1).toString(), cache.localUrlFor(url));
}

void TrailerCacheAudioTest::remuxBudgetAndAliases()
{
    const QString root = qEnvironmentVariable("ARACHNEL_CACHE_FIXTURES");
    if (root.isEmpty())
        QSKIP("Set ARACHNEL_CACHE_FIXTURES to the local synthetic fixture root");
    struct ResetBudget { ~ResetBudget() { trailerCacheSetBudgetForTest(0); } } reset;
    trailerCacheSetBudgetForTest(34LL * 1024 * 1024);
    QTemporaryDir directory;
    FixtureServer server;
    QVERIFY(directory.isValid());
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QVERIFY(loadFixture(server, root + "/separate"));
    QFile old(directory.filePath("old.bin"));
    QVERIFY(old.open(QIODevice::ReadWrite));
    QVERIFY(old.resize(2 * 1024 * 1024));
    QVERIFY(old.setFileTime(QDateTime::fromSecsSinceEpoch(100), QFileDevice::FileModificationTime));
    old.close();
    TrailerCache cache(nullptr, directory.path());
    QSignalSpy ready(&cache, &TrailerCache::ready);
    const QString base = QStringLiteral("http://127.0.0.1:%1/master.m3u8").arg(server.serverPort());
    const QString first = base + "?a=1";
    const QString second = base + "?a=2";
    trailerCacheHoldResultForTest();
    cache.prefetch(first);
    QTRY_VERIFY_WITH_TIMEOUT(trailerCacheResultHeldForTest(), 20000);
    QVERIFY(!QFileInfo::exists(old.fileName()));
    QCOMPARE(QDir(directory.path()).entryList({QStringLiteral("remux-work-*")}, QDir::Files).size(), 1);
    cache.prefetch(second);
    trailerCacheReleaseResultForTest();
    QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 2, 20000);
    QCOMPARE(cache.localUrlFor(first), cache.localUrlFor(second));
    QVERIFY(cache.localUrlFor(first).endsWith(QStringLiteral("/remux.mp4")));
    for (const auto& args : ready)
        QCOMPARE(args.at(1).toString(), cache.localUrlFor(first));
    QTRY_VERIFY_WITH_TIMEOUT(QDir(directory.path()).entryList({QStringLiteral("remux-work-*")}, QDir::Files).isEmpty(), 10000);
}

void TrailerCacheAudioTest::remuxDestruction()
{
    const QString root = qEnvironmentVariable("ARACHNEL_CACHE_FIXTURES");
    if (root.isEmpty())
        QSKIP("Set ARACHNEL_CACHE_FIXTURES to the local synthetic fixture root");
    QTemporaryDir directory;
    FixtureServer server;
    QVERIFY(directory.isValid());
    QVERIFY(server.listen(QHostAddress::LocalHost, 0));
    QVERIFY(loadFixture(server, root + "/separate"));
    auto* cache = new TrailerCache(nullptr, directory.path());
    const QString url = QStringLiteral("http://127.0.0.1:%1/master.m3u8").arg(server.serverPort());
    trailerCacheHoldResultForTest();
    cache->prefetch(url);
    QTRY_VERIFY_WITH_TIMEOUT(trailerCacheResultHeldForTest(), 20000);
    QCOMPARE(QDir(directory.path()).entryList({QStringLiteral("remux-work-*")}, QDir::Files).size(), 1);
    delete cache;
    QTRY_VERIFY_WITH_TIMEOUT(!trailerCacheReservedForTest(), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(QDir(directory.path()).entryList({QStringLiteral("remux-work-*")}, QDir::Files).isEmpty(), 10000);
    QVERIFY(!QFileInfo::exists(directory.filePath("remux.mp4")));
}
