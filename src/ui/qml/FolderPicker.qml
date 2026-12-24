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

    property bool replacing: false // for a folder being changed, not added
    signal chosen(url folder)

    function pathOf(url) {
        return decodeURIComponent(url.toString().replace(/^file:\/\//, "")) || "/"
    }

    function nameOf(url) {
        const path = pathOf(url)
        return path === "/" ? path : path.replace(/\/+$/, "").split("/").pop()
    }

    function goInto(url) {
        if (url.toString() === "")
            return
        picker.selected = ""
        picker.folder = url
        list.currentIndex = -1
        const path = picker.pathOf(url)
        typedPath.text = path === "/" ? path : path + "/"
        list.forceActiveFocus()
    }

    // Goes to a typed path, if it is a folder.
    function goTo(text) {
        const url = completer.folderUrl(text)
        if (url.toString() === "") {
            pathProblem.text = qsTr("There is no folder at %1.").arg(text.trim())
            return
        }
        pathProblem.text = ""
        picker.goInto(url)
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
                onAccepted: picker.goTo(text)
                onTextEdited: pathProblem.text = ""
            }
        }

        Label {
            id: pathProblem
            visible: text !== ""
            Layout.fillWidth: true
            wrapMode: Text.Wrap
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

            model: FolderListModel {
                id: folders
                folder: picker.folder
                showFiles: false
                sortCaseSensitive: false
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
                ? qsTr("Type a path above, or double-click a folder to go into it. The button uses the folder you are in, or the one you clicked.")
                : qsTr("Type a path above, or double-click a folder to go into it. The button adds the folder you are in, or the one you clicked.")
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
                objectName: "pickerAdd"
                Layout.maximumWidth: 420
                highlighted: true
                // On a button "&" marks a shortcut key, and "&&" shows one "&".
                readonly property string name: picker.nameOf(picker.choice).replace(/&/g, "&&")
                text: picker.replacing ? qsTr("Use “%1”").arg(name) : qsTr("Add “%1”").arg(name)
                onClicked: {
                    const folder = picker.choice
                    picker.accept()
                    picker.chosen(folder)
                }
            }
        }
    }
}
