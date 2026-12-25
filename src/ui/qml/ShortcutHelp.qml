// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Fezbeky

// The list of the player's keys. PlayerView.handleKey() is what acts on them.
Popup {
    id: help
    objectName: "shortcutHelp"
    parent: Overlay.overlay
    anchors.centerIn: parent
    modal: true
    // Found on 2026-12-24: without this the keys still went to the video, and Esc closed that.
    focus: true
    padding: 20

    readonly property var rows: [
        ["Space, K", qsTr("Play / pause, or replay at the end")],
        ["← / →", qsTr("Back / forward 5 s (hold to keep going)")],
        ["Shift+← / →", qsTr("Back / forward 1 s")],
        ["Ctrl+← / →", qsTr("Back / forward 60 s")],
        ["0 – 9", qsTr("Jump to 0% – 90% (keypad or top row)")],
        ["PageUp / PageDown", qsTr("Previous / next picture of the strip")],
        ["P", qsTr("Show or hide the picture strip")],
        ["↑ / ↓", qsTr("Volume up / down")],
        ["M", qsTr("Mute")],
        [", / .", qsTr("Previous / next frame")],
        ["[ / ]", qsTr("Slower / faster")],
        ["S / A", qsTr("Next subtitle / audio track")],
        ["F, double-click", qsTr("Full screen")],
        ["Esc", qsTr("Leave full screen, then go back")],
        [qsTr("Mouse back button"), qsTr("Go back")],
        ["?", qsTr("Show or close this list")]
    ]

    background: Rectangle {
        color: Theme.panel
        radius: 8
    }

    contentItem: GridLayout {
        focus: true
        Keys.onPressed: event => {
            if (event.key === Qt.Key_Question || (event.key === Qt.Key_Slash && event.modifiers & Qt.ShiftModifier)) {
                help.close()
                event.accepted = true
            }
        }

        columns: 2
        columnSpacing: 24
        rowSpacing: 8

        Label {
            Layout.columnSpan: 2
            Layout.bottomMargin: 8
            text: qsTr("Keyboard shortcuts")
            font.pixelSize: 18
            font.bold: true
        }

        Repeater {
            model: help.rows.length * 2

            Label {
                required property int index
                text: help.rows[Math.floor(index / 2)][index % 2]
                font.bold: index % 2 === 0
                color: index % 2 === 0 ? Theme.accent : Theme.text
            }
        }
    }
}
