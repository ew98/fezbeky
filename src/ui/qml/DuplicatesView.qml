// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Fezbeky

Rectangle {
    id: view

    required property DuplicateFinder finder

    signal closed

    readonly property bool idle: finder.state === DuplicateFinder.Idle
    readonly property int chosen: finder.selected.length

    color: Theme.window
    focus: visible
    onVisibleChanged: if (visible) forceActiveFocus()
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
                    focusPolicy: Qt.NoFocus
                    Accessible.name: qsTr("Back to library")
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Back to library (Esc)")
                    onClicked: view.closed()
                }

                Label {
                    text: qsTr("Duplicates")
                    font.pixelSize: 18
                    font.bold: true
                }

                Item {
                    Layout.fillWidth: true
                }
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.margins: 24
            Layout.bottomMargin: Theme.gap
            spacing: Theme.gap

            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.dim
                text: qsTr("Finds identical files, and other versions of a video: converted, smaller or cut shorter. Versions are found by comparing pictures from both videos, so check them before removing anything. “Might be alike” means too little changes in them to tell: play them to see. The first search can take a while: you can go back to the library meanwhile, and it waits while a video plays. Only drives that are connected now are searched.")
            }

            RowLayout {
                spacing: Theme.gap

                Button {
                    objectName: "searchButton"
                    visible: view.finder.state !== DuplicateFinder.Searching
                    enabled: view.idle
                    text: qsTr("Search for duplicates")
                    onClicked: view.finder.search()
                }
                Button {
                    visible: view.finder.state === DuplicateFinder.Searching
                    text: qsTr("Stop")
                    onClicked: view.finder.cancel()
                }
                ProgressBar {
                    palette.dark: Theme.accent // the filled part
                    Layout.preferredWidth: 240
                    visible: view.finder.state === DuplicateFinder.Searching
                    value: view.finder.progress
                }
                Label {
                    visible: !view.idle
                    color: Theme.dim
                    text: view.finder.state === DuplicateFinder.Moving
                          ? qsTr("Moving to the Trash…")
                          : qsTr("%1, %2%").arg(view.finder.step).arg(Math.floor(view.finder.progress * 100))
                }
                Label {
                    visible: view.idle && text !== ""
                    text: view.finder.summary
                }
            }

            RowLayout {
                spacing: Theme.gap

                Label {
                    text: qsTr("How alike")
                }
                AccentSlider {
                    objectName: "alikeSlider"
                    Layout.preferredWidth: 240
                    from: 30
                    to: 100
                    stepSize: 5
                    snapMode: Slider.SnapAlways
                    enabled: view.finder.state !== DuplicateFinder.Moving
                    value: view.finder.alike
                    onMoved: {
                        view.finder.alike = value
                        list.positionViewAtBeginning()
                    }
                    Accessible.name: qsTr("How alike videos must be, in percent")
                }
                Label {
                    text: view.finder.alike === 100 ? qsTr("Identical files only")
                                                    : qsTr("At least %1% the same, and those that might be").arg(view.finder.alike)
                }
            }

            Label {
                objectName: "message"
                Layout.fillWidth: true
                visible: text !== ""
                wrapMode: Text.Wrap
                color: Theme.warning
                textFormat: Text.PlainText // it can name files
                text: view.finder.message
            }
        }

        ListView {
            id: list
            objectName: "groups"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: 24
            clip: true
            spacing: Theme.gap
            boundsBehavior: Flickable.StopAtBounds
            model: []
            Component.onCompleted: showGroups()
            ScrollBar.vertical: ScrollBar {}
            WheelScroll {
                view: list
            }

            // A list given new contents goes to its top. This one stays where it was, by the first
            // group on the screen that hasn't changed: one that has can be listed elsewhere now.
            function showGroups() {
                const idsOf = group => group.copies.map(copy => copy.id).join()
                const atTop = contentY <= originY
                const top = indexAt(0, contentY + spacing)
                const seen = [] // the groups on the screen: their files, and how far down they are
                for (let i = top; i >= 0 && i < count && itemAtIndex(i); ++i)
                    seen.push({ids: idsOf(model[i]), y: itemAtIndex(i).y - contentY})

                model = view.finder.groups
                if (atTop || top < 0 || count === 0)
                    return
                const now = model.map(idsOf)
                const stayed = seen.find(group => now.includes(group.ids))
                positionViewAtIndex(stayed ? now.indexOf(stayed.ids) : Math.min(top, count - 1), ListView.Beginning)
                if (stayed)
                    contentY -= stayed.y
                returnToBounds()
            }

            Connections {
                target: view.finder
                function onGroupsChanged() {
                    list.showGroups()
                }
            }

            delegate: Rectangle {
                id: group

                required property var modelData
                // With only one file left unticked, that one has to stay.
                readonly property int kept: modelData.copies.filter(
                                                copy => view.finder.selected.indexOf(copy.id) < 0).length

                width: list.width - 24
                height: content.implicitHeight + 2 * Theme.gap
                radius: 6
                color: Theme.panel

                RowLayout {
                    id: content
                    anchors.fill: parent
                    anchors.margins: Theme.gap
                    spacing: Theme.gap

                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.alignment: Qt.AlignTop
                        spacing: 2

                        Label {
                            Layout.fillWidth: true
                            text: group.modelData.title
                            textFormat: Text.PlainText
                            elide: Text.ElideRight
                            font.bold: true
                        }
                        Repeater {
                            model: group.modelData.copies

                            RowLayout {
                                id: copy

                                required property var modelData
                                readonly property bool ticked: view.finder.selected.indexOf(modelData.id) >= 0

                                Layout.fillWidth: true
                                spacing: Theme.gap

                                CheckBox {
                                    objectName: "copy"
                                    palette.mid: "#8a9098" // the outline
                                    checked: copy.ticked
                                    enabled: view.idle && (copy.ticked || group.kept > 1)
                                    Accessible.name: qsTr("Move %1 in %2 to the Trash").arg(copy.modelData.name).arg(copy.modelData.folder)
                                    onToggled: view.finder.setSelected(copy.modelData.id, checked)
                                }
                                Rectangle {
                                    Layout.preferredWidth: 112
                                    Layout.preferredHeight: 63
                                    color: Theme.raised

                                    Image {
                                        anchors.fill: parent
                                        source: copy.modelData.poster
                                        sourceSize.width: 480
                                        fillMode: Image.PreserveAspectCrop
                                        asynchronous: true
                                    }
                                }
                                Button {
                                    objectName: "playCopy"
                                    enabled: view.idle
                                    focusPolicy: Qt.NoFocus
                                    icon.source: "icons/playw.svg"
                                    icon.width: 16
                                    icon.height: 16
                                    text: qsTr("Play")
                                    Accessible.name: qsTr("Play %1 in %2").arg(copy.modelData.name).arg(copy.modelData.folder)
                                    ToolTip.visible: hovered
                                    ToolTip.text: qsTr("Play this file to check it")
                                    onClicked: view.finder.play(copy.modelData.id)
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 0

                                    Label {
                                        Layout.fillWidth: true
                                        text: copy.modelData.name
                                        textFormat: Text.PlainText
                                        elide: Text.ElideMiddle
                                        font.strikeout: copy.ticked
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        text: copy.modelData.folder
                                        textFormat: Text.PlainText
                                        elide: Text.ElideMiddle
                                        color: Theme.dim
                                        font.pixelSize: 12
                                    }
                                    Label {
                                        Layout.fillWidth: true
                                        text: copy.modelData.details
                                        elide: Text.ElideRight
                                        color: Theme.dim
                                        font.pixelSize: 12
                                    }
                                }
                                Label {
                                    text: copy.modelData.match
                                    color: copy.modelData.identical ? Theme.text : Theme.accent
                                }
                                Label {
                                    Layout.preferredWidth: 60
                                    horizontalAlignment: Text.AlignRight
                                    text: copy.ticked ? qsTr("Trash") : qsTr("Keep")
                                    color: copy.ticked ? Theme.warning : Theme.dim
                                }
                            }
                        }
                    }
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: 56
            visible: view.finder.groups.length > 0
            color: Theme.panel

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 24
                anchors.rightMargin: 24
                spacing: Theme.gap

                Button {
                    objectName: "extrasButton"
                    enabled: view.idle && view.finder.groups.some(group => group.copies.some(copy => copy.identical))
                    text: qsTr("Tick identical copies")
                    onClicked: view.finder.selectExtras()
                }
                Button {
                    enabled: view.idle && view.chosen > 0
                    text: qsTr("Untick all")
                    onClicked: view.finder.clearSelection()
                }
                Item {
                    Layout.fillWidth: true
                }
                Label {
                    visible: view.chosen > 0
                    color: Theme.dim
                    text: view.chosen === 1 ? qsTr("1 file, %1").arg(view.finder.selectedSize)
                                            : qsTr("%1 files, %2").arg(view.chosen).arg(view.finder.selectedSize)
                }
                Button {
                    objectName: "trashButton"
                    enabled: view.idle && view.chosen > 0
                    text: qsTr("Move to Trash…")
                    onClicked: {
                        confirm.paths = view.finder.selectedPaths()
                        confirm.size = view.finder.selectedSize
                        confirm.alike = view.finder.selectedAlike()
                        confirm.open()
                    }
                }
            }
        }
    }

    Dialog {
        id: confirm
        objectName: "confirm"

        property var paths: []
        property string size
        property int alike: 0

        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(view.width - 80, 720)
        modal: true
        title: qsTr("Are you sure?")
        // So that pressing Enter without reading moves nothing.
        onOpened: cancelButton.forceActiveFocus()
        onClosed: view.forceActiveFocus()
        onAccepted: view.finder.moveSelectedToTrash()

        ColumnLayout {
            anchors.fill: parent
            spacing: Theme.gap

            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: confirm.paths.length === 1
                      ? qsTr("This file (%1) will be moved to the Trash:").arg(confirm.size)
                      : qsTr("These %1 files (%2) will be moved to the Trash:").arg(confirm.paths.length).arg(confirm.size)
            }
            ListView {
                id: pathList
                Layout.fillWidth: true
                Layout.preferredHeight: Math.min(contentHeight, 260)
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: confirm.paths
                ScrollBar.vertical: ScrollBar {}
                WheelScroll {
                    view: pathList
                }
                delegate: Label {
                    required property string modelData
                    width: pathList.width - 12
                    bottomPadding: 4
                    text: modelData
                    textFormat: Text.PlainText
                    wrapMode: Text.WrapAnywhere
                    font.pixelSize: 13
                }
            }
            Label {
                objectName: "alikeWarning"
                Layout.fillWidth: true
                visible: confirm.alike > 0
                wrapMode: Text.Wrap
                color: Theme.warning
                text: confirm.paths.length === 1
                      ? qsTr("It is not identical to a file that stays, only alike. Have you checked it?")
                      : confirm.alike === 1
                      ? qsTr("1 of them is not identical to a file that stays, only alike. Have you checked it?")
                      : qsTr("%1 of them are not identical to a file that stays, only alike. Have you checked them?").arg(confirm.alike)
            }
            Label {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                color: Theme.dim
                text: qsTr("At least one file of each group stays, and the tags and categories of the files that go are kept. You can restore the files from the Trash until you empty it.")
            }
        }

        footer: DialogButtonBox {
            Button {
                id: cancelButton
                objectName: "cancelButton"
                text: qsTr("Cancel")
                DialogButtonBox.buttonRole: DialogButtonBox.RejectRole
            }
            Button {
                objectName: "confirmButton"
                text: qsTr("Move to Trash")
                DialogButtonBox.buttonRole: DialogButtonBox.AcceptRole
            }
        }
    }
}
