// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Fezbeky

Dialog {
    id: editor

    required property LibraryService library
    required property LibraryModel model

    // 0 tags, 1 categories
    property int kind: 0
    property var targets: []
    property var choices: []

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(parent.width - 80, 420)
    height: Math.min(parent.height - 80, 520)
    modal: true
    title: (kind === 0 ? qsTr("Tags") : qsTr("Categories")) + " — " +
           (targets.length === 1 ? editor.model.titleOf(targets[0]) : qsTr("%1 videos").arg(targets.length))
    standardButtons: Dialog.Close

    function reload() {
        editor.choices = editor.model.labelChoices(kind, targets)
    }

    onAboutToShow: {
        targets = editor.model.targetIds()
        reload()
        newName.text = ""
        newName.forceActiveFocus()
    }

    Connections {
        target: editor.library
        function onLabelsChanged() {
            if (editor.opened)
                editor.reload()
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: Theme.gap

        RowLayout {
            Layout.fillWidth: true

            TextField {
                id: newName
                Layout.fillWidth: true
                placeholderText: editor.kind === 0 ? qsTr("New tag, e.g. beach") : qsTr("New category, e.g. Travel")
                onAccepted: add()
                function add() {
                    if (text.trim() === "")
                        return
                    editor.library.createLabel(editor.kind, text, editor.targets)
                    text = ""
                }
            }

            Button {
                text: qsTr("Add")
                enabled: newName.text.trim() !== ""
                onClicked: newName.add()
            }
        }

        ListView {
            id: choiceList
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: editor.choices
            ScrollBar.vertical: ScrollBar {}
            WheelScroll {
                view: choiceList
            }

            delegate: CheckDelegate {
                required property var modelData

                width: ListView.view.width
                text: modelData.name
                tristate: true
                checkState: modelData.having === 0 ? Qt.Unchecked
                            : modelData.having === modelData.of ? Qt.Checked : Qt.PartiallyChecked
                // A click on a partly applied label applies it to all of them.
                nextCheckState: function () {
                    return checkState === Qt.Checked ? Qt.Unchecked : Qt.Checked
                }
                // Not onToggled: a tristate box doesn't send it when nextCheckState changes it.
                onClicked: editor.library.setLabel(editor.targets, modelData.id, checkState === Qt.Checked)
            }
        }

        Label {
            visible: editor.choices.length === 0
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.dim
            text: editor.kind === 0 ? qsTr("No tags yet. Type one above and press Enter.")
                                    : qsTr("No categories yet. Type one above and press Enter.")
        }
    }
}
