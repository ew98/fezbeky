// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Fezbeky

// Above the library: search, grouping, thumbnail size and what the library is doing.
ToolBar {
    id: bar

    required property LibraryService library
    required property LibraryModel model
    required property AppSettings settings
    // Work going on elsewhere in the app. Empty if there is none.
    property string activity: ""

    // The keyboard goes back to the videos.
    signal done
    signal duplicatesRequested
    signal settingsRequested

    function startSearch() {
        search.forceActiveFocus()
    }

    background: Rectangle {
        color: Theme.panel
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: Theme.gap
        anchors.rightMargin: 4
        spacing: Theme.gap

        Label {
            text: Application.displayName
            font.pixelSize: 18
            font.bold: true
        }

        TextField {
            id: search
            // In a narrow window this, the slider and the status give way to the buttons.
            Layout.fillWidth: true
            Layout.preferredWidth: 260
            Layout.minimumWidth: 110
            Layout.maximumWidth: 260
            placeholderText: qsTr("Filter by name or folder")
            onTextChanged: bar.model.search = text
            Keys.onEscapePressed: {
                text = ""
                bar.done()
            }
            Keys.onDownPressed: bar.done()
        }

        Label {
            visible: bar.width >= 1000
            text: qsTr("Group by")
            color: Theme.dim
        }

        ComboBox {
            id: groupBox
            textRole: "text"
            valueRole: "value"
            model: [
                { value: "none", text: qsTr("None") },
                { value: "category", text: qsTr("Category") },
                { value: "tag", text: qsTr("Tag") },
                { value: "folder", text: qsTr("Folder") }
            ]
            Component.onCompleted: currentIndex = Math.max(0, indexOfValue(bar.settings.groupBy))
            onActivated: {
                bar.settings.groupBy = currentValue
                bar.model.groupBy = currentValue
                bar.done()
            }
            Accessible.name: qsTr("Group by")
            focusPolicy: Qt.NoFocus
        }

        Label {
            visible: bar.width >= 1000
            text: qsTr("Size")
            color: Theme.dim
        }

        AccentSlider {
            Layout.fillWidth: true
            Layout.preferredWidth: 120
            Layout.minimumWidth: 70
            Layout.maximumWidth: 120
            from: 140
            to: 420
            stepSize: 20
            value: bar.settings.tileWidth
            onMoved: bar.settings.tileWidth = value
            focusPolicy: Qt.NoFocus
            Accessible.name: qsTr("Thumbnail size")
        }

        Item {
            Layout.fillWidth: true
        }

        ToolButton {
            objectName: "activity"
            visible: bar.activity !== ""
            focusPolicy: Qt.NoFocus
            text: bar.activity
            ToolTip.visible: hovered
            ToolTip.text: qsTr("Open Duplicates")
            onClicked: bar.duplicatesRequested()
        }

        BusyIndicator {
            Layout.preferredWidth: 24
            Layout.preferredHeight: 24
            running: bar.library.busy
            visible: running
        }

        Label {
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.maximumWidth: implicitWidth
            elide: Text.ElideRight
            text: bar.model.videoCount === bar.model.totalCount
                  ? bar.library.status
                  : qsTr("%1 of %2").arg(bar.model.videoCount).arg(bar.model.totalCount)
            color: Theme.dim
        }

        ToolButton {
            objectName: "settingsButton"
            icon.source: "icons/settings.svg"
            icon.width: 22
            icon.height: 22
            Accessible.name: qsTr("Settings")
            ToolTip.visible: hovered
            ToolTip.text: qsTr("Settings")
            onClicked: bar.settingsRequested()
            focusPolicy: Qt.NoFocus
        }
    }
}
