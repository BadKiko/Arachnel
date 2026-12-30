pragma Singleton
import QtQuick

QtObject {
    id: root
    property var adult: ({})
    property var requests: []
    property var ids: ["safe", "late", "other", "spare", "adult"]
    property bool emptyShelves: false
    property bool unfilteredRandom: false
    property bool catalogLoading: false
    property QtObject settings: QtObject {
        property bool showAdultContent: false
        property var bookmarkedEntryIds: []
    }
    property QtObject shelf: QtObject {
        property int count: root.emptyShelves ? 0 : root.ids.length
        function entryInfo(i) { return { entryId: root.ids[i] } }
    }
    property QtObject catalogDiscovery: QtObject {
        property bool loading: false
        property var onFireShelf: root.shelf
        property var friendsShelf: root.shelf
        property var newShelf: root.shelf
        property var soloShelf: root.shelf
        property var onlineFixShelf: root.shelf
        signal shelvesChanged()
        function refresh() {}
    }
    signal entryMetadataChanged(string entryId)
    signal discoverEligibilityChanged()
    signal catalogHeroCoverChanged(string entryId)
    signal catalogCoverChanged(string entryId)
    signal trailerReady(string remoteUrl, string localUrl)
    signal trailerFailed(string remoteUrl)
    function isDiscoverEntryAllowed(id) {
        return ids.indexOf(id) >= 0 && (settings.showAdultContent || !adult[id])
    }
    function randomCatalogEntryIds(count, excluded) {
        return ids.filter(id => (unfilteredRandom || isDiscoverEntryAllowed(id))
                          && excluded.indexOf(id) < 0).slice(0, count)
    }
    function record(kind, id) { requests = requests.concat([kind + ":" + id]) }
    function enrichCatalogEntry(id) { record("metadata", id) }
    function requestCatalogCover(id) { record("cover", id) }
    function requestCatalogHeroCover(id) { record("hero", id) }
    function entryDetails(id) { return { title: id, trailerUrl: "synthetic:" + id, screenshotUrls: [] } }
    function catalogHeroCoverUrl(id) { return "" }
    function trailerPreviewUrl(url) { return url }
    function prefetchTrailer(url) { record("trailer", url.substring(10)) }
    function trailerSource(url) { record("trailerSource", url.substring(10)); return "" }
    function toggleBookmark(id) {}
}
