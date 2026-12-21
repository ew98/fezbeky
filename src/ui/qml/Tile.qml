// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import Fezbeky

Item {
    id: tile

    required property var video

    // Returns the pictures to flip through for a video id, as LibraryService.preview does.
    property var previewOf: id => []
    // False while the grid scrolls under a mouse that isn't moving.
    property bool previewAllowed: true

    signal pointerMoved(point scenePosition)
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

        // After resting on the tile: flips through pictures from the whole video.
        Image {
            id: preview

            property var pictures: []
            property int index: 0
            readonly property bool wanted: mouse.containsMouse && tile.previewAllowed && tile.visible
            // Stays true while the next picture loads: the last one is kept until then.
            property bool showing: false

            objectName: "preview"
            anchors.fill: parent
            visible: showing
            source: pictures.length > 0 ? pictures[index].source : ""
            fillMode: Image.PreserveAspectCrop
            asynchronous: true
            retainWhileLoading: true

            function stop() {
                showing = false
                pictures = []
            }

            onWantedChanged: if (!wanted) stop()
            onStatusChanged: {
                if (status === Image.Ready && pictures.length > 0)
                    showing = true
                else if (status === Image.Error)
                    stop()
            }

            Timer {
                interval: 500
                running: preview.wanted
                onTriggered: {
                    preview.index = 0
                    preview.pictures = tile.previewOf(tile.video.id)
                }
            }
            Timer {
                interval: 333
                repeat: true
                running: preview.pictures.length > 0
                // A slow disk delays the next picture rather than skipping some.
                onTriggered: if (preview.status !== Image.Loading)
                                 preview.index = (preview.index + 1) % preview.pictures.length
            }
        }

        Image {
            anchors.centerIn: parent
            visible: poster.status !== Image.Ready && !preview.showing
            source: "icons/play.svg"
            sourceSize.width: 40
            sourceSize.height: 40
        }

        Rectangle {
            visible: tile.video.progress > 0 && !preview.showing
            anchors.left: parent.left
            anchors.bottom: parent.bottom
            width: parent.width * tile.video.progress
            height: 4
            color: Theme.accent
        }

        Rectangle {
            visible: preview.showing
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            height: 4
            color: "#80000000"

            Rectangle {
                height: parent.height
                width: preview.showing ? parent.width * preview.pictures[preview.index].position : 0
                color: "white"
            }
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
        text: tile.video.state === "notFound" ? qsTr("Folder not found") : qsTr("Drive not connected")
        font.pixelSize: 12
        color: "black"
        leftPadding: 6
        rightPadding: 6
        topPadding: 2
        bottomPadding: 2
        background: Rectangle {
            color: Theme.warning
            radius: 3
        }
    }

    // How many categories and tags the video has, kept small so the picture stays clear.
    // Pointing at it lists them all.
    Rectangle {
        id: labelsBadge

        readonly property var categories: tile.video.categories || []
        readonly property var tags: tile.video.allTags || []
        property bool pointed: false
        property bool open: false

        objectName: "labelsBadge"
        visible: categories.length + tags.length > 0
        anchors.top: frame.top
        anchors.right: frame.right
        anchors.margins: 6
        width: badgeRow.implicitWidth + 10
        height: badgeRow.implicitHeight + 4
        radius: 3
        color: "#cc000000"
        border.color: open ? Theme.accent : "transparent"
        Accessible.role: Accessible.StaticText
        Accessible.name: qsTr("%n categories", "", categories.length) + ", "
                         + qsTr("%n tags", "", tags.length)

        onPointedChanged: if (!pointed) open = false
        onVisibleChanged: if (!visible) pointed = false

        Row {
            id: badgeRow
            anchors.centerIn: parent
            spacing: 4

            Image {
                visible: labelsBadge.categories.length > 0
                anchors.verticalCenter: parent.verticalCenter
                source: "icons/category.svg"
                sourceSize.width: 13
                sourceSize.height: 13
            }
            Label {
                visible: labelsBadge.categories.length > 0
                text: labelsBadge.categories.length
                font.pixelSize: 12
                color: Theme.text
                rightPadding: labelsBadge.tags.length > 0 ? 3 : 0
            }
            Image {
                visible: labelsBadge.tags.length > 0
                anchors.verticalCenter: parent.verticalCenter
                source: "icons/tag.svg"
                sourceSize.width: 13
                sourceSize.height: 13
            }
            Label {
                visible: labelsBadge.tags.length > 0
                text: labelsBadge.tags.length
                font.pixelSize: 12
                color: Theme.text
            }
        }

        // A short wait, so passing over the badge on the way elsewhere doesn't flash the list.
        Timer {
            interval: 200
            running: labelsBadge.pointed && !labelsBadge.open
            onTriggered: labelsBadge.open = true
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

    // The whole title, after resting on the tile. It covers the short title and the tags first, to
    // leave the picture free. Part of the tile rather than a ToolTip: a
    // ToolTip is a popup, and popups swallow the mouse wheel, so the grid would stop scrolling.
    Label {
        id: fullTitle

        property bool rested: false

        objectName: "fullTitle"
        visible: rested && mouse.containsMouse && title.truncated && !labelsPanel.visible
        anchors.bottom: parent.bottom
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

    // Every category and tag of the video, while the mouse is on the badge or on this list. Part
    // of the tile, like the full title, so the grid keeps scrolling under the wheel.
    Rectangle {
        id: labelsPanel

        objectName: "labelsPanel"
        visible: labelsBadge.open
        anchors.top: labelsBadge.bottom
        anchors.topMargin: 4
        anchors.left: parent.left
        anchors.right: parent.right
        height: Math.min(panelColumn.implicitHeight + 12, tile.height - y)
        clip: true
        radius: 6
        color: "#e6000000"

        Column {
            id: panelColumn
            x: 6
            y: 6
            width: parent.width - 12
            spacing: 4

            Label {
                visible: labelsBadge.categories.length > 0
                text: qsTr("Categories")
                font.pixelSize: 11
                color: Theme.dim
            }
            Flow {
                visible: labelsBadge.categories.length > 0
                width: parent.width
                spacing: 4

                Repeater {
                    model: labelsBadge.categories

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
                            color: "transparent"
                            border.color: Theme.accent
                            radius: 3
                        }
                    }
                }
            }
            Label {
                visible: labelsBadge.tags.length > 0
                text: qsTr("Tags")
                font.pixelSize: 11
                color: Theme.dim
            }
            Flow {
                visible: labelsBadge.tags.length > 0
                width: parent.width
                spacing: 4

                Repeater {
                    model: labelsBadge.tags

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
        // The badge and its list are under this area, so it decides whether they are pointed at.
        function point(x, y) {
            const over = item => item.visible && item.contains(mapToItem(item, x, y))
            labelsBadge.pointed = over(labelsBadge) || over(labelsPanel)
        }

        onContainsMouseChanged: if (!containsMouse) {
            fullTitle.rested = false
            labelsBadge.pointed = false
        }
        onEntered: {
            point(mouseX, mouseY)
            tile.pointerMoved(mapToItem(null, mouseX, mouseY))
        }
        onPositionChanged: event => {
            point(event.x, event.y)
            tile.pointerMoved(mapToItem(null, event.x, event.y))
        }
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
