// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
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

    Keys.onEscapePressed: view.closed()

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

                FolderSettings {
                    Layout.fillWidth: true
                    library: view.library
                    settings: view.settings
                }

                SettingsHeading {
                    minor: true
                    text: qsTr("Keeping up to date")
                }

                SettingsText {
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

                SettingsHeading {
                    text: qsTr("Moving videos to the Trash")
                }

                SettingsText {
                    text: qsTr("Otherwise Fezbeky never changes your video folders. When this is on, videos chosen in the library go to the Trash with the Delete key or Move to Trash in the right-click menu, after 5 seconds in which Undo takes them back. Only the file a video plays from is moved: other copies of it stay where they are. The Files app does the moving, and can put videos back from its Trash.")
                }

                CheckBox {
                    objectName: "allowTrash"
                    text: qsTr("Allow moving videos to the Trash")
                    checked: view.settings.trashAllowed
                    onClicked: view.settings.trashAllowed = checked
                }

                BackupSettings {
                    objectName: "backupSettings"
                    Layout.fillWidth: true
                    library: view.library
                }

                SettingsHeading {
                    text: qsTr("Log")
                }

                SettingsText {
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

                SettingsHeading {
                    text: qsTr("About")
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

                SettingsText {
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

    LicencesDialog {
        id: licences
        objectName: "licences"
        notices: view.notices
    }
}
