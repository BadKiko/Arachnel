import QtQuick
import QtQuick.Window
import QtTest
import Arachnel.Core 1.0
import "components" as C

TestCase {
    id: testCase
    name: "DownloadsPage"
    visible: true
    width: 1200
    height: 800
    when: windowShown

    Component {
        id: pageComponent
        C.DownloadsPage {
            width: 1180
            height: 760
        }
    }

    property var page: null
    property var model: null
    property var jobsList: null

    Timer {
        id: burstTimer
        interval: 25
        repeat: true
        property int currentProgress: 5
        onTriggered: {
            currentProgress = Math.min(99, currentProgress + 2)
            Core.jobs.setGroupsKeepCount([testCase.makeJob("job-1", "downloading", currentProgress, [])])
        }
    }

    function makeJob(jobId, status, progress, addons) {
        const list = addons || []
        return {
            jobId: jobId,
            entryId: "entry-1",
            title: "Test Game",
            kindLabel: "HTTP",
            status: status,
            statusLabel: status,
            progress: progress,
            bytesDownloaded: progress * 100,
            totalBytes: 10000,
            detail: "",
            coverUrl: "",
            httpDownload: true,
            pluginDownload: false,
            hasAddons: list.length > 0,
            addons: list
        }
    }

    function init() {
        burstTimer.stop()
        burstTimer.currentProgress = 5
        Core.jobs.reset()
        page = null
        model = null
        jobsList = null
    }

    function cleanup() {
        burstTimer.stop()
        if (page) {
            page.destroy()
            page = null
        }
        model = null
        jobsList = null
        Core.jobs.reset()
    }

    function createPage() {
        page = createTemporaryObject(pageComponent, testCase)
        verify(page !== null)
        model = findChild(page, "downloadGroupsModel")
        verify(model !== null)
        jobsList = findChild(page, "downloadJobsList")
        verify(jobsList !== null)
    }

    function firstCard() {
        const row = jobsList.itemAtIndex(0)
        return row ? findChild(row, "downloadJobGroupCard") : null
    }

    function test_initialActiveDownloadShownImmediately() {
        Core.jobs.setGroups([makeJob("job-1", "downloading", 15, [])], false)
        createPage()
        compare(page.downloadsEmpty, false)
        compare(model.count, 1)
        compare(page.groupItems.length, 1)
        compare(page.groupItems[0].status, "downloading")
        compare(page.groupItems[0].progress, 15)
        tryVerify(() => firstCard() !== null, 1000)
        compare(firstCard().group.status, "downloading")
        compare(firstCard().group.progress, 15)
    }

    function test_continuousProgressDoesNotStarveUpdates() {
        createPage()
        compare(page.downloadsEmpty, true)
        compare(model.count, 0)

        Core.jobs.setGroupsKeepCount([makeJob("job-1", "downloading", 5, [])])
        burstTimer.currentProgress = 5
        burstTimer.start()

        tryVerify(() => !page.downloadsEmpty && model.count === 1 && firstCard() !== null, 2000)
        const cardBefore = firstCard()
        const initialProgress = cardBefore.group.progress
        verify(initialProgress >= 5)

        // Keep firing 25 ms progress bursts to verify in-place updates reuse the same card.
        tryVerify(() => cardBefore.group.progress >= initialProgress + 10, 2000)
        compare(firstCard(), cardBefore)
        compare(burstTimer.running, true)
        burstTimer.stop()
    }

    function test_cancelledJobRemainsVisible() {
        const addon = makeJob("addon-1", "downloading", 30, [])
        Core.jobs.setGroups([makeJob("job-1", "downloading", 45, [addon])], false)
        createPage()
        compare(page.downloadsEmpty, false)
        tryVerify(() => firstCard() !== null, 1000)
        const cardBefore = firstCard()
        compare(cardBefore.hasAddons, true)
        compare(cardBefore.addons.length, 1)

        Core.jobs.setGroups([makeJob("job-1", "cancelled", 45, [addon])], false)
        Core.jobs.countChanged()
        Core.jobs.jobsChanged()

        compare(page.downloadsEmpty, false)
        compare(model.count, 1)
        compare(firstCard(), cardBefore)
        compare(cardBefore.group.status, "cancelled")
        compare(cardBefore.hasAddons, true)
        compare(cardBefore.addons.length, 1)
    }
}
