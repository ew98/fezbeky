// SPDX-License-Identifier: MIT
import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Qt.labs.folderlistmodel
import Fezbeky

// Chooses a folder by going into it, or by clicking it in the list. Qt's own dialog can't choose
// the folder it is showing: it picks the first folder inside instead, or disables its button.
// This only lists folders.
Dialog {
    id: picker

    property url folder: StandardPaths.writableLocation(StandardPaths.HomeLocation)
    property url selected: ""
    readonly property url choice: selected.toString() !== "" ? selected : folder
    // Whether the box has a path that nobody went to yet.
    readonly property bool typing: typedPath.text.trim() !== "" && withoutSlash(typedPath.text) !== pathOf(folder)

    property bool replacing: false // for a folder being changed, not added
    signal chosen(url folder)

    function pathOf(url) {
        return decodeURIComponent(url.toString().replace(/^file:\/\//, "")) || "/"
    }

    function withoutSlash(path) {
        return path.replace(/\/+$/, "") || "/"
    }

    function nameOf(path) {
        return path === "/" ? path : withoutSlash(path).split("/").pop()
    }

    // Shows the folder that holds this one, for a folder that was renamed or moved.
    function startBeside(path) {
        picker.folder = completer.parentUrl(path)
    }

    function showWhereWeAre() {
        const path = picker.pathOf(picker.folder)
        typedPath.text = path === "/" ? path : path + "/"
    }

    function goInto(url) {
        if (url.toString() === "")
            return
        picker.selected = ""
        picker.folder = url
        list.currentIndex = -1
        pathProblem.text = "" // found on 2026-12-24: it stayed, even after closing the window
        picker.showWhereWeAre()
        list.forceActiveFocus()
    }

    // The folder typed; if there is none, it says so and returns an empty URL.
    function typedFolder() {
        const url = completer.folderUrl(typedPath.text)
        if (url.toString() === "")
            pathProblem.text = qsTr("There is no folder at %1.").arg(typedPath.text.trim())
        return url
    }

    function choose() {
        // Found on 2026-12-24: a path typed without Enter was ignored, and the folder shown was
        // added, which could hold far more than the one typed.
        const folder = picker.typing ? picker.typedFolder() : picker.choice
        if (folder.toString() === "")
            return
        picker.accept()
        picker.chosen(folder)
    }

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(parent.width - 80, 640)
    height: Math.min(parent.height - 80, 560)
    modal: true
    title: qsTr("Add a video folder")
    onOpened: goInto(folder)

    ColumnLayout {
        anchors.fill: parent
        spacing: Theme.gap

        RowLayout {
            Layout.fillWidth: true

            Button {
                objectName: "pickerUp"
                text: qsTr("Up")
                enabled: picker.pathOf(picker.folder) !== "/"
                onClicked: picker.goInto(folders.parentFolder)
            }
            Button {
                text: qsTr("Home")
                onClicked: picker.goInto(StandardPaths.writableLocation(StandardPaths.HomeLocation))
            }
            PathField {
                id: typedPath
                objectName: "pickerPath"
                Layout.fillWidth: true
                Accessible.name: qsTr("Path of the folder to show")
                placeholderText: qsTr("Type a path, e.g. /media")
                onAccepted: picker.goInto(picker.typedFolder())
                onTextChanged: {
                    pathProblem.text = ""
                    if (picker.typing) {
                        picker.selected = ""
                        list.currentIndex = -1
                    }
                }
            }
        }

        Label {
            id: pathProblem
            objectName: "pickerProblem"
            visible: text !== ""
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            textFormat: Text.PlainText // a path can hold "<" or "&"
            color: Theme.danger
        }

        PathCompleter {
            id: completer
        }

        ListView {
            id: list
            objectName: "pickerList"

            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            currentIndex: -1
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            WheelScroll {
                view: list
            }

            model: NaturalFolderOrder {
                sourceModel: FolderListModel {
                    id: folders
                    folder: picker.folder
                    showFiles: false
                }
            }

            // As in the Files app: Ctrl+L or "/" to type a path.
            Keys.onShortcutOverride: event => {
                if ((event.key === Qt.Key_L && (event.modifiers & Qt.ControlModifier)) || event.text === "/")
                    event.accepted = true
            }
            Keys.onReturnPressed: if (currentItem) picker.goInto(currentItem.fileUrl)
            Keys.onEnterPressed: if (currentItem) picker.goInto(currentItem.fileUrl)
            Keys.onPressed: event => {
                if ((event.key === Qt.Key_L && (event.modifiers & Qt.ControlModifier)) || event.text === "/") {
                    typedPath.forceActiveFocus()
                    if (event.text === "/")
                        typedPath.text = "/"
                    typedPath.cursorPosition = typedPath.text.length
                    typedPath.completeNow()
                    event.accepted = true
                } else if (event.key === Qt.Key_Backspace && picker.pathOf(picker.folder) !== "/") {
                    picker.goInto(folders.parentFolder)
                    event.accepted = true
                } else if (event.key === Qt.Key_Up || event.key === Qt.Key_Down) {
                    const next = currentIndex + (event.key === Qt.Key_Down ? 1 : -1)
                    if (next >= 0 && next < count) {
                        picker.showWhereWeAre()
                        currentIndex = next
                        picker.selected = currentItem.fileUrl
                    }
                    event.accepted = true
                }
            }

            delegate: ItemDelegate {
                id: entry

                required property int index
                required property string fileName
                required property url fileUrl

                objectName: "pickerEntry"
                width: ListView.view.width
                highlighted: ListView.isCurrentItem
                focusPolicy: Qt.NoFocus
                onClicked: {
                    picker.showWhereWeAre() // instead of a path half typed
                    list.currentIndex = index
                    picker.selected = fileUrl
                    list.forceActiveFocus()
                }
                onDoubleClicked: picker.goInto(fileUrl)

                contentItem: Label {
                    text: entry.fileName
                    textFormat: Text.PlainText
                    elide: Text.ElideMiddle
                }
            }

            Label {
                anchors.centerIn: parent
                visible: folders.status === FolderListModel.Ready && list.count === 0
                color: Theme.dim
                text: qsTr("There are no folders inside this one.")
            }
        }

        Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.dim
            text: picker.replacing
                ? qsTr("Type a path above, or double-click a folder to go into it. The button uses the folder you typed or clicked, or else the one you are in.")
                : qsTr("Type a path above, or double-click a folder to go into it. The button adds the folder you typed or clicked, or else the one you are in.")
        }

        RowLayout {
            Layout.fillWidth: true

            Item {
                Layout.fillWidth: true
            }
            Button {
                text: qsTr("Cancel")
                onClicked: picker.reject()
            }
            Button {
                id: addButton
                objectName: "pickerAdd"
                Layout.maximumWidth: 420
                highlighted: true
                readonly property string name: picker.nameOf(picker.typing ? typedPath.text.trim() : picker.pathOf(picker.choice))
                readonly property string shown: picker.replacing ? qsTr("Use “%1”").arg(name) : qsTr("Add “%1”").arg(name)
                // On a button "&" marks a shortcut key, and "&&" one "&".
                text: shown.replace(/&/g, "&&")
                // Qt's own would take "<b>" in a name for formatting.
                contentItem: Label {
                    text: addButton.shown
                    textFormat: Text.PlainText
                    color: addButton.palette.brightText
                    elide: Text.ElideMiddle
                    horizontalAlignment: Text.AlignHCenter
                    verticalAlignment: Text.AlignVCenter
                }
                onClicked: picker.choose()
            }
        }
    }
}
