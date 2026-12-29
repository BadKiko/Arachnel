import QtQuick
import QtQuick.Layouts
import QtQuick.Controls

import Arachnel.Core 1.0
import Qcm.Material as MD

MD.Pane {
    id: root

    property string gameId: ""
    property string title: ""
    property string coverUrl: ""

    MD.Dialog {
        id: dismissDialog
        objectName: "dismissDialog"
        property string token: ""
        parent: Overlay.overlay
        title: qsTr("Dismiss from panel?")
        modal: true
        width: Math.min(420, Math.max(0, parent ? parent.width - MD.Token.spacing.large * 2 : 420))

        header: Item {
            implicitHeight: dismissTitle.implicitHeight + MD.Token.spacing.large * 2

            MD.Label {
                id: dismissTitle
                objectName: "dismissTitle"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                anchors.margins: MD.Token.spacing.large
                text: dismissDialog.title
                wrapMode: Text.Wrap
                maximumLineCount: 3
                elide: Text.ElideRight
                typescale: MD.Token.typescale.headline_small
                color: MD.Token.color.on_surface
            }
        }

        contentItem: Flickable {
            id: dismissContent
            objectName: "dismissContent"
            implicitHeight: Math.min(dismissMessage.implicitHeight,
                                     Math.max(0, (dismissDialog.parent ? dismissDialog.parent.height : 0)
                                              - 96 - dismissDialog.topPadding - dismissDialog.bottomPadding
                                              - dismissDialog.header.implicitHeight
                                              - dismissDialog.footer.implicitHeight))
            contentWidth: width
            contentHeight: dismissMessage.implicitHeight
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            MD.Label {
                id: dismissMessage
                objectName: "dismissMessage"
                width: dismissContent.width
                text: qsTr("The game may still be running. Arachnel will stop tracking it.")
                wrapMode: Text.Wrap
                typescale: MD.Token.typescale.body_medium
            }

            ScrollBar.vertical: MD.ScrollBar { policy: ScrollBar.AsNeeded }
        }
        footer: Item {
            implicitHeight: dismissButtons.implicitHeight + MD.Token.spacing.medium
            MD.DialogButtonBox {
                id: dismissButtons
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                horizontalPadding: 0
                readonly property bool stacked: dismissCancel.implicitWidth + dismissConfirm.implicitWidth
                                                + spacing > availableWidth

                contentItem: ListView {
                    model: dismissButtons.contentModel
                    orientation: dismissButtons.stacked ? ListView.Vertical : ListView.Horizontal
                    spacing: dismissButtons.spacing
                    implicitWidth: dismissButtons.stacked
                                   ? Math.max(dismissCancel.implicitWidth, dismissConfirm.implicitWidth)
                                   : dismissCancel.implicitWidth + dismissConfirm.implicitWidth + spacing
                    implicitHeight: dismissButtons.stacked
                                    ? dismissCancel.implicitHeight + dismissConfirm.implicitHeight + spacing
                                    : Math.max(dismissCancel.implicitHeight, dismissConfirm.implicitHeight)
                    interactive: false
                }

                MD.Button {
                    id: dismissCancel
                    objectName: "dismissCancel"
                    text: qsTr("Cancel")
                    mdState.type: MD.Enum.BtText
                    width: Math.min(implicitWidth, dismissButtons.availableWidth)
                    contentItem: MD.Label {
                        text: dismissCancel.text
                        color: dismissCancel.mdState.textColor
                        opacity: dismissCancel.mdState.contentOpacity
                        typescale: MD.Token.typescale.label_large
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
                    onClicked: dismissDialog.close()
                }
                MD.Button {
                    id: dismissConfirm
                    objectName: "dismissConfirm"
                    text: qsTr("Dismiss")
                    mdState.type: MD.Enum.BtFilled
                    width: Math.min(implicitWidth, dismissButtons.availableWidth)
                    contentItem: MD.Label {
                        text: dismissConfirm.text
                        color: dismissConfirm.mdState.textColor
                        opacity: dismissConfirm.mdState.contentOpacity
                        typescale: MD.Token.typescale.label_large
                        wrapMode: Text.Wrap
                        horizontalAlignment: Text.AlignHCenter
                        verticalAlignment: Text.AlignVCenter
                    }
                    DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
                    onClicked: {
                        const token = dismissDialog.token
                        dismissDialog.close()
                        Core.dismissUntrackedGame(token)
                    }
                }
            }
        }
    }

    Component.onDestruction: dismissDialog.close()

    padding: MD.Token.spacing.small
    radius: MD.Token.shape.corner.large
    backgroundColor: MD.Token.color.primary_container
    clip: true

    contentItem: GridLayout {
        id: content
        columns: root.width < 560 ? 1 : 2
        columnSpacing: MD.Token.spacing.small
        rowSpacing: MD.Token.spacing.small

        RowLayout {
            Layout.fillWidth: true
            spacing: MD.Token.spacing.small

            MD.CircularIndicator {
                Layout.preferredWidth: 14
                Layout.preferredHeight: 14
                Layout.alignment: Qt.AlignVCenter
                indeterminate: true
                visible: !Core.gameUntracked
                running: root.visible && visible
                strokeWidth: 2.5
            }

            GamePoster {
                Layout.preferredWidth: 40
                Layout.preferredHeight: 54
                Layout.alignment: Qt.AlignVCenter
                source: root.coverUrl
                seed: root.title
                fallbackText: root.title.charAt(0)
                cornerRadius: MD.Token.shape.corner.medium
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.minimumWidth: 0
                Layout.alignment: Qt.AlignVCenter
                spacing: 0
                MD.Label {
                    Layout.fillWidth: true
                    text: Core.gameUntracked ? qsTr("Game status unknown") : qsTr("Playing now")
                    color: MD.Token.color.on_primary_container
                    typescale: MD.Token.typescale.label_medium
                    elide: Text.ElideRight
                }
                MD.Label {
                    Layout.fillWidth: true
                    text: root.title
                    color: MD.Token.color.on_primary_container
                    typescale: MD.Token.typescale.title_small
                    elide: Text.ElideRight
                    maximumLineCount: 1
                }
            }
        }

        Flow {
            Layout.fillWidth: content.columns === 1
            Layout.alignment: Qt.AlignVCenter
            spacing: MD.Token.spacing.small

            MD.Button {
                objectName: "retryButton"
                visible: Core.gameUntracked && Core.canRetryGameTracking
                text: qsTr("Retry tracking")
                mdState.type: MD.Enum.BtFilledTonal
                onClicked: Core.retryGameTracking()
            }
            MD.Button {
                visible: Core.gameUntracked
                objectName: "dismissButton"
                text: root.width < 360 ? qsTr("Dismiss") : qsTr("Dismiss from panel")
                Accessible.name: qsTr("Dismiss from panel")
                mdState.type: MD.Enum.BtText
                mdState.textColor: MD.Token.color.on_primary_container
                onClicked: {
                    dismissDialog.token = Core.untrackedGameToken
                    dismissDialog.open()
                }
            }
            MD.Button {
                objectName: "stopButton"
                visible: !Core.gameUntracked || Core.canRetryGameTracking
                text: qsTr("Stop")
                mdState.type: MD.Enum.BtFilled
                mdState.backgroundColor: MD.Token.color.error
                mdState.textColor: MD.Token.color.on_error
                onClicked: Core.stopRunningGame()
            }
        }
    }
}
