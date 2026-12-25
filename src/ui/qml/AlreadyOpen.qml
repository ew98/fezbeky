// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Fezbeky

// All that a second copy of the app shows, before it ends.
ApplicationWindow {
    id: message

    readonly property int fittingWidth: Math.ceil(content.implicitWidth) + 4 * Theme.gap
    readonly property int fittingHeight: Math.ceil(content.implicitHeight) + 4 * Theme.gap

    width: fittingWidth
    height: fittingHeight
    minimumWidth: fittingWidth
    maximumWidth: fittingWidth
    minimumHeight: fittingHeight
    maximumHeight: fittingHeight
    flags: Qt.Dialog
    visible: true
    title: Application.displayName
    color: Theme.window

    palette.button: Theme.raised
    palette.buttonText: Theme.text
    palette.windowText: Theme.text
    palette.highlight: Theme.accent
    palette.mid: Theme.raised

    Shortcut {
        sequences: ["Return", "Enter", "Escape"]
        onActivated: message.close()
    }

    ColumnLayout {
        id: content
        anchors.centerIn: parent
        spacing: 2 * Theme.gap

        Label {
            objectName: "alreadyOpenText"
            Layout.alignment: Qt.AlignHCenter
            text: qsTr("%1 is already open.").arg(Application.displayName)
        }

        Button {
            objectName: "alreadyOpenOk"
            Layout.alignment: Qt.AlignHCenter
            text: qsTr("OK")
            focus: true
            onClicked: message.close()
        }
    }
}
