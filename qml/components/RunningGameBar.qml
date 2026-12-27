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

    contentItem: RowLayout {
        id: content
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

        MD.Button {
            Layout.alignment: Qt.AlignVCenter
            visible: Core.gameUntracked
            text: qsTr("Retry tracking")
            mdState.type: MD.Enum.BtFilledTonal
            onClicked: Core.retryGameTracking()
        }
        MD.Button {
            Layout.alignment: Qt.AlignVCenter
            visible: Core.gameUntracked
            objectName: "dismissButton"
            text: qsTr("Dismiss from panel")
            mdState.type: MD.Enum.BtText
            onClicked: {
                dismissDialog.token = Core.untrackedGameToken
                dismissDialog.open()
            }
        }
        MD.Button {
            Layout.alignment: Qt.AlignVCenter
            text: qsTr("Stop")
            mdState.type: MD.Enum.BtFilled
            mdState.backgroundColor: MD.Token.color.error
            mdState.textColor: MD.Token.color.on_error
            onClicked: Core.stopRunningGame()
        }
    }
}
