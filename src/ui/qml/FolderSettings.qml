// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Fezbeky

// The video folders: adding, changing and removing them.
ColumnLayout {
    id: folderSettings

    required property LibraryService library
    required property AppSettings settings

    spacing: Theme.gap
    onVisibleChanged: {
        if (visible)
            pathField.forceActiveFocus()
        else
            folderSettings.removeWaiting(true) // leaving Settings: what waits is removed now
    }

    // Remove waits a few seconds, for Undo. If the app is closed meanwhile, the folder stays.
    readonly property int removeDelayMs: 5000
    property var waitingRemovals: ({}) // folder -> when it is removed (ms since epoch)
    property real now: Date.now()

    function isChangingFolder() {
        for (let i = 0; i < folderRows.count; ++i) {
            if (folderRows.itemAt(i).editing)
                return true
        }
        return false
    }

    function removeLater(folder) {
        const waiting = Object.assign({}, folderSettings.waitingRemovals)
        waiting[folder] = Date.now() + folderSettings.removeDelayMs
        folderSettings.waitingRemovals = waiting
        folderSettings.now = Date.now()
    }

    function undoRemove(folder) {
        const waiting = Object.assign({}, folderSettings.waitingRemovals)
        delete waiting[folder]
        folderSettings.waitingRemovals = waiting
    }

    function removeWaiting(all) {
        folderSettings.now = Date.now()
        if (!all && folderSettings.isChangingFolder())
            return // removing one rebuilds the list, which would end the change
        const waiting = Object.assign({}, folderSettings.waitingRemovals)
        const due = Object.keys(waiting).filter(folder => all || waiting[folder] <= folderSettings.now)
        if (due.length === 0)
            return
        for (const folder of due)
            delete waiting[folder]
        folderSettings.waitingRemovals = waiting
        for (const folder of due)
            folderSettings.library.removeFolder(folder)
    }

    Timer {
        id: removeTimer
        interval: 100
        repeat: true
        running: Object.keys(folderSettings.waitingRemovals).length > 0
        onTriggered: folderSettings.removeWaiting(false)
    }

    function addFolder(path) {
        const problem = folderSettings.library.addFolder(path)
        addError.text = problem
        if (problem === "")
            pathField.text = ""
    }

    SettingsHeading {
        Layout.topMargin: 0
        text: qsTr("Video folders")
    }

    SettingsText {
        text: qsTr("Fezbeky shows every video in these folders and the folders inside them. It only reads them and keeps its own information in its own folder. Only videos you choose are moved to the Trash: in Duplicates, or in the library if you allow it below.")
    }

    Repeater {
        id: folderRows
        model: folderSettings.settings.videoFolders

        Rectangle {
            id: folderRow

            required property string modelData
            property bool editing: false
            readonly property bool waiting: folderSettings.waitingRemovals[modelData] !== undefined

            function save(path) {
                const problem = folderSettings.library.changeFolder(modelData, path)
                changeError.text = problem
                if (problem === "")
                    editing = false
            }

            objectName: "folderRow"
            Layout.fillWidth: true
            implicitHeight: rowColumn.implicitHeight + 12
            radius: 6
            color: Theme.panel

            ColumnLayout {
                id: rowColumn
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                anchors.leftMargin: Theme.gap
                anchors.rightMargin: 6

                RowLayout {
                    Layout.fillWidth: true
                    Layout.minimumHeight: 40
                    visible: folderRow.waiting

                    Label {
                        Layout.fillWidth: true
                        textFormat: Text.PlainText
                        text: qsTr("%1 will be removed in %2 s").arg(folderRow.modelData).arg(
                            Math.max(1, Math.ceil(((folderSettings.waitingRemovals[folderRow.modelData] || 0) - folderSettings.now) / 1000)))
                        elide: Text.ElideMiddle
                        color: Theme.dim
                    }

                    Button {
                        objectName: "undoRemove"
                        text: qsTr("Undo")
                        highlighted: true
                        onClicked: folderSettings.undoRemove(folderRow.modelData)
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.minimumHeight: 40
                    visible: !folderRow.editing && !folderRow.waiting

                    Label {
                        Layout.fillWidth: true
                        text: folderRow.modelData
                        textFormat: Text.PlainText // a path can hold "<" or "&"
                        elide: Text.ElideMiddle
                    }

                    Label {
                        visible: folderSettings.library.unreachable.indexOf(folderRow.modelData) >= 0
                        text: qsTr("Not connected")
                        color: Theme.warning
                    }

                    Label {
                        visible: folderSettings.library.notFound.indexOf(folderRow.modelData) >= 0
                        text: qsTr("Folder not found")
                        color: Theme.warning
                    }

                    Button {
                        objectName: "changeFolder"
                        text: qsTr("Change…")
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("For a folder that was renamed or moved: its videos keep their tags and thumbnails")
                        onClicked: {
                            changeField.text = folderRow.modelData
                            changeError.text = ""
                            folderRow.editing = true
                            changeField.forceActiveFocus()
                            changeField.selectAll()
                        }
                    }

                    Button {
                        objectName: "removeFolder"
                        text: qsTr("Remove")
                        palette.buttonText: Theme.danger
                        ToolTip.visible: hovered
                        ToolTip.delay: 600
                        ToolTip.text: qsTr("Takes its videos out of the library, after a few seconds in which you can undo it")
                        onClicked: folderSettings.removeLater(folderRow.modelData)
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.minimumHeight: 40
                    visible: folderRow.editing

                    PathField {
                        id: changeField
                        objectName: "changeField"
                        Layout.fillWidth: true
                        Accessible.name: qsTr("New path of the folder")
                        onAccepted: folderRow.save(text)
                        onTextChanged: changeError.text = ""
                        // Found on 2026-12-24: Esc ended the change when it should only have closed the
                        // suggestions. Not accepted here, it goes on to the box itself, which does that.
                        Keys.onEscapePressed: event => {
                            event.accepted = !changeField.suggesting
                            if (event.accepted)
                                folderRow.editing = false
                        }
                    }

                    Button {
                        text: qsTr("Save")
                        enabled: changeField.text.trim() !== ""
                        onClicked: folderRow.save(changeField.text)
                    }

                    Button {
                        objectName: "changeBrowse"
                        text: qsTr("Browse…")
                        onClicked: {
                            folderPicker.changedRow = folderRow
                            folderPicker.startBeside(folderRow.modelData)
                            folderPicker.open()
                        }
                    }

                    Button {
                        text: qsTr("Cancel")
                        onClicked: folderRow.editing = false
                    }
                }

                Label {
                    id: changeError
                    objectName: "changeError"
                    visible: folderRow.editing && text !== ""
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    textFormat: Text.PlainText
                    color: Theme.danger
                }
            }
        }
    }

    SettingsText {
        visible: folderSettings.library.notFound.length > 0
        text: qsTr("A folder that isn't found keeps its videos, dimmed, while its drive is connected. If it was renamed or moved, use Change… to give its new place, and its videos keep their tags, thumbnails and duplicate results. Remove takes them out of the library.")
    }

    Label {
        visible: folderSettings.settings.videoFolders.length === 0
        text: qsTr("No folders yet.")
        color: Theme.dim
    }

    Label {
        Layout.topMargin: 4
        text: qsTr("Add a folder: type its path, or browse to it")
    }

    RowLayout {
        Layout.fillWidth: true

        PathField {
            id: pathField
            objectName: "addPath"
            Accessible.name: qsTr("Path of the folder to add")
            Layout.fillWidth: true
            placeholderText: qsTr("Folder path, e.g. /home/you/Videos")
            onAccepted: folderSettings.addFolder(text)
            onTextChanged: addError.text = ""
        }

        Button {
            text: qsTr("Add")
            enabled: pathField.text.trim() !== ""
            onClicked: folderSettings.addFolder(pathField.text)
        }

        Button {
            text: qsTr("Browse…")
            onClicked: {
                folderPicker.changedRow = null
                folderPicker.open()
            }
        }
    }

    Label {
        id: addError
        visible: text !== ""
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
        color: Theme.danger
    }

    FolderPicker {
        id: folderPicker
        objectName: "folderPicker"

        property Item changedRow: null // the folder row whose path is being changed, if any

        title: changedRow ? qsTr("Change a video folder") : qsTr("Add a video folder")
        replacing: changedRow !== null
        onChosen: folder => {
            if (changedRow)
                changedRow.save(folder.toString())
            else
                folderSettings.addFolder(folder.toString())
        }
    }
}
