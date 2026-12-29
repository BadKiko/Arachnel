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
        title: qsTr("Dismiss from panel?")
        modal: true
        width: Math.min(420, root.width > 0 ? root.width : 420)
        MD.Label {
            width: dismissDialog.width - dismissDialog.horizontalPadding * 2
            text: qsTr("The game may still be running. Arachnel will stop tracking it.")
            wrapMode: Text.WordWrap
            typescale: MD.Token.typescale.body_medium
        }
        footer: Item {
            implicitHeight: dismissButtons.implicitHeight + MD.Token.spacing.medium
            MD.DialogButtonBox {
                id: dismissButtons
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                MD.Button {
                    objectName: "dismissCancel"
                    text: qsTr("Cancel")
                    mdState.type: MD.Enum.BtText
                    DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
                    onClicked: dismissDialog.close()
                }
                MD.Button {
                    objectName: "dismissConfirm"
                    text: qsTr("Dismiss")
                    mdState.type: MD.Enum.BtFilled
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
