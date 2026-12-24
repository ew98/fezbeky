// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import Fezbeky

// A brief message after each command, like "1:23 / 5:00" or "Volume 40%".
Rectangle {
    id: message

    property real progress: 0 // how much of the video has played, from 0 to 1

    function show(text, withProgress) {
        label.text = text
        progressBar.visible = withProgress
        message.opacity = 1
        hideTimer.restart()
    }

    width: Math.max(label.implicitWidth + 32, progressBar.visible ? 260 : 0)
    height: column.implicitHeight + 20
    radius: 8
    color: "#cc000000"
    opacity: 0
    visible: opacity > 0

    Column {
        id: column
        anchors.centerIn: parent
        spacing: 8

        Label {
            id: label
            anchors.horizontalCenter: parent.horizontalCenter
            font.pixelSize: 20
            textFormat: Text.PlainText // it can hold a track's title, from the file
            color: "white"
        }

        Rectangle {
            id: progressBar
            width: message.width - 32
            height: 4
            radius: 2
            color: "#55ffffff"

            Rectangle {
                width: parent.width * message.progress
                height: parent.height
                radius: 2
                color: Theme.accent
            }
        }
    }

    Behavior on opacity {
        NumberAnimation {
            duration: 150
        }
    }

    Timer {
        id: hideTimer
        interval: 1200
        onTriggered: message.opacity = 0
    }
}
