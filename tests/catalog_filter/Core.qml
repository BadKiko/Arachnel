pragma Singleton
import QtQuick

QtObject {
    property int catalogSizeFilter: 0
    property int catalogRecencyFilter: 0
    property bool catalogHasAddonsFilter: false
    property string catalogGenreFilter: ""
    property int catalogPlayModeFilter: 0
    property var hiddenCatalogSourceIds: []
    property var availableCatalogGenres: []
    property ListModel sources: ListModel {
        property int enabledCount: 1
        ListElement {
            pluginId: "synthetic"
            name: "Terra 021"
            sourceEnabled: true
        }
    }
    property QtObject settings: QtObject {
        property bool showAdultContent: false
    }
    property QtObject catalog: QtObject {
        property int sortMode: 0
    }
    signal catalogCountsChanged
    function setHiddenCatalogSourceIds(ids) {
        hiddenCatalogSourceIds = ids;
    }
    function applyCatalogPresentation() {
    }
    function catalogGenreLabel(key) {
        return key;
    }
    function catalogEntryCount(id) {
        return 12;
    }
}
