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
    onVisibleChanged: if (visible) pathField.forceActiveFocus()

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
                    text: qsTr("Fezbeky shows every video in these folders and the folders inside them. It only reads them and keeps its own information in its own folder. The one exception is the Duplicates tool, which can have files you tick moved to the Trash, after asking you.")
                }

                Repeater {
                    model: view.settings.videoFolders

                    Rectangle {
                        required property string modelData

                        Layout.fillWidth: true
                        implicitHeight: 52
                        radius: 6
                        color: Theme.panel

                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: Theme.gap
                            anchors.rightMargin: 6

                            Label {
                                Layout.fillWidth: true
                                text: modelData
                                elide: Text.ElideMiddle
                            }

                            Label {
                                visible: view.library.unreachable.indexOf(modelData) >= 0
                                text: qsTr("Not connected")
                                color: Theme.warning
                            }

                            Button {
                                text: qsTr("Remove")
                                onClicked: view.library.removeFolder(modelData)
                            }
                        }
                    }
                }

                Label {
                    visible: view.settings.videoFolders.length === 0
                    text: qsTr("No folders yet.")
                    color: Theme.dim
                }

                RowLayout {
                    Layout.fillWidth: true

                    TextField {
                        id: pathField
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
                        onClicked: folderPicker.open()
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
        onAccepted: {
            const info = view.library.inspectBackup(selectedFile.toString())
            if (!info.ok) {
                view.showBackupResult(false, qsTr("This file can't be restored: %1").arg(info.error))
                return
            }
            confirmRestore.info = info
            confirmRestore.open()
        }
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
    }

    FolderPicker {
        id: folderPicker
        onChosen: folder => view.addFolder(folder.toString())
    }
}
