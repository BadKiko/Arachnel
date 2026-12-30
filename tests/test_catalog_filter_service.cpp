#include "catalog_filter_service.h"

#include <QReadWriteLock>
#include <QThreadPool>
#include <QtTest>

#include <algorithm>
#include <functional>
#include <numeric>

namespace arachnel {
void logDiagnostic(const QString&) {}
} // namespace arachnel

using namespace arachnel::core;

namespace {

QVector<CatalogEntry> makeSampleCatalog()
{
    struct Row {
        const char* id;
        const char* title;
        const char* source;
        const char* date;
        qint64 size;
        InstallKind kind;
        quint32 genreBits;
        bool adult;
    };
    const Row rows[] = {
        {"1", "Delta Game", "srcA", "2025-01-10", 5000, InstallKind::PortableArchive, 1u << 0, false},
        {"2", "Alpha Game", "srcB", "2025-03-05", 1000, InstallKind::BundledFix, 1u << 1, false},
        {"3", "Charlie Game", "srcA", "2024-12-01", 9000, InstallKind::PortableArchive, 1u << 0, true},
        {"4", "Bravo Game", "srcB", "2025-02-20", 3000, InstallKind::Installer, 1u << 1, false},
        {"5", "Echo Game", "srcC", "2025-04-01", 7000, InstallKind::FixDownload, 1u << 0, false},
        {"6", "Foxtrot Game", "srcA", "2023-11-15", 2000, InstallKind::PortableArchive, 1u << 2, true},
    };

    QVector<CatalogEntry> entries;
    entries.reserve(static_cast<int>(std::size(rows)));
    for (const Row& r : rows) {
        CatalogEntry entry;
        entry.id = QString::fromLatin1(r.id);
        entry.title = QString::fromLatin1(r.title);
        entry.sourceId = QString::fromLatin1(r.source);
        entry.uploadDate = QString::fromLatin1(r.date);
        entry.installKind = r.kind;
        entry.adult = r.adult;
        prepareCatalogEntry(entry);
        entry.sizeBytes = r.size;
        entry.genreBits = r.genreBits;
        entries.append(entry);
    }
    return entries;
}

QStringList visibleIds(const CatalogModel& model)
{
    QStringList ids;
    ids.reserve(model.count());
    for (int i = 0; i < model.count(); ++i)
        ids.append(model.data(model.index(i, 0), CatalogModel::EntryIdRole).toString());
    return ids;
}

QStringList expectedIds(const QVector<CatalogEntry>& entries, CatalogModel::SortMode mode,
                        const std::function<bool(const CatalogEntry&)>& predicate = {})
{
    QVector<int> idx(entries.size());
    std::iota(idx.begin(), idx.end(), 0);
    if (predicate) {
        idx.erase(std::remove_if(idx.begin(), idx.end(),
                                 [&](int i) { return !predicate(entries.at(i)); }),
                  idx.end());
    }
    std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) {
        return catalogEntryLess(entries.at(a), entries.at(b), mode);
    });
    QStringList ids;
    ids.reserve(idx.size());
    for (int i : idx)
        ids.append(entries.at(i).id);
    return ids;
}

} // namespace

class CatalogFilterServiceTest : public QObject
{
    Q_OBJECT
private slots:
    void cachedPreSortedMatchesAllSortModesAndFilters();
    void invalidateAndSyncRefreshSortOrder();
    void syncFilterRowInvalidatesInFlightSort();
    void destroyAfterQueueingFiltersDoesNotCrash();
};

void CatalogFilterServiceTest::cachedPreSortedMatchesAllSortModesAndFilters()
{
    QVector<CatalogEntry> entries = makeSampleCatalog();
    QReadWriteLock lock;
    CatalogModel model;
    CatalogFilterService filters(&model);
    filters.setCache(&entries);
    filters.setCacheLock(&lock);

    const CatalogModel::SortMode modes[] = {
        CatalogModel::SortNewest,
        CatalogModel::SortOldest,
        CatalogModel::SortTitleAsc,
        CatalogModel::SortTitleDesc,
        CatalogModel::SortPortableFirst,
        CatalogModel::SortNonPortableFirst,
        CatalogModel::SortSizeLargest,
        CatalogModel::SortSizeSmallest,
    };

    for (CatalogModel::SortMode mode : modes) {
        model.setSortModeQuiet(static_cast<int>(mode));

        // First browse populates cached sort order for this mode.
        filters.setHideAdult(false);
        filters.setHiddenSourceIds({});
        filters.setGenreFilter({});
        filters.applyFilter({});
        QTRY_COMPARE(visibleIds(model), expectedIds(entries, mode));

        // Second browse with hideAdult uses cached pre-sorted order.
        filters.setHideAdult(true);
        QTRY_COMPARE(visibleIds(model),
                     expectedIds(entries, mode, [](const CatalogEntry& e) { return !e.adult; }));

        // Third browse with hidden source uses cached pre-sorted order.
        filters.setHideAdult(false);
        filters.setHiddenSourceIds({QStringLiteral("srcB")});
        QTRY_COMPARE(visibleIds(model), expectedIds(entries, mode, [](const CatalogEntry& e) {
                         return e.sourceId != QStringLiteral("srcB");
                     }));
    }

    // Genre filter on cached sort order.
    const QStringList genres = filters.availableGenres();
    model.setSortModeQuiet(static_cast<int>(CatalogModel::SortTitleAsc));
    filters.setHiddenSourceIds({});
    filters.setHideAdult(false);
    filters.applyFilter({});
    QTRY_COMPARE(visibleIds(model), expectedIds(entries, CatalogModel::SortTitleAsc));
    if (!genres.isEmpty()) {
        filters.setGenreFilter(genres.first());
        QTRY_VERIFY(model.count() <= entries.size());
    }
    filters.clearFilters();
    QTRY_COMPARE(visibleIds(model), expectedIds(entries, CatalogModel::SortTitleAsc));
}

