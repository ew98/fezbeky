// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Fezbeky

Rectangle {
    id: sidebar

    required property LibraryService library
    required property LibraryModel model

    signal filterChosen
    signal duplicatesRequested
    signal trashRequested

    color: Theme.panel

    function choose(id) {
        sidebar.model.filterLabel = id
        sidebar.filterChosen()
    }

    component Entry: ItemDelegate {
        id: entry

        property var labelId: 0
        property int count: -1
        property bool editable: false
        property bool category: false
        // A hidden tag leaves its videos out of every view except its own. A hidden category does too,
        // except for videos that are also in a category that is shown.
        readonly property bool labelHidden: editable && sidebar.model.hiddenLabels.indexOf(labelId) >= 0

        width: ListView.view ? ListView.view.width : parent.width
        highlighted: sidebar.model.filterLabel === labelId
        focusPolicy: Qt.NoFocus
        leftPadding: 16
        rightPadding: 6
        topPadding: 7
        bottomPadding: 7
        onClicked: sidebar.choose(labelId)

        contentItem: RowLayout {
            Label {
                Layout.fillWidth: true
                // Room for the eye button, so that the row keeps its height when the button appears.
                Layout.minimumHeight: 27
                verticalAlignment: Text.AlignVCenter
                text: entry.text
                elide: Text.ElideRight
                color: entry.labelHidden ? Theme.dim : Theme.text
                font.strikeout: entry.labelHidden
            }
            Label {
                objectName: "count"
                visible: entry.count >= 0
                text: entry.count
                color: Theme.dim
            }
            // Keeps its place without the eye, so that all counts end at the same line.
            Item {
                Layout.preferredWidth: 26
                Layout.preferredHeight: 26

                ToolButton {
                    objectName: "eye"
                    anchors.fill: parent
                    visible: entry.editable && (entry.hovered || hovered || entry.labelHidden)
                    padding: 4
                    focusPolicy: Qt.NoFocus
                    icon.source: entry.labelHidden ? "icons/eyeoff.svg" : "icons/eye.svg"
                    icon.width: 16
                    icon.height: 16
                    opacity: entry.labelHidden ? 1 : 0.7
                    Accessible.name: entry.labelHidden ? qsTr("Show “%1”").arg(entry.text)
                                                       : qsTr("Hide “%1”").arg(entry.text)
                    ToolTip.visible: hovered
                    ToolTip.text: entry.labelHidden ? qsTr("Hidden. Click to show again.")
                                  : entry.category ? qsTr("Hide this category. Videos also in a shown category stay visible.")
                                                   : qsTr("Hide all videos with this tag")
                    onClicked: sidebar.model.setLabelHidden(entry.labelId, !entry.labelHidden)
                }
            }
        }

        TapHandler {
            acceptedButtons: Qt.RightButton
            enabled: entry.editable
            onTapped: {
                labelMenu.labelId = entry.labelId
                labelMenu.labelName = entry.text
                labelMenu.labelHidden = entry.labelHidden
                labelMenu.category = entry.category
                labelMenu.popup()
            }
        }
    }

    component SmallButton: Button {
        flat: true
        focusPolicy: Qt.NoFocus
        font.pixelSize: 12
        leftPadding: 8
        rightPadding: 8
        // No wider than its text, which leaves room for the number of hidden videos.
        implicitWidth: implicitContentWidth + leftPadding + rightPadding
        opacity: enabled ? 1 : 0.4
        ToolTip.visible: hovered
        ToolTip.delay: 700
    }

    component Heading: Label {
        leftPadding: 16
        topPadding: 16
        bottomPadding: 4
        font.pixelSize: 12
        font.bold: true
        color: Theme.dim
    }

    ScrollView {
        id: scroll
        anchors.fill: parent
        contentWidth: availableWidth

        WheelScroll {
            view: scroll.contentItem as Flickable
        }

        Column {
            width: parent.width
            topPadding: 8

            Entry {
                width: parent.width
                text: qsTr("All videos")
                labelId: 0
                count: sidebar.model.totalCount
            }

            // Always here, so that the list doesn't move under the mouse when something is hidden.
            RowLayout {
                id: hiding
                visible: sidebar.library.labels.length > 0
                width: parent.width
                spacing: 0

                readonly property var hiddenLabels: sidebar.model.hiddenLabels

                Label {
                    objectName: "hiddenCount"
                    Layout.fillWidth: true
                    leftPadding: 16
                    font.pixelSize: 12
                    color: Theme.dim
                    elide: Text.ElideRight
                    text: sidebar.model.hiddenCount > 0 ? qsTr("%1 hidden").arg(sidebar.model.hiddenCount) : ""
                }
                SmallButton {
                    objectName: "hideAll"
                    enabled: sidebar.library.labels.some(label => hiding.hiddenLabels.indexOf(label.id) < 0)
                    text: qsTr("Hide all")
                    ToolTip.text: qsTr("Hide every category and tag. Videos without any stay visible.")
                    onClicked: sidebar.model.hideAllLabels()
                }
                SmallButton {
                    objectName: "showAll"
                    enabled: hiding.hiddenLabels.length > 0
                    text: qsTr("Show all")
                    ToolTip.text: qsTr("Show every category and tag again")
                    onClicked: sidebar.model.showAllLabels()
                }
            }

            Heading {
                text: qsTr("CATEGORIES")
            }

            Repeater {
                model: sidebar.library.labels.filter(label => label.kind === LabelKind.Category)

                Entry {
                    required property var modelData
                    width: parent.width
                    text: modelData.name
                    labelId: modelData.id
                    count: modelData.count
                    editable: true
                    category: true
                }
            }

            Label {
                visible: !sidebar.library.labels.some(label => label.kind === LabelKind.Category)
                leftPadding: 16
                width: parent.width
                wrapMode: Text.Wrap
                color: Theme.dim
                font.pixelSize: 12
                text: qsTr("Select videos and press C to add categories.")
            }

            Heading {
                text: qsTr("TAGS")
            }

            Repeater {
                model: sidebar.library.labels.filter(label => label.kind === LabelKind.Tag)

                Entry {
                    required property var modelData
                    width: parent.width
                    text: modelData.name
                    labelId: modelData.id
                    count: modelData.count
                    editable: true
                }
            }

            Label {
                visible: !sidebar.library.labels.some(label => label.kind === LabelKind.Tag)
                leftPadding: 16
                width: parent.width
                wrapMode: Text.Wrap
                color: Theme.dim
                font.pixelSize: 12
                text: qsTr("Select videos and press T to add tags.")
            }

            Heading {
                text: qsTr("TOOLS")
            }

            ItemDelegate {
                objectName: "duplicatesEntry"
                width: parent.width
                leftPadding: 16
                focusPolicy: Qt.NoFocus
                text: qsTr("Duplicates…")
                onClicked: sidebar.duplicatesRequested()
            }

            ItemDelegate {
                objectName: "trashEntry"
                width: parent.width
                leftPadding: 16
                focusPolicy: Qt.NoFocus
                text: qsTr("Open Trash in Files")
                onClicked: sidebar.trashRequested()
            }
        }
    }

    Menu {
        id: labelMenu
        objectName: "labelMenu"

        property var labelId: 0
        property string labelName
        property bool labelHidden: false
        property bool category: false

        MenuItem {
            text: labelMenu.category ? (labelMenu.labelHidden ? qsTr("Show this category") : qsTr("Hide this category"))
                                     : (labelMenu.labelHidden ? qsTr("Show this tag") : qsTr("Hide this tag"))
            onTriggered: sidebar.model.setLabelHidden(labelMenu.labelId, !labelMenu.labelHidden)
        }
        MenuSeparator {}
        MenuItem {
            text: qsTr("Rename…")
            onTriggered: {
                renameField.text = labelMenu.labelName
                renameDialog.open()
            }
        }
        MenuItem {
            text: qsTr("Delete")
            onTriggered: deleteDialog.open()
        }
    }

    Dialog {
        id: renameDialog
        objectName: "renameDialog"
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Rename “%1”").arg(labelMenu.labelName)
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: renameField.forceActiveFocus()
        onAccepted: sidebar.library.renameLabel(labelMenu.labelId, renameField.text)

        readonly property bool nameTaken: sidebar.library.isLabelNameTaken(labelMenu.labelId, renameField.text)
        readonly property bool acceptable: renameField.text.trim() !== "" && !nameTaken
        onAcceptableChanged: allowOk()
        Component.onCompleted: allowOk()

        function allowOk() {
            standardButton(Dialog.Ok).enabled = acceptable
        }

        Column {
            spacing: 6

            TextField {
                id: renameField
                objectName: "renameField"
                width: 300
                onAccepted: if (renameDialog.acceptable) renameDialog.accept()
            }
            // Keeps its place while empty, so the dialog doesn't change its size during typing.
            Item {
                width: 300
                height: takenNote.implicitHeight

                Label {
                    id: takenNote
                    objectName: "nameTaken"
                    visible: renameDialog.nameTaken
                    color: Theme.warning
                    text: labelMenu.category ? qsTr("There is already a category with this name.")
                                             : qsTr("There is already a tag with this name.")
                }
            }
        }
    }

    Dialog {
        id: deleteDialog
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        title: qsTr("Delete “%1”?").arg(labelMenu.labelName)
        standardButtons: Dialog.Ok | Dialog.Cancel
        onAccepted: {
            if (sidebar.model.filterLabel === labelMenu.labelId)
                sidebar.choose(0)
            sidebar.library.deleteLabel(labelMenu.labelId)
        }

        Label {
            width: 320
            wrapMode: Text.Wrap
            text: qsTr("It is removed from every video. The videos themselves are not affected.")
        }
    }
}
