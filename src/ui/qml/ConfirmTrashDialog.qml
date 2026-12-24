// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Fezbeky

// Asks before duplicates are moved to the Trash, and names every file.
Dialog {
    id: confirm

    property var paths: []
    property string size
    property int alike: 0 // how many are not identical to a file that stays

    function ask(paths, size, alike) {
        confirm.paths = paths
        confirm.size = size
        confirm.alike = alike
        confirm.open()
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(parent.width - 80, 720)
    modal: true
    title: qsTr("Are you sure?")
    // So that pressing Enter without reading moves nothing.
    onOpened: cancelButton.forceActiveFocus()

    ColumnLayout {
        anchors.fill: parent
        spacing: Theme.gap

        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: confirm.paths.length === 1
                  ? qsTr("This file (%1) will be moved to the Trash:").arg(confirm.size)
                  : qsTr("These %1 files (%2) will be moved to the Trash:").arg(confirm.paths.length).arg(confirm.size)
        }
        ListView {
            id: pathList
            Layout.fillWidth: true
            Layout.preferredHeight: Math.min(contentHeight, 260)
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            model: confirm.paths
            ScrollBar.vertical: ScrollBar {}
            WheelScroll {
                view: pathList
            }
            delegate: Label {
                required property string modelData
                width: pathList.width - 12
                bottomPadding: 4
                text: modelData
                textFormat: Text.PlainText
                wrapMode: Text.WrapAnywhere
                font.pixelSize: 13
            }
        }
        Label {
            objectName: "alikeWarning"
            Layout.fillWidth: true
            visible: confirm.alike > 0
            wrapMode: Text.Wrap
            color: Theme.warning
            text: confirm.paths.length === 1
                  ? qsTr("It is not identical to a file that stays, only alike. Have you checked it?")
                  : confirm.alike === 1
                  ? qsTr("1 of them is not identical to a file that stays, only alike. Have you checked it?")
                  : qsTr("%1 of them are not identical to a file that stays, only alike. Have you checked them?").arg(confirm.alike)
        }
        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.dim
            text: qsTr("At least one file of each group stays, and the tags and categories of the files that go are kept. You can restore the files from the Trash until you empty it.")
        }
    }

    footer: DialogButtonBox {
        Button {
            id: cancelButton
            objectName: "cancelButton"
            text: qsTr("Cancel")
            DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
        }
        Button {
            objectName: "confirmButton"
            text: qsTr("Move to Trash")
            DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
        }
    }
}
