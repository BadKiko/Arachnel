#include "catalog_filter_service.h"
#include "catalog_discover_policy.h"
#include "catalog_parser.h"

#include <QtTest>

namespace arachnel {
void logDiagnostic(const QString&) {}
}

using namespace arachnel::core;

class CatalogAdultTest : public QObject
{
    Q_OBJECT
private slots:
    void filtersSyntheticTitles();
    void discoverEligibilityAndRandomSelection();
    void hydraFeedReadsAdultAndGenres();
};

void CatalogAdultTest::filtersSyntheticTitles()
{
    const QStringList titles = {"Il Vecchio", "Specchio", "Milford Sound", "XXXL Burger",
                                "Alpha", "Bravo", "Charlie", "Delta", "Echo", "Foxtrot",
                                "18+ Room", "R18 Racer"};
    QVector<CatalogEntry> entries;
    for (int i = 0; i < titles.size(); ++i) {
        CatalogEntry entry;
        entry.id = QString::number(i);
        entry.title = titles.at(i);
        entry.sourceId = "synthetic";
        prepareCatalogEntry(entry);
        entries.append(entry);
    }
    CatalogModel model;
    CatalogFilterService filters(&model);
    filters.setCache(&entries);
    filters.applyFilter({});
    QTRY_COMPARE(model.count(), 12);
    filters.setHideAdult(true);
    filters.applyFilter({});
    QTRY_COMPARE(model.count(), 10);
    for (int i = 0; i < 10; ++i)
        QVERIFY(model.indexOfEntry(QString::number(i)) >= 0);
    QVERIFY(model.indexOfEntry("10") < 0);
    QVERIFY(model.indexOfEntry("11") < 0);
    filters.setHideAdult(false);
    filters.applyFilter({});
    QTRY_COMPARE(model.count(), 12);
}

void CatalogAdultTest::discoverEligibilityAndRandomSelection()
{
    CatalogEntry safe;
    safe.id = "safe";
    safe.title = "Safe";
    safe.steamAppId = "1";
    CatalogEntry adult = safe;
    adult.id = "adult";
    adult.steamAppId = "2";
    adult.adult = true;
    QVector<CatalogEntry> entries{safe, adult};
    QHash<QString, int> index{{"safe", 0}, {"adult", 1}};
    QVERIFY(catalogWarmEntryAllowed(safe, false));
    QVERIFY(!catalogWarmEntryAllowed(adult, false));
    QVERIFY(catalogWarmEntryAllowed(adult, true));
    QVERIFY(discoverEntryAllowed(entries, index, "safe", false));
    QVERIFY(!discoverEntryAllowed(entries, index, "adult", false));
    QVERIFY(discoverEntryAllowed(entries, index, "adult", true));
    QVERIFY(!discoverEntryAllowed(entries, index, "missing", true));
    index["safe"] = 1;
    QVERIFY(!discoverEntryAllowed(entries, index, "safe", true));
    for (int i = 0; i < 50; ++i) {
        const auto hidden = randomDiscoverEntryIds(entries, 2, {}, false);
        QVERIFY(!hidden.contains("adult"));
        QVERIFY(randomDiscoverEntryIds({adult}, 1, {}, false).isEmpty());
        QCOMPARE(randomDiscoverEntryIds({adult}, 1, {}, true), QStringList{"adult"});
        QVERIFY(randomDiscoverEntryIds({adult}, 1, {"adult"}, true).isEmpty());
    }
}

void CatalogAdultTest::hydraFeedReadsAdultAndGenres()
{
    const QByteArray payload = R"({
        "name": "Test Hydra Feed",
        "downloads": [
            {
                "id": "adult-item",
                "title": "Night Shift",
                "adult": true,
                "genres": ["Action"],
                "tags": ["Indie"],
                "categories": ["Co-op"],
                "uris": ["magnet:?xt=urn:btih:0123456789abcdef0123456789abcdef01234567"]
            },
            {
                "id": "safe-item",
                "title": "Day Shift",
                "genres": ["Strategy"],
                "uris": ["magnet:?xt=urn:btih:fedcba9876543210fedcba9876543210fedcba98"]
            }
        ]
    })";
    QVector<CatalogEntry> entries = parseCatalogFeed(payload, QStringLiteral("hydra-test"));
    QCOMPARE(entries.size(), 2);
    QVERIFY(entries.at(0).adult);
    QVERIFY(!entries.at(1).adult);
    QVERIFY(entries.at(0).genres.contains(QStringLiteral("Action")));
    QVERIFY(entries.at(0).genres.contains(QStringLiteral("Indie")));
    QVERIFY(entries.at(0).genres.contains(QStringLiteral("Co-op")));
    for (CatalogEntry& entry : entries)
        prepareCatalogEntry(entry);
    QVERIFY(entries.at(0).genreBits != 0);
    QVERIFY(entries.at(1).genreBits != 0);

    CatalogModel model;
    CatalogFilterService filters(&model);
    filters.setCache(&entries);
    filters.applyFilter({});
    QTRY_COMPARE(model.count(), 2);

    filters.setHideAdult(true);
    filters.applyFilter({});
    QTRY_VERIFY(model.indexOfEntry(QStringLiteral("safe-item")) >= 0
                && model.indexOfEntry(QStringLiteral("adult-item")) < 0);
    QCOMPARE(model.count(), 1);

    filters.setHideAdult(false);
    filters.setGenreFilter(QStringLiteral("Action"));
    filters.applyFilter({});
    QTRY_VERIFY(model.indexOfEntry(QStringLiteral("adult-item")) >= 0
                && model.indexOfEntry(QStringLiteral("safe-item")) < 0);
    QCOMPARE(model.count(), 1);

    filters.setHideAdult(true);
    filters.applyFilter({});
    QTRY_COMPARE(model.count(), 0);
}

QTEST_GUILESS_MAIN(CatalogAdultTest)
#include "test_catalog_adult.moc"
