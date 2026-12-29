import QtQuick
import QtQuick.Window
import QtTest
import Arachnel.Core 1.0
import "components" as C

TestCase {
    id: testCase
    name: "DiscoverAdult"
    visible: true
    width: 1200
    height: 800
    when: windowShown

    QtObject { id: testPage; function openFullCatalog(query) {} }
    Component { id: feedComponent; C.DiscoverFeed { page: testPage; width: 1100; height: 700 } }
    property var feed
    property var model
    property var view

    function init() {
        Core.emptyShelves = false
        Core.unfilteredRandom = false
        Core.adult = { adult: true }
        Core.settings.showAdultContent = false
        Core.requests = []
        feed = createTemporaryObject(feedComponent, testCase)
        verify(feed !== null)
        model = findChild(feed, "discoverFeedModel")
        view = findChild(feed, "discoverFeedView")
        verify(model !== null && view !== null)
        feed.rebuild()
        wait(0)
    }
    function contains(id) {
        for (let i = 0; i < model.count; ++i)
            if (model.get(i).entryId === id) return true
        return false
    }
    function requestsFor(id) {
        return Core.requests.filter(x => x.endsWith(":" + id)).length
    }
    function test_knownHiddenAndDeferredCover() {
        verify(!contains("adult"))
        feed.warm(0)
        wait(0)
        compare(requestsFor("adult"), 0)
        verify(requestsFor("safe") > 0)
        Core.settings.showAdultContent = true
        feed.rebuild()
        verify(contains("adult"))
        Core.requests = []
        // Up-next cover callbacks can already be queued when the setting changes.
        Core.settings.showAdultContent = false
        wait(0)
        verify(!contains("adult"))
        feed.warm(0)
        wait(0)
        compare(requestsFor("adult"), 0)
    }
    function test_lateClassificationWithoutShelves() {
        verify(contains("late"))
        view.currentIndex = 1
        Core.requests = []
        Core.adult = { adult: true, late: true }
        Core.entryMetadataChanged("late")
        wait(0)
        verify(!contains("late"))
        feed.warm(0)
        wait(0)
        compare(requestsFor("late"), 0)
        verify(!contains("adult"))
        Core.settings.showAdultContent = true
        feed.rebuild()
        verify(contains("late"))
        verify(contains("adult"))
    }
    function test_unfilteredTopUpAndLatePreference() {
        feed.destroy()
        wait(0)
        Core.emptyShelves = true
        Core.unfilteredRandom = true
        Core.settings.showAdultContent = true
        Core.requests = []
        feed = createTemporaryObject(feedComponent, testCase)
        verify(feed !== null)
        model = findChild(feed, "discoverFeedModel")
        view = findChild(feed, "discoverFeedView")
        tryVerify(() => contains("adult"))
        Core.requests = []
        Core.settings.showAdultContent = false
        wait(0)
        verify(!contains("adult"))
        // Force topUp to receive the forbidden ID even though the shelf is empty.
        feed.topUp(20)
        feed.warm(0)
        wait(0)
        verify(!contains("adult"))
        compare(requestsFor("adult"), 0)
        verify(contains("safe"))
    }
    function test_listClassificationKeepsCurrent() {
        view.currentIndex = 1
        compare(model.get(view.currentIndex).entryId, "late")
        Core.adult = { safe: true, adult: true }
        Core.discoverEligibilityChanged()
        wait(0)
        verify(!contains("safe"))
        compare(model.get(view.currentIndex).entryId, "late")
    }
}
