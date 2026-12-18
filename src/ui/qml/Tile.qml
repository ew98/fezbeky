// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import Fezbeky

Item {
    id: tile

    required property var video

    signal clicked(int modifiers)
    signal activated
    signal menuRequested

    readonly property int posterHeight: Math.round(width * 9 / 16)

    Accessible.role: Accessible.ListItem
    Accessible.name: tile.video.title

    Rectangle {
        anchors.fill: parent
        anchors.margins: -4
        radius: 8
        color: tile.video.selected ? Theme.selected : (mouse.containsMouse ? Theme.panel : "transparent")
        border.color: tile.video.current ? Theme.accent : "transparent"
        border.width: 2
    }

    Rectangle {
        id: frame
        width: parent.width
        height: tile.posterHeight
        radius: 6
        color: Theme.raised
        clip: true
        opacity: tile.video.state === "present" ? 1 : 0.45

        Image {
            id: poster
            anchors.fill: parent
            source: tile.video.poster
            sourceSize.width: 480
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            cache: true
        }

        Image {
            anchors.centerIn: parent
            visible: poster.status !== Image.Ready
            source: "icons/play.svg"
            sourceSize.width: 40
            sourceSize.height: 40
        }

        Rectangle {
            visible: tile.video.progress > 0
            anchors.left: parent.left
            anchors.bottom: parent.bottom
            width: parent.width * tile.video.progress
            height: 4
            color: Theme.accent
        }

        Label {
            visible: tile.video.duration !== ""
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: 6
            text: tile.video.duration
            font.pixelSize: 12
            leftPadding: 5
            rightPadding: 5
            topPadding: 2
            bottomPadding: 2
            background: Rectangle {
                color: "#cc000000"
                radius: 3
            }
        }
    }

    Label {
        visible: tile.video.state !== "present"
        x: 6
        y: 6
        text: tile.video.state === "offline" ? qsTr("Drive not connected") : qsTr("Missing")
        font.pixelSize: 12
        color: "black"
        leftPadding: 6
        rightPadding: 6
        topPadding: 2
        bottomPadding: 2
        background: Rectangle {
            color: tile.video.state === "offline" ? Theme.warning : Theme.danger
            radius: 3
        }
    }

    Label {
        id: title
        anchors.top: frame.bottom
        anchors.topMargin: 6
        width: parent.width
        text: tile.video.title
        elide: Text.ElideRight
        font.pixelSize: 14
    }

    Row {
        anchors.top: title.bottom
        anchors.topMargin: 4
        width: parent.width
        spacing: 4
        clip: true

        Repeater {
            model: tile.video.tags

            Label {
                required property string modelData
                text: modelData
                font.pixelSize: 11
                color: Theme.text
                leftPadding: 6
                rightPadding: 6
                topPadding: 1
                bottomPadding: 1
                background: Rectangle {
                    color: "#3a4048"
                    radius: 8
                }
            }
        }
    }

    // The whole title, after resting on the tile. Part of the tile rather than a ToolTip: a
    // ToolTip is a popup, and popups swallow the mouse wheel, so the grid would stop scrolling.
    Label {
        id: fullTitle

        property bool rested: false

        objectName: "fullTitle"
        visible: rested && mouse.containsMouse && title.truncated
        anchors.bottom: frame.bottom
        width: parent.width
        text: tile.video.title
        textFormat: Text.PlainText
        wrapMode: Text.Wrap
        maximumLineCount: 5
        elide: Text.ElideRight
        font.pixelSize: 13
        padding: 6
        background: Rectangle {
            color: "#e6000000"
            radius: 6
        }
    }

    Timer {
        interval: 600
        running: mouse.containsMouse && title.truncated
        onTriggered: fullTitle.rested = true
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        onContainsMouseChanged: if (!containsMouse) fullTitle.rested = false
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        onClicked: event => {
            if (event.button === Qt.RightButton)
                tile.menuRequested()
            else
                tile.clicked(event.modifiers)
        }
        onDoubleClicked: event => {
            if (event.button === Qt.LeftButton)
                tile.activated()
        }
    }
}
