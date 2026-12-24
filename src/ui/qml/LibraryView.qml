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

        ToolBar {
            Layout.fillWidth: true
            background: Rectangle {
                color: Theme.panel
            }

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Theme.gap
                anchors.rightMargin: 4
                spacing: Theme.gap

                Label {
                    text: Application.displayName
                    font.pixelSize: 18
                    font.bold: true
                }

                TextField {
                    id: search
                    // In a narrow window this, the slider and the status give way to the buttons.
                    Layout.fillWidth: true
                    Layout.preferredWidth: 260
                    Layout.minimumWidth: 110
                    Layout.maximumWidth: 260
                    placeholderText: qsTr("Filter by name or folder")
                    onTextChanged: view.model.search = text
                    Keys.onEscapePressed: {
                        text = ""
                        grid.forceActiveFocus()
                    }
                    Keys.onDownPressed: grid.forceActiveFocus()
                }

                Label {
                    visible: view.width >= 1000
                    text: qsTr("Group by")
                    color: Theme.dim
                }

                ComboBox {
                    id: groupBox
                    textRole: "text"
                    valueRole: "value"
                    model: [
                        { value: "none", text: qsTr("None") },
                        { value: "category", text: qsTr("Category") },
                        { value: "tag", text: qsTr("Tag") },
                        { value: "folder", text: qsTr("Folder") }
                    ]
                    Component.onCompleted: currentIndex = Math.max(0, indexOfValue(view.settings.groupBy))
                    onActivated: {
                        view.settings.groupBy = currentValue
                        view.model.groupBy = currentValue
                        grid.forceActiveFocus()
                    }
                    Accessible.name: qsTr("Group by")
                    focusPolicy: Qt.NoFocus
                }

                Label {
                    visible: view.width >= 1000
                    text: qsTr("Size")
                    color: Theme.dim
                }

                Slider {
                    Layout.fillWidth: true
                    Layout.preferredWidth: 120
                    Layout.minimumWidth: 70
                    Layout.maximumWidth: 120
                    from: 140
                    to: 420
                    stepSize: 20
                    value: view.settings.tileWidth
                    onMoved: view.settings.tileWidth = value
                    focusPolicy: Qt.NoFocus
                    Accessible.name: qsTr("Thumbnail size")
                }

                Item {
                    Layout.fillWidth: true
                }

                ToolButton {
                    objectName: "activity"
                    visible: view.activity !== ""
                    focusPolicy: Qt.NoFocus
                    text: view.activity
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Open Duplicates")
                    onClicked: view.duplicatesRequested()
                }

                BusyIndicator {
                    Layout.preferredWidth: 24
                    Layout.preferredHeight: 24
                    running: view.library.busy
                    visible: running
                }

                Label {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.maximumWidth: implicitWidth
                    elide: Text.ElideRight
                    text: view.model.videoCount === view.model.totalCount
                          ? view.library.status
                          : qsTr("%1 of %2").arg(view.model.videoCount).arg(view.model.totalCount)
                    color: Theme.dim
                }

                ToolButton {
                    icon.source: "icons/settings.svg"
                    icon.width: 22
                    icon.height: 22
                    Accessible.name: qsTr("Settings")
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Settings")
                    onClicked: view.settingsRequested()
                    focusPolicy: Qt.NoFocus
                }
            }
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
                        search.forceActiveFocus()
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

    // Videos waiting to go to the Trash, with Undo; then what happened.
    Rectangle {
        id: trashBar

        readonly property bool waiting: view.trash !== null && view.trash.waiting > 0
        readonly property bool moving: view.trash !== null && view.trash.moving
        readonly property string message: view.trash !== null ? view.trash.message : ""

        objectName: "trashBar"
        visible: waiting || moving || message !== ""
        anchors.bottom: parent.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottomMargin: Theme.gap * 2
        width: Math.min(parent.width - Theme.gap * 4, trashRow.implicitWidth + Theme.gap * 2 + 2)
        height: trashRow.implicitHeight + Theme.gap
        radius: 6
        color: Theme.raised
        border.color: Theme.dim

        RowLayout {
            id: trashRow
            anchors.fill: parent
            anchors.leftMargin: Theme.gap
            anchors.rightMargin: Theme.gap
            spacing: Theme.gap

            Label {
                id: trashText
                // Wraps only past 640 pixels; otherwise as wide as its text, which sets the bar's.
                Layout.preferredWidth: Math.min(Math.ceil(trashMeasure.advanceWidth) + 1, 640)
                wrapMode: Text.Wrap
                color: Theme.text
                text: trashBar.waiting
                      ? (view.trash.waiting === 1
                         ? qsTr("1 video will be moved to the Trash in %1 s").arg(view.trash.secondsLeft)
                         : qsTr("%1 videos will be moved to the Trash in %2 s").arg(view.trash.waiting).arg(view.trash.secondsLeft))
                      : trashBar.moving ? qsTr("Moving to the Trash…") : trashBar.message
            }
            // The text's width on one line.
            TextMetrics {
                id: trashMeasure
                font: trashText.font
                text: trashText.text
            }
            Button {
                objectName: "trashUndo"
                visible: trashBar.waiting
                text: qsTr("Undo")
                onClicked: view.trash.undo()
            }
            Button {
                visible: !trashBar.waiting && !trashBar.moving
                text: qsTr("OK")
                onClicked: view.trash.clearMessage()
            }
        }
    }

    LabelEditor {
        id: labelEditor
        objectName: "labelEditor"
        library: view.library
        model: view.model
        onClosed: grid.forceActiveFocus()
    }
}
