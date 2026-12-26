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

    onVisibleChanged: if (visible) grid.forceActiveFocus()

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
                Layout.preferredWidth: 264
                Layout.fillHeight: true
                library: view.library
                model: view.model
                onFilterChosen: grid.forceActiveFocus()
                onDuplicatesRequested: view.duplicatesRequested()
                onTrashRequested: if (view.trash !== null) view.trash.openTrash()
            }

            VideoGrid {
                id: grid
                objectName: "grid"
                Layout.fillWidth: true
                Layout.fillHeight: true
                focus: true
                library: view.library
                videos: view.model
                settings: view.settings
                trash: view.trash
                onPlayRequested: videoId => view.playRequested(videoId)
                onMenuRequested: tileMenu.popup()
                onLabelsRequested: kind => view.editLabels(kind)
                onTrashRequested: view.trashChosen()
                onSearchRequested: toolBar.startSearch()
                onSettingsRequested: view.settingsRequested()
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
