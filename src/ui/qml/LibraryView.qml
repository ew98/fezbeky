// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Fezbeky

Item {
    id: view

    required property LibraryService library
    required property LibraryModel model
    required property AppSettings settings

    // Work going on elsewhere in the app, such as a search for duplicates. Empty if there is none.
    property string activity: ""
    // Moves chosen videos to the Trash, when Settings allows it. Tests may leave it out.
    property QtObject trash: null
    readonly property bool canTrash: trash !== null && settings.trashAllowed

    signal settingsRequested
    signal duplicatesRequested
    signal playRequested(var videoId)

    readonly property int tileWidth: settings.tileWidth
    readonly property int tileHeight: Math.round(tileWidth * 9 / 16) + 58

    onVisibleChanged: if (visible) grid.forceActiveFocus()

    // Selecting the tile rebuilds its row, which destroys the tile that asked: so this runs here,
    // where the menu can still be found, and not in the tile's own handler.
    function showTileMenu(row, column, selected) {
        if (!selected)
            view.model.click(row, column, 0)
        tileMenu.popup()
    }

    function trashChosen() {
        if (!view.canTrash)
            return
        const ids = view.model.targetIds()
        if (ids.length === 0)
            return
        view.trash.moveLater(ids)
        view.model.clearSelection()
    }

    function editLabels(kind) {
        if (view.model.targetIds().length === 0)
            return
        labelEditor.kind = kind
        labelEditor.open()
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        LibraryToolBar {
            id: toolBar
            Layout.fillWidth: true
            library: view.library
            model: view.model
            settings: view.settings
            activity: view.activity
            onDone: grid.forceActiveFocus()
            onDuplicatesRequested: view.duplicatesRequested()
            onSettingsRequested: view.settingsRequested()
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            Sidebar {
                Layout.preferredWidth: 220
                Layout.fillHeight: true
                library: view.library
                model: view.model
                onFilterChosen: grid.forceActiveFocus()
                onDuplicatesRequested: view.duplicatesRequested()
                onTrashRequested: if (view.trash !== null) view.trash.openTrash()
            }

            ListView {
                id: grid
                objectName: "grid"

                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                focus: true
                model: view.model
                reuseItems: true
                cacheBuffer: view.tileHeight * 2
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
                    step: (view.tileHeight + Theme.gap) / 2
                }

                readonly property int columns: Math.max(1, Math.floor((width - Theme.gap) / (view.tileWidth + Theme.gap)))
                onColumnsChanged: view.model.columns = columns
                Component.onCompleted: {
                    view.model.columns = columns
                    view.model.groupBy = view.settings.groupBy
                }

                Connections {
                    target: view.model
                    function onCurrentChanged() {
                        if (view.model.currentRow >= 0)
                            grid.positionViewAtIndex(view.model.currentRow, ListView.Contain)
                    }
                }

                Keys.onPressed: event => {
                    const ctrl = event.modifiers & Qt.ControlModifier
                    if (event.key === Qt.Key_Left) {
                        view.model.moveCurrent(-1, 0)
                    } else if (event.key === Qt.Key_Right) {
                        view.model.moveCurrent(1, 0)
                    } else if (event.key === Qt.Key_Up) {
                        view.model.moveCurrent(0, -1)
                    } else if (event.key === Qt.Key_Down) {
                        view.model.moveCurrent(0, 1)
                    } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                        if (view.model.currentId > 0)
                            view.playRequested(view.model.currentId)
                    } else if (event.key === Qt.Key_T && !ctrl) {
                        view.editLabels(LabelKind.Tag)
                    } else if (event.key === Qt.Key_C && !ctrl) {
                        view.editLabels(LabelKind.Category)
                    } else if (event.key === Qt.Key_Delete && view.canTrash) {
                        view.trashChosen()
                    } else if (event.key === Qt.Key_A && ctrl) {
                        view.model.selectAll()
                    } else if (event.key === Qt.Key_F && ctrl) {
                        toolBar.startSearch()
                    } else if (event.key === Qt.Key_Escape) {
                        view.model.clearSelection()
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
                    height: header ? 44 : view.tileHeight + Theme.gap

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
                                opacity: view.trash !== null && view.trash.pending.indexOf(modelData.id) >= 0 ? 0.3 : 1
                                width: view.tileWidth
                                height: view.tileHeight
                                previewOf: id => view.library.preview(id)
                                previewAllowed: !grid.scrolled
                                onPointerMoved: position => grid.pointerMoved(position)
                                onClicked: modifiers => {
                                    grid.forceActiveFocus()
                                    view.model.click(rowItem.index, index, modifiers)
                                }
                                onActivated: view.playRequested(modelData.id)
                                onMenuRequested: view.showTileMenu(rowItem.index, index, modelData.selected)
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
                        text: view.settings.videoFolders.length === 0
                              ? qsTr("Add a folder with your videos to get started.")
                              : view.model.totalCount === 0
                                ? (view.library.busy ? qsTr("Looking for videos…") : qsTr("No videos were found in your video folders."))
                                : qsTr("No videos match.")
                    }

                    Button {
                        anchors.horizontalCenter: parent.horizontalCenter
                        visible: view.settings.videoFolders.length === 0
                        text: qsTr("Choose video folders…")
                        onClicked: view.settingsRequested()
                    }
                }
            }
        }
    }

    Menu {
        id: tileMenu
        objectName: "tileMenu"

        MenuItem {
            text: qsTr("Play")
            enabled: view.model.currentId > 0
            onTriggered: view.playRequested(view.model.currentId)
        }
        MenuItem {
            text: qsTr("Tags…  (T)")
            onTriggered: view.editLabels(LabelKind.Tag)
        }
        MenuItem {
            text: qsTr("Categories…  (C)")
            onTriggered: view.editLabels(LabelKind.Category)
        }
        MenuItem {
            objectName: "trashItem"
            visible: view.canTrash
            height: visible ? implicitHeight : 0
            text: qsTr("Move to Trash  (Del)")
            onTriggered: view.trashChosen()
        }
    }

    TrashBar {
        objectName: "trashBar"
        anchors.bottom: parent.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottomMargin: Theme.gap * 2
        maximumWidth: parent.width - Theme.gap * 4
        trash: view.trash
    }

    LabelEditor {
        id: labelEditor
        objectName: "labelEditor"
        library: view.library
        model: view.model
        onClosed: grid.forceActiveFocus()
    }
}
