#include "catalog_filter_service.h"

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

QTEST_GUILESS_MAIN(CatalogAdultTest)
#include "test_catalog_adult.moc"
