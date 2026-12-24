// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import Fezbeky

// The videos as rows of tiles under headings, with the keyboard and mouse that choose among them.
ListView {
    id: grid

    required property LibraryService library
    required property LibraryModel videos
    required property AppSettings settings
    property QtObject trash: null // a VideoTrash, or none

    signal playRequested(var videoId)
    // For the chosen videos.
    signal menuRequested
    signal labelsRequested(int kind)
    signal trashRequested
    signal searchRequested
    signal settingsRequested

    readonly property int tileWidth: settings.tileWidth
    readonly property int tileHeight: Math.round(tileWidth * 9 / 16) + 58

    // Selecting the tile rebuilds its row, which destroys the tile that asked: so this runs here
    // and not in the tile's own handler.
    function openMenu(row, column, selected) {
        if (!selected)
            grid.videos.click(row, column, 0)
        grid.menuRequested()
    }

    clip: true
    model: grid.videos
    reuseItems: true
    cacheBuffer: grid.tileHeight * 2
    topMargin: Theme.gap
    bottomMargin: Theme.gap
    leftMargin: Theme.gap
    boundsBehavior: Flickable.StopAtBounds
    ScrollBar.vertical: ScrollBar {}

    // Scrolling moves tiles under a mouse that stays still. Their previews wait until it
    // moves again.
    property bool scrolled: false
    property point pointer: Qt.point(-1, -1)
    onContentYChanged: scrolled = true

    function pointerMoved(position) {
        if (Math.abs(position.x - pointer.x) < 1 && Math.abs(position.y - pointer.y) < 1)
            return
        pointer = position
        scrolled = false
    }

    // Each wheel notch moves half a thumbnail.
    WheelScroll {
        view: grid
        step: (grid.tileHeight + Theme.gap) / 2
    }

    readonly property int columns: Math.max(1, Math.floor((width - Theme.gap) / (grid.tileWidth + Theme.gap)))
    onColumnsChanged: grid.videos.columns = columns
    Component.onCompleted: {
        grid.videos.columns = columns
        grid.videos.groupBy = grid.settings.groupBy
    }

    Connections {
        target: grid.videos
        function onCurrentChanged() {
            if (grid.videos.currentRow >= 0)
                grid.positionViewAtIndex(grid.videos.currentRow, ListView.Contain)
        }
    }

    Keys.onPressed: event => {
        const ctrl = event.modifiers & Qt.ControlModifier
        if (event.key === Qt.Key_Left) {
            grid.videos.moveCurrent(-1, 0)
        } else if (event.key === Qt.Key_Right) {
            grid.videos.moveCurrent(1, 0)
        } else if (event.key === Qt.Key_Up) {
            grid.videos.moveCurrent(0, -1)
        } else if (event.key === Qt.Key_Down) {
            grid.videos.moveCurrent(0, 1)
        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            if (grid.videos.currentId > 0)
                grid.playRequested(grid.videos.currentId)
        } else if (event.key === Qt.Key_T && !ctrl) {
            grid.labelsRequested(LabelKind.Tag)
        } else if (event.key === Qt.Key_C && !ctrl) {
            grid.labelsRequested(LabelKind.Category)
        } else if (event.key === Qt.Key_Delete) {
            grid.trashRequested()
        } else if (event.key === Qt.Key_A && ctrl) {
            grid.videos.selectAll()
        } else if (event.key === Qt.Key_F && ctrl) {
            grid.searchRequested()
        } else if (event.key === Qt.Key_Escape) {
            grid.videos.clearSelection()
        } else {
            return
        }
        event.accepted = true
    }

    delegate: Item {
        id: rowItem

        required property int index
        required property bool header
        required property string heading
        required property int headingCount
        required property var tiles

        width: grid.width - Theme.gap * 2
        height: header ? 44 : grid.tileHeight + Theme.gap

        Row {
            objectName: "heading"
            visible: rowItem.header
            anchors.left: parent.left
            anchors.bottom: parent.bottom
            anchors.bottomMargin: 8
            spacing: 8

            Label {
                text: rowItem.heading
                textFormat: Text.PlainText // a name can hold "<" or "&"
                font.pixelSize: 17
                font.bold: true
            }
            Label {
                text: rowItem.headingCount
                color: Theme.dim
                font.pixelSize: 17
                font.bold: true
            }
        }

        Row {
            visible: !rowItem.header
            spacing: Theme.gap

            Repeater {
                model: rowItem.header ? [] : rowItem.tiles

                Tile {
                    required property var modelData
                    required property int index

                    video: modelData
                    // Waiting to go to the Trash, or going.
                    opacity: grid.trash !== null && grid.trash.pending.indexOf(modelData.id) >= 0 ? 0.3 : 1
                    width: grid.tileWidth
                    height: grid.tileHeight
                    previewOf: id => grid.library.preview(id)
                    previewAllowed: !grid.scrolled
                    onPointerMoved: position => grid.pointerMoved(position)
                    onClicked: modifiers => {
                        grid.forceActiveFocus()
                        grid.videos.click(rowItem.index, index, modifiers)
                    }
                    onActivated: grid.playRequested(modelData.id)
                    onMenuRequested: grid.openMenu(rowItem.index, index, modelData.selected)
                }
            }
        }
    }

    Column {
        anchors.centerIn: parent
        spacing: Theme.gap
        visible: grid.count === 0

        Label {
            anchors.horizontalCenter: parent.horizontalCenter
            font.pixelSize: 18
            text: grid.settings.videoFolders.length === 0
                  ? qsTr("Add a folder with your videos to get started.")
                  : grid.videos.totalCount === 0
                    ? (grid.library.busy ? qsTr("Looking for videos…") : qsTr("No videos were found in your video folders."))
                    : qsTr("No videos match.")
        }

        Button {
            anchors.horizontalCenter: parent.horizontalCenter
            visible: grid.settings.videoFolders.length === 0
            text: qsTr("Choose video folders…")
            onClicked: grid.settingsRequested()
        }
    }
}
