// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Fezbeky

// The name of a topic on the Settings page.
Label {
    property bool minor: false // a part of the topic above

    Layout.topMargin: minor ? Theme.gap : Theme.gap * 2
    font.pixelSize: minor ? 16 : 20
    font.bold: true
}
