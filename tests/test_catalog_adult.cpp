#include "catalog_filter_service.h"
#include "catalog_discover_policy.h"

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

QTEST_GUILESS_MAIN(CatalogAdultTest)
#include "test_catalog_adult.moc"
