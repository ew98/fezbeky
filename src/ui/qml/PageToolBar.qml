// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Fezbeky

// The top of a page that is opened from the library: the way back, and the page's name.
ToolBar {
    id: toolBar

    required property string title

    signal back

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
            onClicked: toolBar.back()
        }

        Label {
            text: toolBar.title
            font.pixelSize: 18
            font.bold: true
        }

        Item {
            Layout.fillWidth: true
        }
    }
}
