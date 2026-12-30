import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
import QtMultimedia

import Arachnel.Core 1.0
import Qcm.Material as MD

Item {
    id: root

    required property var screenshotUrls
    required property string trailerUrl
    property real mediaCornerRadius: MD.Token.shape.corner.large

    // Fetch the clip while the page is being read: the player then starts from a local file.
    onTrailerUrlChanged: {
        if (root.trailerUrl.length)
            Core.prefetchTrailer(root.trailerUrl)
    }
    Component.onCompleted: {
        if (root.trailerUrl.length)
            Core.prefetchTrailer(root.trailerUrl)
    }

    function openScreenshotPreview(index) {
        if (!root.screenshotUrls || !root.screenshotUrls.length)
            return
        screenshotPreview.currentIndex = Math.max(0, Math.min(index, root.screenshotUrls.length - 1))
        screenshotPreview.open()
    }

    function openTrailerPreview() {
        if (root.trailerUrl.length)
            trailerPreview.open()
    }

    // The player only opens the downloaded trailer; until then the dialog shows the progress.
    property string trailerLocal: ""
    property real trailerProgress: 0
    property bool trailerFailed: false

    function resolveTrailer() {
        root.trailerFailed = false
        root.trailerProgress = 0
        // Cleared first, so the player sees a new clip even when the path comes back unchanged.
        root.trailerLocal = ""
        const local = Core.trailerSource(root.trailerUrl)
        root.trailerLocal = local.startsWith("file:") ? local : ""
        if (!root.trailerLocal.length)
            Core.prefetchTrailer(root.trailerUrl)
    }

    // A file the player rejected is downloaded again.
    function retryTrailer(playbackFailed) {
        if (playbackFailed)
            Core.discardTrailer(root.trailerUrl)
        root.resolveTrailer()
    }

    Connections {
        target: Core
        function onTrailerReady(remoteUrl, localUrl) {
            if (remoteUrl === root.trailerUrl)
                root.trailerLocal = localUrl
        }
        function onTrailerProgress(remoteUrl, fraction) {
            if (remoteUrl === root.trailerUrl)
                root.trailerProgress = fraction
        }
        function onTrailerFailed(remoteUrl) {
            if (remoteUrl === root.trailerUrl)
                root.trailerFailed = true
        }
    }

    function formatTime(ms) {
        const total = Math.max(0, Math.floor((ms || 0) / 1000))
        const m = Math.floor(total / 60)
        const s = total % 60
        return m + ":" + (s < 10 ? "0" : "") + s
    }

    function seekTrailerBy(deltaMs) {
        const player = trailerPlayerLoader.item?.player
        if (!player || !player.seekable)
            return
        player.seekTo(Math.max(0, Math.min(player.duration, player.position + deltaMs)))
    }

    function toggleTrailerMute() {
        Appearance.setTrailerMuted(!Appearance.trailerMuted)
    }

    function toggleTrailerPlayback() {
        const player = trailerPlayerLoader.item?.player
        if (!player)
            return
        if (player.playbackState === MediaPlayer.PlayingState)
            player.pause()
        else
            player.resume()
    }

    Popup {
        id: trailerPreview

        parent: Overlay.overlay
        modal: true
        padding: 0
        anchors.centerIn: parent
        width: parent ? parent.width : 960
        height: parent ? parent.height : 640
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        focus: true

        readonly property var dialogPlayer: trailerPlayerLoader.item?.player

        onOpened: {
            root.resolveTrailer()
            trailerPlayerLoader.active = true
        }
        onClosed: {
            const player = trailerPlayerLoader.item?.player
            if (player && player.playbackState !== MediaPlayer.StoppedState)
                player.stop()
            trailerPlayerLoader.active = false
        }

        background: Rectangle {
            color: Qt.rgba(0, 0, 0, 0.88)
        }

        contentItem: ColumnLayout {
            spacing: 0
            // Keys can't be attached to a Popup, so the content item takes the focus.
            focus: true

            Keys.onSpacePressed: root.toggleTrailerPlayback()
            Keys.onLeftPressed: root.seekTrailerBy(-5000)
            Keys.onRightPressed: root.seekTrailerBy(5000)
            Keys.onPressed: function (event) {
                if (event.key === Qt.Key_M) {
                    root.toggleTrailerMute()
                    event.accepted = true
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: MD.Token.spacing.large
                Layout.rightMargin: MD.Token.spacing.large
                Layout.topMargin: MD.Token.spacing.medium
                Layout.bottomMargin: MD.Token.spacing.small

                MD.Label {
                    Layout.fillWidth: true
                    text: qsTr("Gameplay video")
                    typescale: MD.Token.typescale.title_medium
                    color: Qt.rgba(1, 1, 1, 0.92)
                }

                MD.IconButton {
                    mdState.type: MD.Enum.IBtStandard
                    icon.name: MD.Token.icon.close
                    onClicked: trailerPreview.close()
                }
            }

            Item {
                id: videoFrame
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 280
                Layout.leftMargin: MD.Token.spacing.large
                Layout.rightMargin: MD.Token.spacing.large
                Layout.topMargin: MD.Token.spacing.small
                Layout.bottomMargin: MD.Token.spacing.small

                // The box takes the video's shape, so the rounded corners are on the picture itself
                // and not on the letterbox around it.
                readonly property rect sourceRect: trailerPlayerLoader.item
                                                   ? trailerPlayerLoader.item.videoOut.sourceRect
                                                   : Qt.rect(0, 0, 16, 9)
                readonly property real aspect: sourceRect.width > 0 && sourceRect.height > 0
                                               ? sourceRect.width / sourceRect.height : 16 / 9

                Item {
                    id: videoBox
                    anchors.centerIn: parent
                    width: Math.min(parent.width, parent.height * videoFrame.aspect)
                    height: width / videoFrame.aspect

                    layer.enabled: true
                    layer.effect: MD.RoundClip {
                        corners: MD.Util.corners(root.mediaCornerRadius)
                        size: Qt.vector2d(videoBox.width, videoBox.height)
                    }

                    Rectangle {
                        anchors.fill: parent
                        color: Qt.rgba(1, 1, 1, 0.06)
                    }

                Loader {
                    id: trailerPlayerLoader
                    anchors.fill: parent
                    active: false

                    sourceComponent: Component {
                        Item {
                            id: trailerPlayerRoot
                            anchors.fill: parent

                            property alias player: trailerDialogPlayer
                            property alias audio: trailerDialogAudio
                            property alias videoOut: trailerVideoOutput

                            VideoOutput {
                                id: trailerVideoOutput
                                anchors.fill: parent
                                fillMode: VideoOutput.PreserveAspectFit
                            }

                            TrailerPlayer {
                                id: trailerDialogPlayer
                                videoOutput: trailerVideoOutput
                                audioOutput: trailerDialogAudio
                                clip: root.trailerLocal

                                onGaveUp: (reason) => console.warn("Trailer playback failed:", reason,
                                                                   "url:", root.trailerUrl)
                            }

                            AudioOutput {
                                id: trailerDialogAudio
                                volume: 0.85
                                muted: Appearance.trailerMuted
                            }

                            Rectangle {
                                anchors.fill: parent
                                color: MD.Token.color.on_surface
                                opacity: trailerDialogHover.hovered ? 0.08 : 0
                                Behavior on opacity {
                                    NumberAnimation { duration: AppMotion.quick }
                                }
                            }

                            HoverHandler { id: trailerDialogHover }

                            MouseArea {
                                anchors.fill: parent
                                cursorShape: Qt.PointingHandCursor
                                onClicked: root.toggleTrailerPlayback()
                            }

                            readonly property bool failed: root.trailerFailed || trailerDialogPlayer.failed
                            readonly property bool loading: !failed && !trailerDialogPlayer.restarting
                                && (!root.trailerLocal.length
                                    || trailerDialogPlayer.mediaStatus === MediaPlayer.LoadingMedia
                                    || trailerDialogPlayer.mediaStatus === MediaPlayer.BufferingMedia
                                    || trailerDialogPlayer.mediaStatus === MediaPlayer.StalledMedia)

                            MD.IconButton {
                                anchors.centerIn: parent
                                visible: !trailerPlayerRoot.loading && !trailerPlayerRoot.failed
                                         && !trailerDialogPlayer.running
                                mdState.type: MD.Enum.IBtFilled
                                icon.name: MD.Token.icon.play_arrow
                                onClicked: root.toggleTrailerPlayback()
                            }

                            ColumnLayout {
                                anchors.centerIn: parent
                                spacing: MD.Token.spacing.small
                                visible: trailerPlayerRoot.loading

                                MD.BusyIndicator {
                                    Layout.alignment: Qt.AlignHCenter
                                    visible: trailerPlayerRoot.loading
                                    running: visible
                                    indicatorSize: 48
                                }
                                MD.Label {
                                    Layout.alignment: Qt.AlignHCenter
                                    visible: root.trailerProgress > 0 && !root.trailerLocal.length
                                    text: Math.round(root.trailerProgress * 100) + "%"
                                    typescale: MD.Token.typescale.label_large
                                    color: Qt.rgba(1, 1, 1, 0.8)
                                }
                            }

                            ColumnLayout {
                                anchors.centerIn: parent
                                spacing: MD.Token.spacing.medium
                                visible: trailerPlayerRoot.failed

                                MD.Icon {
                                    Layout.alignment: Qt.AlignHCenter
                                    name: MD.Token.icon.videocam_off
                                    size: 40
                                    color: Qt.rgba(1, 1, 1, 0.7)
                                }
                                MD.Label {
                                    Layout.alignment: Qt.AlignHCenter
                                    text: qsTr("Couldn't load the video")
                                    typescale: MD.Token.typescale.title_medium
                                    color: Qt.rgba(1, 1, 1, 0.85)
                                }
                                MD.Button {
                                    Layout.alignment: Qt.AlignHCenter
                                    mdState.type: MD.Enum.BtFilledTonal
                                    text: qsTr("Try again")
                                    icon.name: MD.Token.icon.refresh
                                    onClicked: root.retryTrailer(trailerDialogPlayer.failed)
                                }
                            }

                            Component.onDestruction: {
                                if (trailerDialogPlayer.playbackState !== MediaPlayer.StoppedState)
                                    trailerDialogPlayer.stop()
                            }
                        }
                    }
                }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: MD.Token.spacing.large
                Layout.rightMargin: MD.Token.spacing.large
                spacing: MD.Token.spacing.small

                MD.Label {
                    Layout.preferredWidth: 44
                    horizontalAlignment: Text.AlignRight
                    text: root.formatTime(trailerPreview.dialogPlayer ? trailerPreview.dialogPlayer.position : 0)
                    color: Qt.rgba(1, 1, 1, 0.8)
                    typescale: MD.Token.typescale.label_medium
                }

                MD.Slider {
                    id: seekSlider
                    Layout.fillWidth: true
                    // Its value is in milliseconds; the time is already shown on both sides.
                    labelBehavior: MD.Enum.SliderLabelGone
                    focusPolicy: Qt.NoFocus
                    from: 0
                    to: Math.max(1, trailerPreview.dialogPlayer ? trailerPreview.dialogPlayer.clipDuration : 1)
                    enabled: !!trailerPreview.dialogPlayer
                             && (trailerPreview.dialogPlayer.seekable || trailerPreview.dialogPlayer.restarting)
                    onMoved: {
                        if (trailerPreview.dialogPlayer)
                            trailerPreview.dialogPlayer.seekTo(value)
                    }

                    // A plain binding would be dropped on the first drag.
                    Binding {
                        target: seekSlider
                        property: "value"
                        value: trailerPreview.dialogPlayer ? trailerPreview.dialogPlayer.position : 0
                        when: !seekSlider.pressed
                    }
                }

                MD.Label {
                    Layout.preferredWidth: 44
                    text: root.formatTime(trailerPreview.dialogPlayer ? trailerPreview.dialogPlayer.clipDuration : 0)
                    color: Qt.rgba(1, 1, 1, 0.8)
                    typescale: MD.Token.typescale.label_medium
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: MD.Token.spacing.large
                Layout.rightMargin: MD.Token.spacing.large
                Layout.bottomMargin: MD.Token.spacing.large
                spacing: MD.Token.spacing.small

                MD.Button {
                    mdState.type: MD.Enum.BtText
                    text: qsTr("Close")
                    onClicked: trailerPreview.close()
                }

                MD.IconButton {
                    mdState.type: MD.Enum.IBtStandard
                    icon.name: trailerPreview.dialogPlayer && trailerPreview.dialogPlayer.running
                               ? MD.Token.icon.pause
                               : MD.Token.icon.play_arrow
                    onClicked: root.toggleTrailerPlayback()
                }

                MD.IconButton {
                    mdState.type: MD.Enum.IBtStandard
                    icon.name: Appearance.trailerMuted
                               ? MD.Token.icon.volume_off
                               : MD.Token.icon.volume_up
                    onClicked: root.toggleTrailerMute()
                }

                Item { Layout.fillWidth: true }

                MD.Button {
                    visible: root.trailerUrl.length > 0
                    mdState.type: MD.Enum.BtOutlined
                    text: qsTr("Open in browser")
                    icon.name: MD.Token.icon.open_in_new
                    onClicked: Core.openExternalUrl(root.trailerUrl)
                }
            }
        }
    }

    Popup {
        id: screenshotPreview

        parent: Overlay.overlay
        modal: true
        padding: 0
        anchors.centerIn: parent
        width: parent ? parent.width : 960
        height: parent ? parent.height : 640
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        focus: true

        property int currentIndex: 0

        readonly property var urls: root.screenshotUrls ?? []
        readonly property string currentUrl: urls.length > 0 && currentIndex >= 0
                                         && currentIndex < urls.length
                                         ? urls[currentIndex]
                                         : ""

        onClosed: screenshotPreview.currentIndex = 0

        background: Rectangle {
            color: Qt.rgba(0, 0, 0, 0.88)
        }

        contentItem: ColumnLayout {
            spacing: 0
            focus: true

            Keys.onLeftPressed: if (screenshotPreview.currentIndex > 0) screenshotPreview.currentIndex--
            Keys.onRightPressed: if (screenshotPreview.currentIndex < screenshotPreview.urls.length - 1)
                                     screenshotPreview.currentIndex++
            Keys.onPressed: function (event) {
                if (event.key === Qt.Key_Home) {
                    screenshotPreview.currentIndex = 0
                    event.accepted = true
                } else if (event.key === Qt.Key_End) {
                    screenshotPreview.currentIndex = Math.max(0, screenshotPreview.urls.length - 1)
                    event.accepted = true
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: MD.Token.spacing.large
                Layout.rightMargin: MD.Token.spacing.large
                Layout.topMargin: MD.Token.spacing.medium
                Layout.bottomMargin: MD.Token.spacing.small

                MD.Label {
                    Layout.fillWidth: true
                    text: screenshotPreview.urls.length > 0
                          ? qsTr("Screenshot %1 of %2")
                                .arg(screenshotPreview.currentIndex + 1)
                                .arg(screenshotPreview.urls.length)
                          : qsTr("Screenshots")
                    typescale: MD.Token.typescale.title_medium
                    color: Qt.rgba(1, 1, 1, 0.92)
                }

                MD.IconButton {
                    mdState.type: MD.Enum.IBtStandard
                    icon.name: MD.Token.icon.close
                    onClicked: screenshotPreview.close()
                }
            }

            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.minimumHeight: 280
                Layout.leftMargin: MD.Token.spacing.large
                Layout.rightMargin: MD.Token.spacing.large

                Item {
                    id: shotArea
                    anchors.fill: parent
                    anchors.topMargin: MD.Token.spacing.small
                    anchors.bottomMargin: MD.Token.spacing.small

                    // Sized to the picture so its corners are the rounded ones.
                    readonly property real aspect: previewImage.implicitWidth > 0 && previewImage.implicitHeight > 0
                                                   ? previewImage.implicitWidth / previewImage.implicitHeight : 16 / 9

                    MD.Image {
                        id: previewImage
                        anchors.centerIn: parent
                        width: Math.min(parent.width, parent.height * shotArea.aspect)
                        height: width / shotArea.aspect
                        source: screenshotPreview.currentUrl
                        radius: root.mediaCornerRadius
                        elevation: MD.Token.elevation.level0
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                        sourceSize.width: 1920
                        sourceSize.height: 1080
                    }
                }

                MD.IconButton {
                    visible: screenshotPreview.urls.length > 1
                             && screenshotPreview.currentIndex > 0
                    anchors.left: parent.left
                    anchors.verticalCenter: parent.verticalCenter
                    mdState.type: MD.Enum.IBtFilled
                    icon.name: MD.Token.icon.chevron_left
                    onClicked: screenshotPreview.currentIndex--
                }

                MD.IconButton {
                    visible: screenshotPreview.urls.length > 1
                             && screenshotPreview.currentIndex < screenshotPreview.urls.length - 1
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    mdState.type: MD.Enum.IBtFilled
                    icon.name: MD.Token.icon.chevron_right
                    onClicked: screenshotPreview.currentIndex++
                }
            }

            ListView {
                Layout.fillWidth: true
                Layout.preferredHeight: 72
                Layout.bottomMargin: MD.Token.spacing.medium
                Layout.leftMargin: MD.Token.spacing.large
                Layout.rightMargin: MD.Token.spacing.large
                visible: screenshotPreview.urls.length > 1
                orientation: ListView.Horizontal
                spacing: MD.Token.spacing.small
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: screenshotPreview.urls

                delegate: Item {
                    required property int index
                    required property var modelData

                    width: 112
                    height: 63

                    MD.Image {
                        anchors.fill: parent
                        source: modelData
                        radius: MD.Token.shape.corner.small
                        elevation: MD.Token.elevation.level0
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                        cache: true
                        sourceSize.width: 224
                        sourceSize.height: 126
                    }

                    Rectangle {
                        anchors.fill: parent
                        radius: MD.Token.shape.corner.small
                        color: "transparent"
                        border.width: screenshotPreview.currentIndex === index ? 2 : 0
                        border.color: MD.Token.color.primary
                    }

                    MouseArea {
                        anchors.fill: parent
                        cursorShape: Qt.PointingHandCursor
                        onClicked: screenshotPreview.currentIndex = index
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: MD.Token.spacing.large
                Layout.rightMargin: MD.Token.spacing.large
                Layout.bottomMargin: MD.Token.spacing.large
                spacing: MD.Token.spacing.small

                MD.Button {
                    mdState.type: MD.Enum.BtText
                    text: qsTr("Close")
                    onClicked: screenshotPreview.close()
                }

                Item { Layout.fillWidth: true }

                MD.Button {
                    visible: screenshotPreview.currentUrl.length > 0
                    mdState.type: MD.Enum.BtOutlined
                    text: qsTr("Open in browser")
                    icon.name: MD.Token.icon.open_in_new
                    onClicked: Core.openExternalUrl(screenshotPreview.currentUrl)
                }
            }
        }
    }
}