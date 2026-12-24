// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import Fezbeky

// Pictures from the whole video, to find a moment by eye. It follows the video.
ListView {
    id: strip
    objectName: "strip"

    required property PlayerController controller

    implicitHeight: 76
    orientation: ListView.Horizontal
    spacing: 6
    clip: true
    boundsBehavior: Flickable.StopAtBounds
    model: strip.controller.strip

    function follow() {
        // Not while someone is looking through it.
        if (!hover.hovered && strip.controller.stripIndex >= 0)
            positionViewAtIndex(strip.controller.stripIndex, ListView.Center)
    }

    onCountChanged: Qt.callLater(follow)
    onVisibleChanged: Qt.callLater(follow)
    onWidthChanged: Qt.callLater(follow)
    Connections {
        target: strip.controller
        function onStripIndexChanged() {
            strip.follow()
        }
    }
    HoverHandler {
        id: hover
    }
    WheelHandler {
        target: null
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onWheel: event => {
            const pixels = event.pixelDelta.x !== 0 ? event.pixelDelta.x : event.pixelDelta.y
            const notches = event.angleDelta.y !== 0 ? event.angleDelta.y : event.angleDelta.x
            const dx = pixels !== 0 ? pixels : notches / 120 * 252
            const last = Math.max(strip.originX, strip.originX + strip.contentWidth - strip.width)
            strip.contentX = Math.min(last, Math.max(strip.originX, strip.contentX - dx))
            event.accepted = true
        }
    }

    delegate: Rectangle {
        id: picture

        required property var modelData
        required property int index
        readonly property bool current: index === strip.controller.stripIndex

        width: 120
        height: 76
        color: "#c0000000"
        border.width: current || pictureArea.containsMouse ? 2 : 0
        border.color: current ? Theme.accent : "#a0ffffff"

        Image {
            anchors.fill: parent
            anchors.margins: 3
            source: picture.modelData.source
            asynchronous: true
            fillMode: Image.PreserveAspectFit
        }
        Label {
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: 4
            leftPadding: 4
            rightPadding: 4
            text: strip.controller.timeText(picture.modelData.seconds)
            font.pixelSize: 11
            color: "white"
            background: Rectangle {
                color: "#b0000000"
                radius: 3
            }
        }
        MouseArea {
            id: pictureArea
            anchors.fill: parent
            hoverEnabled: true
            Accessible.role: Accessible.Button
            Accessible.name: qsTr("Go to %1").arg(strip.controller.timeText(picture.modelData.seconds))
            onClicked: strip.controller.seekTo(picture.modelData.seconds, true)
        }
    }
}
