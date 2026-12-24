// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Fezbeky

// One file in a group of duplicates: whether it goes, what it is, and how alike.
RowLayout {
    id: row

    required property var modelData // as in DuplicateFinder's groups
    required property bool ticked // to be moved to the Trash
    required property bool canTick
    required property bool canPlay

    signal toggled(bool on)
    signal play

    spacing: Theme.gap

    CheckBox {
        objectName: "copy"
        palette.mid: "#8a9098" // the outline
        checked: row.ticked
        enabled: row.canTick
        Accessible.name: qsTr("Move %1 in %2 to the Trash").arg(row.modelData.name).arg(row.modelData.folder)
        onToggled: row.toggled(checked)
    }
    Rectangle {
        Layout.preferredWidth: 112
        Layout.preferredHeight: 63
        color: Theme.raised

        Image {
            anchors.fill: parent
            source: row.modelData.poster
            sourceSize.width: 480
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
        }
    }
    Button {
        objectName: "playCopy"
        enabled: row.canPlay
        focusPolicy: Qt.NoFocus
        icon.source: "icons/playw.svg"
        icon.width: 16
        icon.height: 16
        text: qsTr("Play")
        Accessible.name: qsTr("Play %1 in %2").arg(row.modelData.name).arg(row.modelData.folder)
        ToolTip.visible: hovered
        ToolTip.text: qsTr("Play this file to check it")
        onClicked: row.play()
    }
    ColumnLayout {
        Layout.fillWidth: true
        spacing: 0

        Label {
            Layout.fillWidth: true
            text: row.modelData.name
            textFormat: Text.PlainText
            elide: Text.ElideMiddle
            font.strikeout: row.ticked
        }
        Label {
            Layout.fillWidth: true
            text: row.modelData.folder
            textFormat: Text.PlainText
            elide: Text.ElideMiddle
            color: Theme.dim
            font.pixelSize: 12
        }
        Label {
            Layout.fillWidth: true
            text: row.modelData.details
            elide: Text.ElideRight
            color: Theme.dim
            font.pixelSize: 12
        }
    }
    Label {
        text: row.modelData.match
        color: row.modelData.identical ? Theme.text : Theme.accent
    }
    Label {
        Layout.preferredWidth: 60
        horizontalAlignment: Text.AlignRight
        text: row.ticked ? qsTr("Trash") : qsTr("Keep")
        color: row.ticked ? Theme.warning : Theme.dim
    }
}
