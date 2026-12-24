// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Fezbeky

Dialog {
    id: editor

    required property LibraryService library
    required property LibraryModel model

    property int kind: LabelKind.Tag
    property var targets: []
    property var choices: []

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(parent.width - 80, 420)
    height: Math.min(parent.height - 80, 520)
    modal: true
    title: (kind === LabelKind.Tag ? qsTr("Tags") : qsTr("Categories")) + " — " +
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

    // The choices come from the model, so they are read again once the model has the change. The
    // library's labelsChanged comes before the model has it.
    Connections {
        target: editor.model
        function onRowsRebuilt() {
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
                placeholderText: editor.kind === LabelKind.Tag ? qsTr("New tag, e.g. beach") : qsTr("New category, e.g. Travel")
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
            objectName: "labelChoices"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: editor.choices
            ScrollBar.vertical: ScrollBar {}
            WheelScroll {
                view: choiceList
            }

            delegate: CheckDelegate {
                id: choice

                required property var modelData

                width: ListView.view.width
                text: modelData.name
                // Qt's own label would take "&" for the mark of a shortcut key and leave it out.
                contentItem: Label {
                    rightPadding: choice.indicator.width + choice.spacing
                    text: choice.text
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    verticalAlignment: Text.AlignVCenter
                }
                tristate: true
                checkState: stateOf(modelData)
                // A click on a partly applied label applies it to all of them.
                nextCheckState: function () {
                    return checkState === Qt.Checked ? Qt.Unchecked : Qt.Checked
                }
                // Not onToggled: a tristate box doesn't send it when nextCheckState changes it.
                onClicked: {
                    editor.library.setLabel(editor.targets, modelData.id, checkState === Qt.Checked)
                    // The click wrote checkState, which ends the binding above. The list can keep
                    // its rows when the dialog opens for other videos, so without the binding the
                    // box could go on showing this click instead of what those videos have.
                    checkState = Qt.binding(() => stateOf(modelData))
                }

                function stateOf(choice) {
                    return choice.having === 0 ? Qt.Unchecked
                         : choice.having === choice.of ? Qt.Checked : Qt.PartiallyChecked
                }
            }
        }

        Label {
            visible: editor.choices.length === 0
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.dim
            text: editor.kind === LabelKind.Tag ? qsTr("No tags yet. Type one above and press Enter.")
                                    : qsTr("No categories yet. Type one above and press Enter.")
        }
    }
}
