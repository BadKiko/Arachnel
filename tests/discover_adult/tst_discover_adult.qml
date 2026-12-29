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
    Component {
        id: feedComponent
        C.DiscoverFeed {
            page: testPage
            width: 1180
            height: 700
            Component.onDestruction: testCase.destroyedFeeds++
        }
    }
    Timer {
        id: tickProbe
        interval: 0
        property int ticks: 0
        onTriggered: ticks++
    }
    property int destroyedFeeds: 0
    property var feed
    property var model
    property var view

    function init() {
        failOnWarning(/.*DiscoverFeed\.qml:[0-9]+:.*/)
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
        wait(100)
    }
    function cleanup() {
        if (feed) {
            feed.destroy()
            feed = null
        }
        afterTimers()
    }
    function afterTimers() {
        // QML Timer is animation-clock driven: two observed ticks drain work scheduled
        // for the next frame as well as work scheduled by that frame.
        for (let i = 0; i < 2; ++i) {
            const next = tickProbe.ticks + 1
            tickProbe.restart()
            tryCompare(tickProbe, "ticks", next)
        }
    }
    function contains(id) {
        for (let i = 0; i < model.count; ++i)
            if (model.get(i).entryId === id) return true
        return false
    }
    function requestsFor(id) {
        return Core.requests.filter(x => x.endsWith(":" + id)).length
    }
    function test_deferredRowCoversAndLifetime() {
        // These requests come from the actual up-next delegates, not feed.warm().
        tryVerify(() => findChild(feed, "discoverNextRow_spare") !== null)
        const lateRow = findChild(feed, "discoverNextRow_late")
        const otherRow = findChild(feed, "discoverNextRow_other")
        const spareRow = findChild(feed, "discoverNextRow_spare")
        verify(lateRow !== null && otherRow !== null && spareRow !== null)
        Core.requests = []
        lateRow.askCover()
        otherRow.askCover()
        tryVerify(() => Core.requests.indexOf("cover:late") >= 0
                      && Core.requests.indexOf("cover:other") >= 0)
        compare(Core.requests.indexOf("metadata:late"), -1)
        compare(Core.requests.indexOf("metadata:other"), -1)

        Core.requests = []
        spareRow.askCover()
        lateRow.askCover()
        Core.adult = { adult: true, spare: true }
        tryVerify(() => Core.requests.indexOf("cover:late") >= 0)
        afterTimers()
        compare(requestsFor("spare"), 0)

        Core.adult = { adult: true }
        Core.requests = []
        spareRow.askCover()
        lateRow.askCover()
        for (let i = 0; i < model.count; ++i) {
            if (model.get(i).entryId === "spare") {
                model.remove(i)
                break
            }
        }
        tryVerify(() => Core.requests.indexOf("cover:late") >= 0)
        afterTimers()
        compare(requestsFor("spare"), 0)

        // The root-owned warm timer must also stop if the feed disappears.
        Core.adult = { adult: true, late: true }
        Core.entryMetadataChanged("late")
        const expectedDestroyed = destroyedFeeds + 1
        feed.destroy()
        feed = null
        tryCompare(testCase, "destroyedFeeds", expectedDestroyed)
        const requestsAfterDestruction = Core.requests.length
        afterTimers()
        compare(Core.requests.length, requestsAfterDestruction)
    }
    function test_knownHiddenAndDeferredCover() {
        verify(!contains("adult"))
        feed.warm(0)
        afterTimers()
        compare(requestsFor("adult"), 0)
        verify(requestsFor("safe") > 0)
        Core.settings.showAdultContent = true
        feed.rebuild()
        verify(contains("adult"))
        tryVerify(() => findChild(feed, "discoverNextRow_adult") !== null)
        afterTimers()
        Core.requests = []
        // Schedule both rows before the preference changes.
        findChild(feed, "discoverNextRow_adult").askCover()
        findChild(feed, "discoverNextRow_late").askCover()
        Core.settings.showAdultContent = false
        tryVerify(() => Core.requests.indexOf("cover:late") >= 0)
        afterTimers()
        verify(!contains("adult"))
        feed.warm(0)
        afterTimers()
        compare(requestsFor("adult"), 0)
    }
    function test_lateClassificationWithoutShelves() {
        verify(contains("late"))
        view.currentIndex = 1
        tryVerify(() => findChild(feed, "discoverNextRow_spare") !== null)
        afterTimers()
        Core.requests = []
        findChild(feed, "discoverNextRow_spare").askCover()
        Core.adult = { adult: true, late: true, spare: true }
        Core.entryMetadataChanged("late")
        afterTimers()
        verify(!contains("late"))
        feed.warm(0)
        afterTimers()
        compare(requestsFor("late"), 0)
        compare(requestsFor("spare"), 0)
        verify(!contains("adult"))
        Core.settings.showAdultContent = true
        feed.rebuild()
        verify(contains("late"))
        verify(contains("adult"))
    }
    function test_unfilteredTopUpAndLatePreference() {
        const expectedDestroyed = destroyedFeeds + 1
        feed.destroy()
        feed = null
        tryCompare(testCase, "destroyedFeeds", expectedDestroyed)
        afterTimers()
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
        afterTimers()
        verify(!contains("adult"))
        // Force topUp to receive the forbidden ID even though the shelf is empty.
        feed.topUp(20)
        feed.warm(0)
        afterTimers()
        verify(!contains("adult"))
        compare(requestsFor("adult"), 0)
        verify(contains("safe"))
    }
    function test_listClassificationKeepsCurrent() {
        view.currentIndex = 1
        compare(model.get(view.currentIndex).entryId, "late")
        Core.adult = { safe: true, adult: true }
        Core.discoverEligibilityChanged()
        afterTimers()
        verify(!contains("safe"))
        compare(model.get(view.currentIndex).entryId, "late")
    }
}
