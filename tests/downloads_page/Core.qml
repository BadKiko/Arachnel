pragma Singleton
import QtQuick

QtObject {
    id: root

    property QtObject library: QtObject {
        signal libraryChanged()
        function gameInfo(id) { return ({ coverUrl: "" }) }
    }

    property QtObject jobs: QtObject {
        property var _groups: []
        property int count: 0
        property int activeCount: 0
        signal jobsChanged()

        function downloadGroups() {
            return _groups.map(g => Object.assign({}, g))
        }

        function setGroups(list, notifyJobs) {
            const next = (list || []).map(g => Object.assign({}, g))
            _groups = next
            let active = 0
            for (let i = 0; i < next.length; ++i) {
                const st = next[i].status ?? ""
                if (["starting", "checking", "metadata", "queued", "downloading", "seeding", "paused", "installing", "moving"].includes(st))
                    active++
            }
            count = next.length
            activeCount = active
            if (notifyJobs)
                jobsChanged()
        }

        // Updates groups and emits jobsChanged() without altering count, keeping onCountChanged() silent.
        function setGroupsKeepCount(list) {
            _groups = (list || []).map(g => Object.assign({}, g))
            jobsChanged()
        }

        function reset() {
            _groups = []
            count = 0
            activeCount = 0
        }
    }

    signal entryMetadataChanged(string entryId)
    signal catalogLoadingChanged()
    signal catalogCoverChanged(string entryId)

    function entryDetails(id) { return ({ coverUrl: "", sizeLabel: "" }) }
    function requestCatalogCover(id) {}
    function invalidateCatalogCover(id) {}
    function canRetryJobInstall(jobId) { return false }
    function canManualInstallJob(jobId) { return false }
    function toggleJobPause(jobId) {}
    function cancelJob(jobId) {}
    function retryJob(jobId) {}
    function retryInstall(jobId) {}
    function confirmManualInstall(jobId) {}
    function removeJob(jobId) {}
    function clearFinishedJobs() {}
}