void CatalogFilterServiceTest::invalidateAndSyncRefreshSortOrder()
{
    QVector<CatalogEntry> entries = makeSampleCatalog();
    QReadWriteLock lock;
    CatalogModel model;
    CatalogFilterService filters(&model);
    filters.setCache(&entries);
    filters.setCacheLock(&lock);

    model.setSortModeQuiet(static_cast<int>(CatalogModel::SortTitleAsc));
    filters.applyFilter({});
    QTRY_COMPARE(visibleIds(model), expectedIds(entries, CatalogModel::SortTitleAsc));

    // Patch a single row via syncFilterRow so cached sort order is invalidated.
    {
        QWriteLocker locker(&lock);
        entries[0].title = QStringLiteral("Zeta Game");
        entries[0].adult = true;
        prepareCatalogEntry(entries[0]);
    }
    filters.syncFilterRow(0);
    filters.setHideAdult(true);
    QTRY_COMPARE(visibleIds(model),
                 expectedIds(entries, CatalogModel::SortTitleAsc,
                             [](const CatalogEntry& e) { return !e.adult; }));

    // Replace cache content with the same size and call invalidateTable().
    {
        QWriteLocker locker(&lock);
        entries[1].title = QStringLiteral("Omega Game");
        entries[1].adult = false;
        prepareCatalogEntry(entries[1]);
    }
    filters.invalidateTable();
    filters.setHideAdult(false);
    QTRY_COMPARE(visibleIds(model), expectedIds(entries, CatalogModel::SortTitleAsc));
}

void CatalogFilterServiceTest::syncFilterRowInvalidatesInFlightSort()
{
    QVector<CatalogEntry> entries = makeSampleCatalog();
    QReadWriteLock lock;
    CatalogModel model;
    CatalogFilterService filters(&model);
    filters.setCache(&entries);
    filters.setCacheLock(&lock);

    model.setSortModeQuiet(static_cast<int>(CatalogModel::SortTitleAsc));
    filters.applyFilter({});
    QTRY_COMPARE(visibleIds(model), expectedIds(entries, CatalogModel::SortTitleAsc));

    // Queue an uncached browse sort and patch row 0 before returning to the event loop so any
    // in-flight worker carries a stale sort epoch and cannot poison m_sortedByMode.
    for (int round = 0; round < 16; ++round) {
        const CatalogModel::SortMode mode = (round % 2 == 0) ? CatalogModel::SortTitleDesc
                                                             : CatalogModel::SortTitleAsc;
        model.setSortModeQuiet(static_cast<int>(mode));
        filters.applyFilter({});

        {
            QWriteLocker locker(&lock);
            entries[0].title = (round % 2 == 0) ? QStringLiteral("Zeta %1").arg(round)
                                                : QStringLiteral("Aardvark %1").arg(round);
            prepareCatalogEntry(entries[0]);
        }
        filters.syncFilterRow(0);

        QThreadPool::globalInstance()->waitForDone(5000);
        QCoreApplication::processEvents();

        filters.setHideAdult(round % 2 == 0);
        QTRY_COMPARE(visibleIds(model),
                     expectedIds(entries, mode, [round](const CatalogEntry& e) {
                         return (round % 2 != 0) || !e.adult;
                     }));
    }
}

void CatalogFilterServiceTest::destroyAfterQueueingFiltersDoesNotCrash()
{
    QVector<CatalogEntry> entries = makeSampleCatalog();
    QReadWriteLock lock;
    CatalogModel model;

    {
        CatalogFilterService filters(&model);
        filters.setCache(&entries);
        filters.setCacheLock(&lock);
        for (int i = 0; i < 8; ++i) {
            model.setSortModeQuiet(i % 8);
            filters.applyFilter(i % 2 == 0 ? QString() : QStringLiteral("alpha"));
        }
    }

    QThreadPool::globalInstance()->waitForDone(5000);
    QCoreApplication::processEvents();
}

QTEST_GUILESS_MAIN(CatalogFilterServiceTest)
#include "test_catalog_filter_service.moc"
