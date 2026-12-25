// SPDX-License-Identifier: MIT
import QtQuick

// The mouse's back button does the same as a page's back arrow. To be placed over everything else on
// the page; all other buttons, the wheel and the pointer's shape go to what is below. An open dialog
// covers this, as it covers the arrow.
MouseArea {
    signal back

    objectName: "mouseBack"
    anchors.fill: parent
    acceptedButtons: Qt.BackButton
    onClicked: back()
}
