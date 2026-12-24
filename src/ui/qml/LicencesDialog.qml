// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import Fezbeky

// The licences of the libraries in the app.
Dialog {
    id: dialog

    required property LicenceNotices notices

    parent: Overlay.overlay
    anchors.centerIn: parent
    width: Math.min(parent.width - 80, 800)
    height: parent.height - 80
    modal: true
    title: qsTr("Licences of the included libraries")
    standardButtons: Dialog.Close
    onAboutToShow: if (list.count === 0) list.model = dialog.notices.lines()
    onOpened: list.forceActiveFocus()

    ListView {
        id: list
        objectName: "notices"
        anchors.fill: parent
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        WheelScroll {
            view: list
            step: list.height / 2 // it is very long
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
