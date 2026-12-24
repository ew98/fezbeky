// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Fezbeky

// Files that are the same video, for the user to choose which of them go.
Rectangle {
    id: card

    required property var modelData // one of the finder's groups
    required property DuplicateFinder finder

    readonly property bool idle: finder.state === DuplicateFinder.Idle
    // With only one file left unticked, that one has to stay.
    readonly property int kept: modelData.copies.filter(copy => finder.selected.indexOf(copy.id) < 0).length

    height: content.implicitHeight + 2 * Theme.gap
    radius: 6
    color: Theme.panel

    ColumnLayout {
        id: content
        anchors.fill: parent
        anchors.margins: Theme.gap
        spacing: 2

        Label {
            Layout.fillWidth: true
            text: card.modelData.title
            textFormat: Text.PlainText
            elide: Text.ElideRight
            font.bold: true
        }
        Repeater {
            model: card.modelData.copies

            DuplicateFileRow {
                Layout.fillWidth: true
                ticked: card.finder.selected.indexOf(modelData.id) >= 0
                canTick: card.idle && (ticked || card.kept > 1)
                canPlay: card.idle
                onToggled: on => card.finder.setSelected(modelData.id, on)
                onPlay: card.finder.play(modelData.id)
            }
        }
    }
}
