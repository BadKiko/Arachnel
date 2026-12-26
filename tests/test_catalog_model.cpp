#include "catalog_model.h"
#include <QGuiApplication>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QtTest>
using namespace arachnel::core;
class CatalogModelTest : public QObject
{
    Q_OBJECT
  private slots:
    void sameRowsAfterCacheReplacement();
    void reattachAfterFilter();
};
void CatalogModelTest::sameRowsAfterCacheReplacement()
{
    QVector<CatalogEntry> entries(2);
    entries[0].id = "old";
    entries[0].title = "Old";
    entries[0].coverUrl = "old-cover";
    entries[0].sizeLabel = "1 GB";
    entries[1].id = "other";
    entries[1].title = "Other";
    CatalogModel model;
    model.bindSource(&entries);
    model.setVisibleIndicesPresorted({0, 1});
    QQmlEngine engine;
    engine.rootContext()->setContextProperty("catalog", &model);
    QQmlComponent component(&engine);
    component.setData(R"(import QtQuick
        Item {
          id: top
          width: 200; height: 200
          property string lastClicked: ""
          property var firstRow: list.currentItem
          property bool attached: true
          ListView { id: list
            anchors.fill: parent
            model: parent.attached ? catalog : null
            delegate: Item {
              required property string entryId
              required property string title
              required property string coverUrl
              required property string sizeLabel
              property string shownCover: coverUrl
              property string shownSize: sizeLabel
              function openDetailsTest() { top.lastClicked = entryId }
              MouseArea { anchors.fill: parent; onClicked: parent.openDetailsTest() }
              objectName: "row" + index
              required property int index
              property string shown: title
              property string clicked: entryId
              width: 100; height: 40
            }
          }
        })",
                      QUrl());
    QScopedPointer<QObject> root(component.create());
    QVERIFY2(root, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(root.data())->setParentItem(window.contentItem());
    window.resize(200, 200);
    window.show();
    window.requestActivate();
    QTest::qWait(100);
    QTRY_VERIFY(root->property("firstRow").value<QObject *>());
    auto *row = root->property("firstRow").value<QObject *>();
    QCOMPARE(row->property("shown").toString(), QString("Old"));
    entries[0].id = "new";
    entries[0].title = "New";
    entries[0].coverUrl = "new-cover";
    entries[0].sizeLabel = "2 GB";
    QVERIFY(!model.entryById("old"));
    model.bindSource(&entries);
    model.setVisibleIndicesPresorted({0, 1});
    QCOMPARE(model.indexOfEntry("new"), 0);
    QCOMPARE(row->property("shown").toString(), QString("New"));
    QCOMPARE(row->property("clicked").toString(), QString("new"));
    QCOMPARE(row->property("shownCover").toString(), QString("new-cover"));
    QCOMPARE(row->property("shownSize").toString(), QString("2 GB"));
}
void CatalogModelTest::reattachAfterFilter()
{
    QVector<CatalogEntry> entries(3);
    for (int i = 0; i < entries.size(); ++i)
    {
        entries[i].id = QString("id%1").arg(i);
        entries[i].title = QString("title%1").arg(i);
    }
    CatalogModel model;
    model.bindSource(&entries);
    model.setVisibleIndicesPresorted({0, 1, 2});
    QQmlEngine engine;
    engine.rootContext()->setContextProperty("catalog", &model);
    QQmlComponent component(&engine);
    component.setData(R"(import QtQuick
        Item {
          width: 200; height: 200
          property bool attached: true
          property var firstRow: list.currentItem
          ListView {
            id: list; anchors.fill: parent; reuseItems: true
            model: parent.attached ? catalog : null
            delegate: Item {
              required property string entryId
              required property string title
              property string shown: title
              property string clicked: entryId
              width: 100; height: 40
            }
          }
        })",
                      QUrl());
    QScopedPointer<QObject> root(component.create());
    QVERIFY2(root, qPrintable(component.errorString()));
    QQuickWindow window;
    qobject_cast<QQuickItem *>(root.data())->setParentItem(window.contentItem());
    window.resize(200, 200);
    window.show();
    QTRY_VERIFY(root->property("firstRow").value<QObject *>());
    root->setProperty("attached", false);
    model.setVisibleIndicesPresorted({2});
    root->setProperty("attached", true);
    QTRY_VERIFY(root->property("firstRow").value<QObject *>());
    auto *row = root->property("firstRow").value<QObject *>();
    QCOMPARE(row->property("shown").toString(), QString("title2"));
    QCOMPARE(row->property("clicked").toString(), QString("id2"));
    model.setVisibleIndicesPresorted({0, 1, 2});
    QTRY_COMPARE(root->property("firstRow").value<QObject *>()->property("clicked").toString(),
                 QString("id0"));
    model.setVisibleIndicesPresorted({1, 0, 2});
    QTRY_COMPARE(root->property("firstRow").value<QObject *>()->property("clicked").toString(),
                 QString("id1"));
    entries[1].title = "updated";
    QVERIFY(model.notifyEntryChanged("id1"));
    QTRY_COMPARE(root->property("firstRow").value<QObject *>()->property("shown").toString(),
                 QString("updated"));
}
QTEST_MAIN(CatalogModelTest)
#include "test_catalog_model.moc"
