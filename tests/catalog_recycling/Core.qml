pragma Singleton
import QtQuick

QtObject {
    property var catalog: catalogModel
    property var activeCatalogSourceIds: ["synthetic"]
    property int catalogActiveFilterCount: 0
    property bool catalogLoading: false
    property bool catalogPartial: false
    signal entryMetadataChanged(string entryId)
    function requestCatalogCover(id) {
    }
    function cancelCatalogCover(id) {
    }
    function invalidateCatalogCover(id) {
    }
    function enrichCatalogEntry(id) {
    }
    function refreshSelectedCatalogs() {
    }
}
