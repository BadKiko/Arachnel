import QtQuick
import QtQuick.Layouts

import Arachnel.Core 1.0
import Qcm.Material as MD

Item {
    id: root

    required property string gameId
    required property string title
    required property string coverUrl
    required property string sourceName
    required property string version
    required property string installKindLabel
    // Model role: updates through dataChanged, no Core call per card.
    required property string installPath
    required property bool hasUpdate
    property int componentCount: 0
    property int installedComponentCount: 0

    // Only human versions ("1.4.2") are worth showing; store build ids ("14892031") are noise.
    readonly property bool readableVersion: /^\d{1,3}(\.\d+){1,3}[A-Za-z0-9]{0,4}$/.test(root.version)

    // "Steam · v1.4" - the version is dropped when it is missing or just a build id.
    readonly property string metaText: {
        const src = root.sourceName.length ? root.sourceName.charAt(0).toUpperCase() + root.sourceName.slice(1) : ""
        return root.readableVersion ? src + " · v" + root.version : src
    }

    readonly property bool hasAddons: componentCount > 0
    readonly property string addonLabel: {
        if (!hasAddons)
            return ""
        if (installedComponentCount >= componentCount)
            return qsTr("%n add-ons", "", componentCount)
        if (installedComponentCount > 0)
            return qsTr("%1/%2 add-ons").arg(installedComponentCount).arg(componentCount)
        return qsTr("%n add-ons", "", componentCount)
    }

    // Re-assigned only when this game's own job changed, so a progress tick of another
    // download doesn't re-evaluate every binding below on every card.
    property var activeJob: ({})
    property string jobKey: ""

    function refreshJob() {
        const job = Core.jobs.jobForEntry(root.gameId)
        const key = (job.jobId ?? "") + "|" + (job.status ?? "") + "|" + (job.progress ?? "")
                    + "|" + (job.detail ?? "") + "|" + (job.inProgress ? 1 : 0)
        if (key === root.jobKey)
            return
        root.jobKey = key
        root.activeJob = job
    }

    Component.onCompleted: {
        refreshJob()
        // Games found on disk have no cover yet: ask the catalog for one (it is saved into the
        // library once it lands).
        if (!root.coverUrl.startsWith("file:"))
            Core.requestCatalogCover(root.gameId)
    }
    onGameIdChanged: refreshJob()

    readonly property bool hasInstallFolder: root.installPath.length > 0
    readonly property bool showJobStatus: !root.hasInstallFolder
        && !Core.isEntryPlayable(root.gameId)
        && !!(activeJob.jobId)
        && (activeJob.inProgress
            || activeJob.status === "installing"
            || activeJob.status === "completed")
    readonly property real posterFillProgress: {
        if (!showJobStatus)
            return -1
        if (activeJob.inProgress || activeJob.status === "installing")
            return activeJob.progress
        return 100
    }
    readonly property string statusLine: {
        if (!showJobStatus)
            return root.metaText
        if (activeJob.status === "installing") {
            if (activeJob.detail && activeJob.detail.length)
                return activeJob.detail
            return qsTr("Installing %1%").arg(activeJob.progress)
        }
        if (activeJob.status === "completed" && !activeJob.inProgress)
            return qsTr("Installing…")
        if (activeJob.status === "paused")
            return qsTr("Paused · %1%").arg(activeJob.progress)
        return qsTr("Downloading %1%").arg(activeJob.progress)
    }
    readonly property string statusIcon: {
        if (!showJobStatus)
            return ""
        if (activeJob.status === "installing")
            return MD.Token.icon.install_desktop
        if (activeJob.status === "paused")
            return MD.Token.icon.play_arrow
        return MD.Token.icon.pause
    }

    readonly property bool isRunning: Core.gameRunning && Core.runningGameId === root.gameId

    signal openDetails(string gameId)
    signal requestUpdate(string gameId)

    Connections {
        target: Core.jobs
        function onJobsChanged() { root.refreshJob() }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.rightMargin: MD.Token.spacing.small
        spacing: MD.Token.spacing.small

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            GamePoster {
                anchors.fill: parent
                source: root.coverUrl
                seed: root.title
                fallbackText: root.title.charAt(0)
                cornerRadius: MD.Token.shape.corner.extra_large
                fillProgress: root.posterFillProgress
                onClicked: root.openDetails(root.gameId)
            }

            MD.AssistChip {
                anchors.top: parent.top
                anchors.right: parent.right
                anchors.margins: MD.Token.spacing.small
                visible: root.isRunning
                text: Core.gameUntracked ? qsTr("Game status unknown") : qsTr("Playing")
                elevated: true
                enabled: false
            }

            MD.AssistChip {
                anchors.bottom: parent.bottom
                anchors.horizontalCenter: parent.horizontalCenter
                anchors.margins: MD.Token.spacing.medium
                visible: root.hasUpdate
                enabled: !(activeJob.inProgress)
                text: qsTr("Update")
                icon.name: MD.Token.icon.update
                elevated: true
                mdState.backgroundColor: MD.Token.color.tertiary_container
                mdState.textColor: MD.Token.color.on_tertiary_container
                mdState.iconColor: MD.Token.color.on_tertiary_container
                mdState.outlineColor: MD.Token.color.tertiary_container
                onClicked: root.requestUpdate(root.gameId)
            }

            MD.AssistChip {
                anchors.bottom: parent.bottom
                anchors.right: parent.right
                anchors.margins: MD.Token.spacing.small
                visible: root.hasAddons
                text: root.addonLabel
                elevated: true
                enabled: false
            }
        }

        MD.Label {
            Layout.fillWidth: true
            text: root.title
            typescale: MD.Token.typescale.title_small
            elide: Text.ElideRight
            maximumLineCount: 1
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: MD.Token.spacing.extra_small
            visible: root.showJobStatus || root.isRunning

            MD.Icon {
                visible: root.showJobStatus || root.isRunning
                name: root.isRunning
                      ? MD.Token.icon.sports_esports
                      : root.statusIcon
                size: 14
                color: root.isRunning
                       ? MD.Token.color.primary
                       : MD.Token.color.on_surface_variant
            }

            MD.Label {
                Layout.fillWidth: true
                text: root.isRunning ? (Core.gameUntracked ? qsTr("Game status unknown") : qsTr("Running")) : root.statusLine
                color: root.isRunning ? MD.Token.color.primary : MD.Token.color.on_surface_variant
                typescale: MD.Token.typescale.label_medium
                elide: Text.ElideRight
            }
        }

        MD.Label {
            Layout.fillWidth: true
            visible: !root.showJobStatus && !root.isRunning
            text: root.metaText
            color: MD.Token.color.on_surface_variant
            typescale: MD.Token.typescale.label_medium
            elide: Text.ElideRight
        }
    }
}
