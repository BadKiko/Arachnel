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

    Timer {
        id: burstTimer
        interval: 25
        repeat: true
        property var progressSteps: [20, 40, 65, 85]
        property int stepIndex: 0
        onTriggered: {
            const p = progressSteps[Math.min(stepIndex, progressSteps.length - 1)]
            if (stepIndex < progressSteps.length - 1)
                stepIndex++
            Core.jobs.setGroupsKeepCount([testCase.makeJob("job-1", "downloading", p)])
        }
    }

    function makeJob(jobId, status, progress) {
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
            hasAddons: false,
            addons: []
        }
    }

    function init() {
        burstTimer.stop()
        burstTimer.stepIndex = 0
        Core.jobs.reset()
        page = null
        model = null
    }

    function cleanup() {
        burstTimer.stop()
        if (page) {
            page.destroy()
            page = null
        }
        model = null
        Core.jobs.reset()
    }

    function createPage() {
        page = createTemporaryObject(pageComponent, testCase)
        verify(page !== null)
        model = findChild(page, "downloadGroupsModel")
        verify(model !== null)
    }

    function test_initialActiveDownloadShownImmediately() {
        Core.jobs.setGroups([makeJob("job-1", "downloading", 15)], false)
        createPage()
        compare(page.downloadsEmpty, false)
        compare(model.count, 1)
        compare(model.get(0).group.status, "downloading")
        compare(model.get(0).group.progress, 15)
    }

    function test_continuousProgressDoesNotStarveUpdates() {
        createPage()
        compare(page.downloadsEmpty, true)
        compare(model.count, 0)

        Core.jobs.setGroupsKeepCount([makeJob("job-1", "downloading", 5)])
        burstTimer.stepIndex = 0
        burstTimer.start()

        tryVerify(() => !page.downloadsEmpty && model.count === 1 && model.get(0).group.progress >= 40, 2000)
        compare(burstTimer.running, true)
        burstTimer.stop()
    }

    function test_cancelledJobRemainsVisible() {
        Core.jobs.setGroups([makeJob("job-1", "downloading", 45)], false)
        createPage()
        compare(page.downloadsEmpty, false)

        Core.jobs.setGroups([makeJob("job-1", "cancelled", 45)], false)
        Core.jobs.countChanged()
        Core.jobs.jobsChanged()

        compare(page.downloadsEmpty, false)
        compare(model.count, 1)
        compare(model.get(0).group.status, "cancelled")
    }
}
