// SPDX-License-Identifier: MIT
import QtCore
import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import Fezbeky

// Saves the library in one file, and puts one back.
ColumnLayout {
    id: backup

    required property LibraryService library

    spacing: Theme.gap
    onVisibleChanged: if (!visible) backup.checking = false

    // A chosen backup is being checked. Leaving Settings meanwhile drops it, so that the question
    // about replacing the library doesn't come up over another screen.
    property bool checking: false

    function check(file) {
        backup.checking = true
        backup.library.inspectBackup(file)
    }

    Connections {
        target: backup.library
        function onBackupInspected(info) {
            if (!backup.checking) {
                backup.library.discardBackup()
                return
            }
            backup.checking = false
            if (!info.ok) {
                backup.showResult(false, qsTr("This file can't be restored: %1").arg(info.error))
                return
            }
            confirmRestore.info = info
            confirmRestore.open()
        }
        function onBackupFinished(ok, message) {
            backup.showResult(ok, message)
        }
        function onRestoreFinished(ok, message) {
            backup.showResult(ok, message)
        }
    }

    function showResult(ok, message) {
        result.ok = ok
        result.text = message
    }

    SettingsHeading {
        text: qsTr("Backup")
    }

    SettingsText {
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
            enabled: !backup.library.backupBusy
            onClicked: {
                backup.showResult(true, "")
                saveDialog.selectedFile = saveDialog.currentFolder + "/fezbeky-backup-"
                        + Qt.formatDate(new Date(), "yyyy-MM-dd") + ".db"
                saveDialog.open()
            }
        }
        Button {
            text: qsTr("Restore from a backup…")
            enabled: !backup.library.backupBusy
            onClicked: {
                backup.showResult(true, "")
                openDialog.open()
            }
        }
        BusyIndicator {
            Layout.preferredWidth: 24
            Layout.preferredHeight: 24
            running: backup.library.backupBusy
            visible: running
        }
    }

    Label {
        id: result
        property bool ok: true
        visible: text !== ""
        Layout.fillWidth: true
        wrapMode: Text.Wrap
        textFormat: Text.PlainText // it can name a file
        color: ok ? Theme.text : Theme.danger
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
        onAccepted: backup.library.backUp(selectedFile.toString(), withThumbnails.checked)
    }

    FileDialog {
        id: openDialog
        title: qsTr("Choose a backup to restore")
        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("Fezbeky backups (*.db)"), qsTr("All files (*)")]
        currentFolder: StandardPaths.writableLocation(StandardPaths.DocumentsLocation)
        onAccepted: backup.check(selectedFile.toString())
    }

    Dialog {
        id: confirmRestore
        objectName: "confirmRestore"

        property var info: ({})

        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(parent.width - 80, 560)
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
                textFormat: Text.PlainText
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

        onAccepted: backup.library.restoreBackup()
        onRejected: backup.library.discardBackup()
    }
}
