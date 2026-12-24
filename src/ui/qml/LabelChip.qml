// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import Fezbeky

// The name of a tag or category in a small frame.
Label {
    id: chip

    property int kind: LabelKind.Tag

    textFormat: Text.PlainText
    font.pixelSize: 11
    color: Theme.text
    leftPadding: 6
    rightPadding: 6
    topPadding: 1
    bottomPadding: 1
    background: Rectangle {
        readonly property bool category: chip.kind === LabelKind.Category

        color: category ? "transparent" : "#3a4048"
        border.color: category ? Theme.accent : "transparent"
        border.width: category ? 1 : 0
        radius: category ? 3 : 8
    }
}
