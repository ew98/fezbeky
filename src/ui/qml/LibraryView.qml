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

    signal settingsRequested
    signal duplicatesRequested
    signal playRequested(var videoId)

    readonly property int tileWidth: settings.tileWidth
    readonly property int tileHeight: Math.round(tileWidth * 9 / 16) + 58

    onVisibleChanged: if (visible) grid.forceActiveFocus()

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
                    text: view.model.filterLabel === -1
                          ? qsTr("%1 of %2 missing").arg(view.model.videoCount).arg(view.model.missingCount)
                          : view.model.videoCount === view.model.totalCount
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
            }

            ListView {
                id: grid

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

                // Each wheel notch moves half a thumbnail. Touchpads scroll by their own distance.
                WheelHandler {
                    target: null
                    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                    onWheel: event => {
                        const step = (view.tileHeight + Theme.gap) / 2
                        const dy = event.pixelDelta.y !== 0 ? event.pixelDelta.y
                                                             : event.angleDelta.y / 120 * step
                        const top = grid.originY - grid.topMargin
                        const bottom = Math.max(top, grid.originY + grid.contentHeight + grid.bottomMargin - grid.height)
                        grid.contentY = Math.min(bottom, Math.max(top, grid.contentY - dy))
                        event.accepted = true
                    }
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
                        view.editLabels(0)
                    } else if (event.key === Qt.Key_C && !ctrl) {
                        view.editLabels(1)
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

                    Label {
                        visible: rowItem.header
                        anchors.left: parent.left
                        anchors.bottom: parent.bottom
                        anchors.bottomMargin: 8
                        text: rowItem.heading + "  <font color='" + Theme.dim + "'>" + rowItem.headingCount + "</font>"
                        textFormat: Text.StyledText
                        font.pixelSize: 17
                        font.bold: true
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
                                onMenuRequested: {
                                    if (!modelData.selected)
                                        view.model.click(rowItem.index, index, 0)
                                    tileMenu.popup()
                                }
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
                              : view.model.filterLabel === -1 && view.model.missingCount === 0
                                ? qsTr("No videos are missing.")
                              : view.model.totalCount === 0 && view.model.missingCount > 0
                                ? (view.library.busy ? qsTr("Looking for videos…") : qsTr("The files of all your videos are gone. See Missing videos."))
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

        MenuItem {
            text: qsTr("Play")
            enabled: view.model.currentId > 0
            onTriggered: view.playRequested(view.model.currentId)
        }
        MenuItem {
            text: qsTr("Tags…  (T)")
            onTriggered: view.editLabels(0)
        }
        MenuItem {
            text: qsTr("Categories…  (C)")
            onTriggered: view.editLabels(1)
        }
    }

    LabelEditor {
        id: labelEditor
        library: view.library
        model: view.model
        onClosed: grid.forceActiveFocus()
    }
}
