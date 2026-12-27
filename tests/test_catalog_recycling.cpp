#include "catalog_filter_service.h"
#include "catalog_parser.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickView>
#include <QTemporaryDir>
#include <QtTest>
#include <algorithm>

namespace arachnel {
void logDiagnostic(const QString&) {}
} // namespace arachnel
using namespace arachnel::core;

class IdentityTest : public QObject
{
    Q_OBJECT
private slots:
    void discoverSearchSort_data();
    void discoverSearchSort();
};

static QObject* cardAt(QObject* root, int row)
{
    QVariant result;
    if (!QMetaObject::invokeMethod(root, "cardAt", Q_RETURN_ARG(QVariant, result),
                                   Q_ARG(QVariant, row)))
        return nullptr;
    return result.value<QObject*>();
}

void IdentityTest::discoverSearchSort_data()
{
    QTest::addColumn<bool>("listMode");
    QTest::newRow("grid") << false;
    QTest::newRow("list") << true;
}

void IdentityTest::discoverSearchSort()
{
    QFETCH(bool, listMode);
    QJsonArray rows;
    const QStringList titles = {"Terra Marker Quick", "Terra Marker Slow", "Terra Marker Retry",
                                "Il Vecchio",         "Specchio",          "Milford Sound",
                                "18+ Room",           "R18 Racer",         "XXXL Burger",
                                "Terra Video HLS",    "Terra Video MP4",   "Terra Video Missing"};
    const QStringList ids = {"terra-marker-quick-qa",
                             "terra-marker-slow-qa",
                             "terra-marker-retry-qa",
                             "qa021-0",
                             "qa021-1",
                             "qa021-2",
                             "qa021-3",
                             "qa021-4",
                             "qa021-5",
                             "qa021-6",
                             "qa021-7",
                             "qa021-8"};
    for (int i = 0; i < titles.size(); ++i)
        rows.append(
            QJsonObject{{"id", ids.at(i)},
                        {"title", titles.at(i)},
                        {"fileSize", "1 MB"},
                        {"uris", QJsonArray{QString("https://example.invalid/%1").arg(i)}}});
    const QByteArray payload = QJsonDocument(QJsonObject{{"downloads", rows}}).toJson();
    QVector<CatalogEntry> cache = parseCatalogFeed(payload, "synthetic");
    QVERIFY(compactSearchText("Terra Marker Quick") != compactSearchText("Terra Marker Slow"));
    QCOMPARE(cache.size(), 12);
    for (int i = 0; i < cache.size(); ++i) {
        cache[i].sizeLabel = QString::number(i + 1) + " MB";
        cache[i].coverUrl = QString("synthetic-cover-%1").arg(i);
        prepareCatalogEntry(cache[i]);
    }
    CatalogModel model;
    CatalogFilterService filters(&model);
    filters.setCache(&cache);
    QTemporaryDir staging;
    QVERIFY(staging.isValid());
    QDir stage(staging.path());
    QVERIFY(stage.mkpath("components"));
    QVERIFY(stage.mkpath("Arachnel/Core"));
    const QDir source(QStringLiteral(CATALOG_TEST_SOURCE_DIR));
    const QDir components(source.filePath("qml/components"));
    for (const QString& name : components.entryList({"*.qml"}, QDir::Files))
        QVERIFY(QFile::copy(components.filePath(name), stage.filePath("components/" + name)));
    QVERIFY(QFile::copy(source.filePath("qml/theme/AppMotion.qml"),
                        stage.filePath("components/AppMotion.qml")));
    QVERIFY(QFile::copy(source.filePath("tests/catalog_recycling/Appearance.qml"),
                        stage.filePath("components/Appearance.qml")));
    QVERIFY(QFile::copy(source.filePath("tests/catalog_recycling/Core.qml"),
                        stage.filePath("Arachnel/Core/Core.qml")));
    QVERIFY(QFile::copy(source.filePath("tests/catalog_recycling/scene.qml"),
                        stage.filePath("scene.qml")));
    QFile componentsModule(stage.filePath("components/qmldir"));
    QVERIFY(componentsModule.open(QIODevice::WriteOnly));
    componentsModule.write(
        "singleton AppMotion 1.0 AppMotion.qml\nsingleton Appearance 1.0 Appearance.qml\n");
    componentsModule.close();
    QFile coreModule(stage.filePath("Arachnel/Core/qmldir"));
    QVERIFY(coreModule.open(QIODevice::WriteOnly));
    coreModule.write("module Arachnel.Core\nsingleton Core 1.0 Core.qml\n");
    coreModule.close();
#ifdef Q_OS_WIN
    const QByteArray materialBin = QFileInfo(QStringLiteral(CATALOG_TEST_MATERIAL_DIR))
                                       .absolutePath()
                                       .toLocal8Bit();
    qputenv("PATH", materialBin + ';' + qgetenv("PATH"));
#endif
    QQuickView view;
    view.engine()->addImportPath(staging.path());
    view.engine()->addImportPath(QStringLiteral(CATALOG_TEST_MATERIAL_DIR));
    view.rootContext()->setContextProperty("catalogModel", &model);
    view.setSource(QUrl::fromLocalFile(stage.filePath("scene.qml")));
    QVERIFY2(view.status() == QQuickView::Ready,
             qPrintable(view.errors().isEmpty() ? QString() : view.errors().first().toString()));
    view.show();
    QVERIFY(QTest::qWaitForWindowExposed(&view));
    QObject* root = view.rootObject();
    root->setProperty("listMode", listMode);
    auto verifyRows = [&]() {
        QMetaObject::invokeMethod(root, "flushView");
        QCoreApplication::processEvents();
        for (int i = 0; i < model.count(); ++i) {
            QObject* card = cardAt(root, i);
            if (!card) {
                qWarning() << "missing card" << i;
                return false;
            }
            for (const auto& role : {qMakePair("entryId", int(CatalogModel::EntryIdRole)),
                                     qMakePair("title", int(CatalogModel::TitleRole)),
                                     qMakePair("sizeLabel", int(CatalogModel::SizeLabelRole)),
                                     qMakePair("coverUrl", int(CatalogModel::CoverUrlRole))}) {
                const QString actual = card->property(role.first).toString();
                const QString expected = model.data(model.index(i), role.second).toString();
                if (actual != expected) {
                    qWarning() << "row" << i << role.first << "card" << actual << "model"
                               << expected;
                    return false;
                }
            }
        }
        return true;
    };
    model.setSortModeQuiet(CatalogModel::SortTitleDesc);
    filters.applyFilter("");
    QTRY_COMPARE(model.count(), 12);
    QVERIFY(verifyRows());
    filters.applyFilter("Quick");
    QTRY_COMPARE(model.count(), 1);
    QVERIFY(verifyRows());
    root->setProperty("bound", false);
    filters.applyFilter("");
    QTRY_COMPARE(model.count(), 12);
    root->setProperty("bound", true);
    for (int i = 0; i < 12; ++i)
        model.notifyEntryChanged(cache[i].id);
    QVERIFY(verifyRows());
    const QVariantMap quickDetails = model.entryInfo("terra-marker-quick-qa");
    QCOMPARE(quickDetails.value("entryId").toString(), QString("terra-marker-quick-qa"));
    QCOMPARE(quickDetails.value("title").toString(), QString("Terra Marker Quick"));
    const int cacheQuick = 0;
    cache[cacheQuick].sizeLabel = "77 MB";
    QVERIFY(model.notifyEntryChanged(cache[cacheQuick].id));
    QVERIFY(verifyRows());
    cache[3].title = "Il Vecchio updated";
    QVERIFY(model.notifyEntryChanged(cache[3].id));
    QVERIFY(verifyRows());
    root->setProperty("listMode", !listMode);
    QVERIFY(verifyRows());
    root->setProperty("listMode", listMode);
    QVERIFY(verifyRows());
    QVector<int> order;
    for (int i = cache.size() - 1; i >= 0; --i)
        order.append(i);
    for (int cycle = 0; cycle < 50; ++cycle) {
        root->setProperty("bound", false);
        model.setVisibleIndicesPresorted({0});
        model.setVisibleIndicesPresorted(order);
        root->setProperty("bound", true);
        for (const auto& entry : cache)
            model.notifyEntryChanged(entry.id);
        QVERIFY2(verifyRows(), qPrintable(QString("cycle %1").arg(cycle)));
        std::reverse(order.begin(), order.end());
    }
    model.setSortModeQuiet(CatalogModel::SortTitleAsc);
    filters.applyFilter("");
    QTRY_COMPARE(model.data(model.index(0), CatalogModel::TitleRole).toString(),
                 QString("18+ Room"));
    QVERIFY(verifyRows());
    const int quickRow = model.indexOfEntry("terra-marker-quick-qa");
    QVERIFY(quickRow >= 0);
    QQuickItem* quickCard = qobject_cast<QQuickItem*>(cardAt(root, quickRow));
    QVERIFY(quickCard);
    const QPoint clickPoint = quickCard->mapToScene(QPointF(30, 30)).toPoint();
    QTest::mouseClick(&view, Qt::LeftButton, Qt::NoModifier, clickPoint);
    QTRY_COMPARE(root->property("openedId").toString(), QString("terra-marker-quick-qa"));
    root->setProperty("openedId", "");
    QTest::mousePress(&view, Qt::LeftButton, Qt::NoModifier, clickPoint);
    QVector<int> reversed;
    for (int i = cache.size() - 1; i >= 0; --i)
        reversed.append(i);
    model.setVisibleIndicesPresorted(reversed);
    QMetaObject::invokeMethod(root, "flushView");
    QCoreApplication::processEvents();
    QTest::mouseRelease(&view, Qt::LeftButton, Qt::NoModifier, clickPoint);
    const QString opened = root->property("openedId").toString();
    QVERIFY2(opened.isEmpty() || opened == "terra-marker-quick-qa",
             qPrintable("unexpected click " + opened));
}
QTEST_MAIN(IdentityTest)
#include "test_catalog_recycling.moc"
