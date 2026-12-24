// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Fezbeky

// Videos waiting to go to the Trash, with Undo; then what happened.
Rectangle {
    id: bar

    property QtObject trash: null // a VideoTrash, or none
    property real maximumWidth: Infinity

    readonly property bool waiting: bar.trash !== null && bar.trash.waiting > 0
    readonly property bool moving: bar.trash !== null && bar.trash.moving
    readonly property string message: bar.trash !== null ? bar.trash.message : ""

    visible: waiting || moving || message !== ""
    width: Math.min(maximumWidth, row.implicitWidth + Theme.gap * 2 + 2)
    height: row.implicitHeight + Theme.gap
    radius: 6
    color: Theme.raised
    border.color: Theme.dim

    RowLayout {
        id: row
        anchors.fill: parent
        anchors.leftMargin: Theme.gap
        anchors.rightMargin: Theme.gap
        spacing: Theme.gap

        Label {
            id: label
            // Wraps only past 640 pixels; otherwise as wide as its text, which sets the bar's.
            Layout.preferredWidth: Math.min(Math.ceil(measure.advanceWidth) + 1, 640)
            wrapMode: Text.Wrap
            color: Theme.text
            text: bar.waiting
                  ? (bar.trash.waiting === 1
                     ? qsTr("1 video will be moved to the Trash in %1 s").arg(bar.trash.secondsLeft)
                     : qsTr("%1 videos will be moved to the Trash in %2 s").arg(bar.trash.waiting).arg(bar.trash.secondsLeft))
                  : bar.moving ? qsTr("Moving to the Trash…") : bar.message
        }
        // The text's width on one line.
        TextMetrics {
            id: measure
            font: label.font
            text: label.text
        }
        Button {
            objectName: "trashUndo"
            visible: bar.waiting
            text: qsTr("Undo")
            onClicked: bar.trash.undo()
        }
        Button {
            visible: !bar.waiting && !bar.moving
            text: qsTr("OK")
            onClicked: bar.trash.clearMessage()
        }
    }
}
