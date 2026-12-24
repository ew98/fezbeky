// SPDX-License-Identifier: MIT
import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Fezbeky

Rectangle {
    id: view

    required property LibraryService library
    required property AppSettings settings
    required property var about // built, copyright and url
    required property LogFolder logs
    required property LicenceNotices notices

    signal closed

    color: Theme.window
    onVisibleChanged: {
        if (visible)
            pathField.forceActiveFocus()
        else {
            view.removeWaiting(true) // leaving Settings: what waits is removed now
            view.checkingBackup = false
        }
    }

    // A chosen backup is being checked. Leaving Settings meanwhile drops it, so that the question
    // about replacing the library doesn't come up over another screen.
    property bool checkingBackup: false

    function checkBackup(file) {
        view.checkingBackup = true
        view.library.inspectBackup(file)
    }

    Connections {
        target: view.library
        function onBackupInspected(info) {
            if (!view.checkingBackup) {
                view.library.discardBackup()
                return
            }
            view.checkingBackup = false
            if (!info.ok) {
                view.showBackupResult(false, qsTr("This file can't be restored: %1").arg(info.error))
                return
            }
            confirmRestore.info = info
            confirmRestore.open()
        }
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
        const waiting = Object.assign({}, view.waitingRemovals)
        waiting[folder] = Date.now() + view.removeDelayMs
        view.waitingRemovals = waiting
        view.now = Date.now()
    }

    function undoRemove(folder) {
        const waiting = Object.assign({}, view.waitingRemovals)
        delete waiting[folder]
        view.waitingRemovals = waiting
    }

    function removeWaiting(all) {
        view.now = Date.now()
        if (!all && view.isChangingFolder())
            return // removing one rebuilds the list, which would end the change
        const waiting = Object.assign({}, view.waitingRemovals)
        const due = Object.keys(waiting).filter(folder => all || waiting[folder] <= view.now)
        if (due.length === 0)
            return
        for (const folder of due)
            delete waiting[folder]
        view.waitingRemovals = waiting
        for (const folder of due)
            view.library.removeFolder(folder)
    }

    Timer {
        id: removeTimer
        interval: 100
        repeat: true
        running: Object.keys(view.waitingRemovals).length > 0
        onTriggered: view.removeWaiting(false)
    }

    Keys.onEscapePressed: view.closed()

    function showBackupResult(ok, message) {
        backupResult.ok = ok
        backupResult.text = message
    }

    function addFolder(path) {
        const problem = view.library.addFolder(path)
        error.text = problem
        if (problem === "")
            pathField.text = ""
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

                ToolButton {
                    icon.source: "icons/back.svg"
                    icon.width: 22
                    icon.height: 22
                    Accessible.name: qsTr("Back to library")
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Back to library (Esc)")
                    onClicked: view.closed()
                }

                Label {
                    text: qsTr("Settings")
                    font.pixelSize: 18
                    font.bold: true
                }

                Item {
                    Layout.fillWidth: true
                }
            }
        }

        ScrollView {
            id: scroll
            objectName: "settingsPage"
            Layout.fillWidth: true
            Layout.fillHeight: true
            contentWidth: availableWidth

            WheelScroll {
                view: scroll.contentItem as Flickable
            }

            ColumnLayout {
                width: Math.min(scroll.availableWidth - 48, 760)
                x: 24
                spacing: Theme.gap

                Item {
                    Layout.preferredHeight: 8
                }

                Label {
                    text: qsTr("Video folders")
                    font.pixelSize: 20
                    font.bold: true
                }

                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Theme.dim
                    text: qsTr("Fezbeky shows every video in these folders and the folders inside them. It only reads them and keeps its own information in its own folder. Only videos you choose are moved to the Trash: in Duplicates, or in the library if you allow it below.")
                }

                Repeater {
                    id: folderRows
                    model: view.settings.videoFolders

                    Rectangle {
                        id: folderRow

                        required property string modelData
                        property bool editing: false
                        readonly property bool waiting: view.waitingRemovals[modelData] !== undefined

                        function save(path) {
                            const problem = view.library.changeFolder(modelData, path)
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
                                    text: qsTr("%1 will be removed in %2 s").arg(folderRow.modelData).arg(
                                        Math.max(1, Math.ceil(((view.waitingRemovals[folderRow.modelData] || 0) - view.now) / 1000)))
                                    elide: Text.ElideMiddle
                                    color: Theme.dim
                                }

                                Button {
                                    objectName: "undoRemove"
                                    text: qsTr("Undo")
                                    highlighted: true
                                    onClicked: view.undoRemove(folderRow.modelData)
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                Layout.minimumHeight: 40
                                visible: !folderRow.editing && !folderRow.waiting

                                Label {
                                    Layout.fillWidth: true
                                    text: folderRow.modelData
                                    elide: Text.ElideMiddle
                                }

                                Label {
                                    visible: view.library.unreachable.indexOf(folderRow.modelData) >= 0
                                    text: qsTr("Not connected")
                                    color: Theme.warning
                                }

                                Label {
                                    visible: view.library.notFound.indexOf(folderRow.modelData) >= 0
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
                                    onClicked: view.removeLater(folderRow.modelData)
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
                                    Keys.onEscapePressed: event => {
                                        folderRow.editing = false
                                        event.accepted = true
                                    }
                                }

                                Button {
                                    text: qsTr("Save")
                                    enabled: changeField.text.trim() !== ""
                                    onClicked: folderRow.save(changeField.text)
                                }

                                Button {
                                    text: qsTr("Browse…")
                                    onClicked: {
                                        folderPicker.changing = folderRow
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
                                color: Theme.danger
                            }
                        }
                    }
                }

                Label {
                    visible: view.library.notFound.length > 0
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Theme.dim
                    text: qsTr("A folder that isn't found keeps its videos, dimmed, while its drive is connected. If it was renamed or moved, use Change… to give its new place, and its videos keep their tags, thumbnails and duplicate results. Remove takes them out of the library.")
                }

                Label {
                    visible: view.settings.videoFolders.length === 0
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
                        onAccepted: view.addFolder(text)
                        onTextChanged: error.text = ""
                    }

                    Button {
                        text: qsTr("Add")
                        enabled: pathField.text.trim() !== ""
                        onClicked: view.addFolder(pathField.text)
                    }

                    Button {
                        text: qsTr("Browse…")
                        onClicked: {
                            folderPicker.changing = null
                            folderPicker.open()
                        }
                    }
                }

                Label {
                    id: error
                    visible: text !== ""
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Theme.danger
                }

                Label {
                    Layout.topMargin: Theme.gap
                    text: qsTr("Keeping up to date")
                    font.pixelSize: 16
                    font.bold: true
                }

                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Theme.dim
                    text: qsTr("Changes are noticed within seconds while Fezbeky is open, and every folder is checked when it starts and when a drive is connected. A full check also runs regularly, to catch changes on network and USB drives that are easy to miss. Videos whose files are gone leave the library. Their tags return if the file comes back.")
                }

                RowLayout {
                    Label {
                        text: qsTr("Check all folders every")
                    }
                    SpinBox {
                        from: 1
                        to: 24 * 60
                        editable: true
                        value: view.settings.rescanMinutes
                        onValueModified: view.settings.rescanMinutes = value
                    }
                    Label {
                        text: qsTr("minutes")
                    }
                    Item {
                        Layout.preferredWidth: Theme.gap
                    }
                    Button {
                        text: qsTr("Check now")
                        enabled: !view.library.busy
                        onClicked: view.library.rescanNow()
                    }
                    BusyIndicator {
                        Layout.preferredWidth: 24
                        Layout.preferredHeight: 24
                        running: view.library.busy
                        visible: running
                    }
                    Label {
                        text: view.library.status
                        color: Theme.dim
                    }
                }

                Label {
                    visible: view.library.unreadable.length > 0
                    Layout.topMargin: Theme.gap
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: qsTr("These could not be read, so they were skipped. Check their permissions if they should be included:")
                }

                Repeater {
                    model: view.library.unreadable.slice(0, 20)

                    Label {
                        required property string modelData
                        Layout.fillWidth: true
                        leftPadding: Theme.gap
                        text: modelData
                        elide: Text.ElideMiddle
                        color: Theme.warning
                    }
                }

                Label {
                    Layout.topMargin: Theme.gap * 2
                    text: qsTr("Moving videos to the Trash")
                    font.pixelSize: 20
                    font.bold: true
                }

                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Theme.dim
                    text: qsTr("Otherwise Fezbeky never changes your video folders. When this is on, videos chosen in the library go to the Trash with the Delete key or Move to Trash in the right-click menu, after 5 seconds in which Undo takes them back. Only the file a video plays from is moved: other copies of it stay where they are. The Files app does the moving, and can put videos back from its Trash.")
                }

                CheckBox {
                    objectName: "allowTrash"
                    text: qsTr("Allow moving videos to the Trash")
                    checked: view.settings.trashAllowed
                    onClicked: view.settings.trashAllowed = checked
                }

                Label {
                    Layout.topMargin: Theme.gap * 2
                    text: qsTr("Backup")
                    font.pixelSize: 20
                    font.bold: true
                }

                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Theme.dim
                    text: qsTr("Saves your tags, categories, video folders, watch positions, settings and thumbnails in one file, to keep them safe or to move them to another computer. The videos themselves are not included. After a restore, videos are recognised by their content, so they get their tags back even if they were moved or renamed.")
                }

                CheckBox {
                    id: withThumbnails
                    checked: true
                    text: qsTr("Include thumbnails (a bigger file, but nothing to wait for after a restore)")
                }

                RowLayout {
                    Button {
                        text: qsTr("Back up…")
                        enabled: !view.library.backupBusy
                        onClicked: {
                            view.showBackupResult(true, "")
                            saveDialog.selectedFile = saveDialog.currentFolder + "/fezbeky-backup-"
                                    + Qt.formatDate(new Date(), "yyyy-MM-dd") + ".db"
                            saveDialog.open()
                        }
                    }
                    Button {
                        text: qsTr("Restore from a backup…")
                        enabled: !view.library.backupBusy
                        onClicked: {
                            view.showBackupResult(true, "")
                            openDialog.open()
                        }
                    }
                    BusyIndicator {
                        Layout.preferredWidth: 24
                        Layout.preferredHeight: 24
                        running: view.library.backupBusy
                        visible: running
                    }
                }

                Label {
                    id: backupResult
                    property bool ok: true
                    visible: text !== ""
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: ok ? Theme.text : Theme.danger
                }

                Label {
                    Layout.topMargin: Theme.gap * 2
                    text: qsTr("Log")
                    font.pixelSize: 20
                    font.bold: true
                }

                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Theme.dim
                    text: qsTr("Fezbeky notes problems and crashes in a log, to help find their cause. It names video files and folders. It stays on this computer, only your user account can read it, and it is not part of backups.")
                }

                // Can be selected, for when the folder can't be opened from here.
                TextEdit {
                    Layout.fillWidth: true
                    readOnly: true
                    selectByMouse: true
                    wrapMode: Text.WrapAnywhere
                    font: Application.font
                    color: Theme.text
                    selectionColor: Theme.accent
                    text: view.logs.path
                }

                RowLayout {
                    Button {
                        text: qsTr("Open log folder")
                        onClicked: logResult.text = view.logs.open() ? "" : qsTr("The folder could not be opened.")
                    }
                    Button {
                        text: qsTr("Clear log")
                        onClicked: {
                            view.logs.clear()
                            logResult.text = qsTr("The log was cleared.")
                        }
                    }
                    Label {
                        id: logResult
                        color: Theme.dim
                    }
                }

                Label {
                    Layout.topMargin: Theme.gap * 2
                    text: qsTr("About")
                    font.pixelSize: 20
                    font.bold: true
                }

                // Can be selected, to be copied into a report.
                TextEdit {
                    objectName: "version"
                    Layout.fillWidth: true
                    readOnly: true
                    selectByMouse: true
                    wrapMode: Text.Wrap
                    font: Application.font
                    color: Theme.text
                    selectionColor: Theme.accent
                    text: Application.displayName + " " + Application.version
                          + "\n" + qsTr("Built %1").arg(view.about.built)
                }

                Label {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    color: Theme.dim
                    text: view.about.copyright + "\n" + qsTr("Free software under the MIT License.")
                          + "\n" + qsTr("Uses Qt, FFmpeg, mpv, libplacebo and FriBidi under the GNU Lesser General Public License, and other libraries under their own licences.")
                }

                RowLayout {
                    spacing: Theme.gap

                    Button {
                        text: qsTr("Project on GitHub")
                        ToolTip.visible: hovered
                        ToolTip.text: qsTr("Opens %1 in your browser").arg(view.about.url)
                        onClicked: Qt.openUrlExternally(view.about.url)
                    }

                    Button {
                        text: qsTr("Licences")
                        visible: view.notices.available
                        onClicked: licences.open()
                    }
                }

                Item {
                    Layout.preferredHeight: 24
                }
            }
        }
    }

    Connections {
        target: view.library
        function onBackupFinished(ok, message) {
            view.showBackupResult(ok, message)
        }
        function onRestoreFinished(ok, message) {
            view.showBackupResult(ok, message)
        }
    }

    // The desktop's own file dialogs: from the Flatpak they are the way to reach a file outside
    // the app, and only the file chosen.
    FileDialog {
        id: saveDialog
        title: qsTr("Save a backup")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "db"
        nameFilters: [qsTr("Fezbeky backups (*.db)")]
        currentFolder: StandardPaths.writableLocation(StandardPaths.DocumentsLocation)
        onAccepted: view.library.backUp(selectedFile.toString(), withThumbnails.checked)
    }

    FileDialog {
        id: openDialog
        title: qsTr("Choose a backup to restore")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Fezbeky backups (*.db)"), qsTr("All files (*)")]
        currentFolder: StandardPaths.writableLocation(StandardPaths.DocumentsLocation)
        onAccepted: view.checkBackup(selectedFile.toString())
    }

    Dialog {
        id: licences
        objectName: "licences"

        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(view.width - 80, 800)
        height: view.height - 80
        modal: true
        title: qsTr("Licences of the included libraries")
        standardButtons: Dialog.Close
        onAboutToShow: if (notices.count === 0) notices.model = view.notices.lines()
        onOpened: notices.forceActiveFocus()

        ListView {
            id: notices
            objectName: "notices"
            anchors.fill: parent
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            ScrollBar.vertical: ScrollBar {}
            WheelScroll {
                view: notices
                step: notices.height / 2 // it is very long
            }
            Keys.onPressed: event => {
                const page = event.key === Qt.Key_PageDown ? height : event.key === Qt.Key_PageUp ? -height : 0
                if (page !== 0) {
                    contentY = Math.max(originY, Math.min(contentY + page, originY + contentHeight - height))
                    event.accepted = true
                }
            }

            delegate: Label {
                required property string modelData
                width: ListView.view.width - 16
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                font.family: "monospace"
                font.pixelSize: 12
                text: modelData
            }
        }
    }

    Dialog {
        id: confirmRestore
        objectName: "confirmRestore"

        property var info: ({})

        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(view.width - 80, 560)
        modal: true
        title: qsTr("Replace your library with this backup?")

        ColumnLayout {
            anchors.fill: parent
            spacing: Theme.gap

            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: qsTr("Made %1. It has %2 videos, %3 of them with tags or categories, %4 tags and %5 categories.")
                        .arg(confirmRestore.info.created).arg(confirmRestore.info.videos)
                        .arg(confirmRestore.info.taggedVideos).arg(confirmRestore.info.tags)
                        .arg(confirmRestore.info.categories)
                        + " " + (confirmRestore.info.thumbnails > 0
                                 ? qsTr("Thumbnails are included.")
                                 : qsTr("Thumbnails are not included, so they are made again."))
            }

            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                visible: (confirmRestore.info.folders || []).length > 0
                text: qsTr("Video folders: %1").arg((confirmRestore.info.folders || []).join(", "))
            }

            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.warning
                text: qsTr("Your current tags, categories, video folders and settings are replaced. Your videos are not touched, and the current library is kept in the app's data folder.")
            }
        }

        footer: DialogButtonBox {
            Button {
                text: qsTr("Replace my library")
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
            Button {
                text: qsTr("Cancel")
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
        }

        onAccepted: view.library.restoreBackup()
        onRejected: view.library.discardBackup()
    }

    FolderPicker {
        id: folderPicker

        property Item changing: null // the folder row whose path is being changed, if any

        title: changing ? qsTr("Change a video folder") : qsTr("Add a video folder")
        changing_: changing !== null
        onChosen: folder => {
            if (changing)
                changing.save(folder.toString())
            else
                view.addFolder(folder.toString())
        }
    }
}
