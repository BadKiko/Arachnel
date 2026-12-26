#include "catalog_source_count.h"

#include <QtTest>

using namespace arachnel::core;

class CatalogSourceCountTest : public QObject
{
    Q_OBJECT

private slots:
    void sourceCountsSurviveMoveAndReload();
};

void CatalogSourceCountTest::sourceCountsSurviveMoveAndReload()
{
    QHash<QString, int> counts;
    QHash<QString, QVector<CatalogEntry>> catalogs;
    const QString first = QStringLiteral("first");
    const QString second = QStringLiteral("second");
    QCOMPARE(catalogSourceCount(first, counts, catalogs), -1);
    catalogs.insert(first, QVector<CatalogEntry>(12));
    counts.insert(first, catalogs.value(first).size());
    catalogs.insert(second, QVector<CatalogEntry>(3));
    counts.insert(second, 3);
    QVector<CatalogEntry> merged = std::move(catalogs[first]);
    catalogs[first] = {};
    QCOMPARE(merged.size(), 12);
    QCOMPARE(catalogSourceCount(first, counts, catalogs), 12);
    QCOMPARE(catalogSourceCount(second, counts, catalogs), 3);
    counts.remove(first);
    catalogs.remove(first);
    QCOMPARE(catalogSourceCount(first, counts, catalogs), -1);
    catalogs.insert(first, QVector<CatalogEntry>(12));
    counts.insert(first, catalogs.value(first).size());
    QCOMPARE(catalogSourceCount(first, counts, catalogs), 12);
    catalogs[first].clear();
    counts.insert(first, 0);
    QCOMPARE(catalogSourceCount(first, counts, catalogs), 0);
    QCOMPARE(catalogSourceCount({}, counts, catalogs), -1);
}

QTEST_APPLESS_MAIN(CatalogSourceCountTest)
#include "test_catalog_source_count.moc"
