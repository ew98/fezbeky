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
        list.forceActiveFocus()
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
            Label {
                Layout.fillWidth: true
                text: picker.pathOf(picker.folder)
                textFormat: Text.PlainText
                elide: Text.ElideLeft
            }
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

            Keys.onReturnPressed: if (currentItem) picker.goInto(currentItem.fileUrl)
            Keys.onEnterPressed: if (currentItem) picker.goInto(currentItem.fileUrl)
            Keys.onPressed: event => {
                if (event.key === Qt.Key_Backspace && picker.pathOf(picker.folder) !== "/") {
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
            text: qsTr("Double-click a folder to go into it. The button adds the folder you are in, or the one you clicked.")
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
                text: qsTr("Add “%1”").arg(picker.nameOf(picker.choice))
                onClicked: {
                    const folder = picker.choice
                    picker.accept()
                    picker.chosen(folder)
                }
            }
        }
    }
}
