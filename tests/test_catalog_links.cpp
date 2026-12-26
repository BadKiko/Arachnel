#include "catalog_model.h"
#include "catalog_parser.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

using namespace arachnel::core;

class CatalogLinksTest : public QObject
{
    Q_OBJECT
private slots:
    void cachedMetadataKeepsSourceLink();
    void laterMetadataKeepsSourceLink();
    void independentSourcesAndUriKinds();
    void renameKeepsIdentityAndLinks();
};

static CatalogEntry syntheticEntry(const QString& source, const QString& id, const QString& title,
                                   const QStringList& uris)
{
    QJsonObject row{{"id", id}, {"title", title}, {"fileSize", "303 MB"},
                    {"articleUrl", "https://source.invalid/article"},
                    {"uris", QJsonArray::fromStringList(uris)}};
    QJsonObject feed{{"downloads", QJsonArray{row}}};
    auto entries = parseCatalogFeed(QJsonDocument(feed).toJson(), source);
    Q_ASSERT(entries.size() == 1);
    return entries.at(0);
}

void CatalogLinksTest::cachedMetadataKeepsSourceLink()
{
    const QString url = "https://source.invalid/archive.zip";
    auto entry = syntheticEntry("source-a", "a-id", "Synthetic Title", {url});
    entry.steamAppId = "12345";
    prepareCatalogEntry(entry);
    QCOMPARE(entry.id, QString("a-id"));
    QCOMPARE(entry.sourceId, QString("source-a"));
    QCOMPARE(entry.magnetUris, QStringList{url});
    QCOMPARE(entry.sourcePageUrl, QString("https://source.invalid/article"));
}

void CatalogLinksTest::laterMetadataKeepsSourceLink()
{
    const QString url = "https://source.invalid/archive.zip";
    auto entry = syntheticEntry("source-a", "a-id", "Synthetic Title", {url});
    prepareCatalogEntry(entry);
    QCOMPARE(entry.magnetUris, QStringList{url});
    entry.steamAppId = "12345";
    prepareCatalogEntry(entry);
    QCOMPARE(entry.magnetUris, QStringList{url});
    QVector<CatalogEntry> cache{entry};
    CatalogModel model;
    model.bindSource(&cache);
    model.setVisibleIndicesPresorted({0});
    const auto* selected = model.entryById("a-id");
    QVERIFY(selected);
    QCOMPARE(selected->sourceId, QString("source-a"));
    QCOMPARE(selected->magnetUris, QStringList{url});
}

void CatalogLinksTest::independentSourcesAndUriKinds()
{
    const QString magnet = "magnet:?xt=urn:btih:0123456789012345678901234567890123456789";
    const QString url = "https://other.invalid/file.zip";
    auto a = syntheticEntry("source-a", "a-id", "Same Title", {magnet});
    auto b = syntheticEntry("source-b", "b-id", "Same Title", {url});
    auto empty = syntheticEntry("source-c", "c-id", "No Link", {});
    for (auto* entry : {&a, &b, &empty}) {
        entry->steamAppId = "12345";
        prepareCatalogEntry(*entry);
    }
    QCOMPARE(a.magnetUris, QStringList{magnet});
    QCOMPARE(b.magnetUris, QStringList{url});
    QVERIFY(empty.magnetUris.isEmpty());
    QVector<CatalogEntry> cache{a, b, empty};
    CatalogModel model;
    model.bindSource(&cache);
    model.setVisibleIndicesPresorted({0, 1, 2});
    const auto* selected = model.entryById("b-id");
    QVERIFY(selected);
    QCOMPARE(selected->sourceId, QString("source-b"));
    QCOMPARE(selected->magnetUris, QStringList{url});
    QVERIFY(!model.entryById("missing"));
}

void CatalogLinksTest::renameKeepsIdentityAndLinks()
{
    const QString url = "https://source.invalid/archive.zip";
    const QString magnet = "magnet:?xt=urn:btih:0123456789012345678901234567890123456789";
    auto original = syntheticEntry("source-a", "a-id", "Synthetic Title", {url, magnet});
    auto renamed = syntheticEntry("source-a", "a-id", "Synthetic Title Expanded", {url, magnet});
    original.steamAppId = "12345";
    renamed.steamAppId = "12345";
    prepareCatalogEntry(original);
    prepareCatalogEntry(renamed);
    QCOMPARE(original.id, renamed.id);
    QCOMPARE(original.sourceId, renamed.sourceId);
    QCOMPARE(original.magnetUris, (QStringList{url, magnet}));
    QCOMPARE(renamed.magnetUris, original.magnetUris);
}

QTEST_GUILESS_MAIN(CatalogLinksTest)
#include "test_catalog_links.moc"
