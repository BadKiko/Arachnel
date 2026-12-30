import QtQuick
import QtQuick.Layouts
import QtQuick.Controls

import Arachnel.Core 1.0
import Qcm.Material as MD

Item {
    id: root

    readonly property int pageMargin: Appearance.pageMargin
    property var expandedGroups: ({})
    // Keep full group maps outside ListModel so nested objects/addons stay plain JS values.
    property var groupItems: []
    readonly property bool downloadsEmpty: groupsModel.count === 0

    ListModel {
        id: groupsModel
        objectName: "downloadGroupsModel"
    }

    function refreshGroupsNow() {
        refreshDebounce.stop()
        root.applyGroups(Core.jobs.downloadGroups())
    }

    function refreshGroups() {
        // Throttle instead of debounce so continuous download progress cannot starve UI updates.
        if (!refreshDebounce.running)
            refreshDebounce.start()
    }

    function applyGroups(nextGroups) {
        const next = nextGroups || []
        const list = jobsList

        let structural = groupsModel.count !== next.length
        if (!structural) {
            for (let i = 0; i < next.length; ++i) {
                if ((groupsModel.get(i).jobId ?? "") !== (next[i].jobId ?? "")) {
                    structural = true
                    break
                }
            }
        }

        if (structural) {
            const restore = list.visible && list.count > 0
                    && !list.moving && !list.flicking && !list.dragging
            const y = restore ? list.contentY : 0
            groupsModel.clear()
            root.groupItems = next
            for (let i = 0; i < next.length; ++i)
                groupsModel.append({ jobId: next[i].jobId ?? "" })
            if (!restore)
                return
            function restoreY() {
                if (!list || list.moving || list.flicking || list.dragging)
                    return
                const maxY = Math.max(0, list.contentHeight - list.height)
                list.contentY = Math.min(Math.max(0, y), maxY)
            }
            Qt.callLater(function () {
                restoreY()
                Qt.callLater(restoreY)
            })
            return
        }

        // Same job rows - update in place so progress bars don't remount / re-animate.
        root.groupItems = next
    }

    Timer {
        id: refreshDebounce
        interval: 120
        onTriggered: root.applyGroups(Core.jobs.downloadGroups())
    }

    function isGroupExpanded(entryId) {
        return !!(entryId && expandedGroups[entryId])
    }

    function setGroupExpanded(entryId, value) {
        if (!entryId)
            return
        const next = Object.assign({}, expandedGroups)
        if (value)
            next[entryId] = true
        else
            delete next[entryId]
        expandedGroups = next
    }

    function countFinished() {
        return Core.jobs.count - Core.jobs.activeCount
    }

    Connections {
        target: Core.jobs
        function onJobsChanged() { root.refreshGroups() }
        function onCountChanged() { root.refreshGroupsNow() }
    }

    Component.onCompleted: refreshGroupsNow()

    signal openGame(string gameId)
    signal openCatalog()

    EmptyState {
        pageTitle: qsTr("Downloads")
        shown: root.downloadsEmpty
        title: qsTr("No downloads")
        iconName: MD.Token.icon.download
        shapeKind: "sunny"
        message: Messages.downloadsEmptyHint
        actionText: qsTr("Open catalog")
        onActionTriggered: root.openCatalog()
    }

    // Downloads list
    ColumnLayout {
        anchors.fill: parent
        spacing: MD.Token.spacing.medium
        opacity: !root.downloadsEmpty ? 1 : 0
        visible: opacity > 0
        Behavior on opacity {
            NumberAnimation {
                duration: AppMotion.short
                easing: AppMotion.standard
            }
        }
        PageHeader {
            title: qsTr("Downloads")
            subtitle: {
                const active = Core.jobs.activeCount
                const finished = root.countFinished()
                if (active > 0 && finished > 0)
                    return qsTr("%1 active · %2 finished").arg(active).arg(finished)
                if (active > 0)
                    return qsTr("%1 active · will resume after restart").arg(active)
                if (finished > 0)
                    return qsTr("%1 finished").arg(finished)
                return qsTr("No downloads yet")
            }

            MD.Button {
                visible: root.countFinished() > 0
                text: qsTr("Clear finished")
                icon.name: MD.Token.icon.delete_sweep
                mdState.type: MD.Enum.BtText
                onClicked: Core.clearFinishedJobs()
            }
        }

        ListView {
            id: jobsList
            objectName: "downloadJobsList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: pageMargin
            Layout.rightMargin: pageMargin
            Layout.bottomMargin: pageMargin
            clip: true
            spacing: MD.Token.spacing.medium
            boundsBehavior: Flickable.StopAtBounds
            reuseItems: true
            cacheBuffer: height * 2
            model: groupsModel
            populate: StaggerEnterTransition {}
            add: StaggerEnterTransition { staggered: false }

            ScrollBar.vertical: MD.ScrollBar {
                policy: ScrollBar.AsNeeded
            }

            delegate: Item {
                id: rowRoot
                width: jobsList.width
                height: Math.ceil(card.implicitHeight)
                required property int index
                required property string jobId
                readonly property var group: (index >= 0 && index < root.groupItems.length)
                                             ? root.groupItems[index] : ({})

                DownloadJobGroupCard {
                    id: card
                    objectName: "downloadJobGroupCard"
                    width: parent.width
                    group: rowRoot.group
                    expanded: root.isGroupExpanded(rowRoot.group.entryId ?? "")
                    onExpansionToggled: function (value) {
                        root.setGroupExpanded(rowRoot.group.entryId ?? "", value)
                    }
                    onOpenDetails: function (entryId) { root.openGame(entryId) }
                }
            }
        }
    }
}
