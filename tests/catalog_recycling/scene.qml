import QtQuick
import Arachnel.Core 1.0
import "components" as C

Item {
    id: root
    width: 750
    height: 900
    property alias bound: page.enabled
    property alias listMode: page.listViewMode
    property string openedId: ""
    function cardAt(i) {
        return views.activeView().itemAtIndex(i);
    }
    function flushView() {
        views.activeView().forceLayout();
    }
    QtObject {
        id: page
        property bool enabled: true
        property bool catalogModelReady: true
        property bool listViewMode: false
        property bool discoveryMode: false
        property real compactBarOpacity: 0
        property real introCollapseProgress: 0
        property int cardWidth: 120
        property int cardHeight: 145
        property int cellWidth: 125
        property int cellHeight: 150
        property int listRowHeight: 45
        property int peekLeftEdge: 0
        property var sortOptions: []
        function openGame(id) {
            root.openedId = id;
        }
        function openFilterSheet() {
        }
        function applySortMode(mode) {
        }
    }
    QtObject {
        id: prefs
        property int viewMode: 0
    }
    C.CatalogScrollViews {
        id: views
        anchors.fill: parent
        page: page
        prefs: prefs
        pageMargin: 0
    }
}
