// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import Fezbeky

// A box for typing a folder's path, with suggestions from the folders on disk as you type. The
// last part of the path is matched loosely: "vid" finds "Videos", "mvs" "My Videos".
// Up and Down choose a suggestion, Tab or Enter takes it, Esc closes the list. Enter with no
// suggestion chosen is the box's own accepted.
TextField {
    id: field

    readonly property alias suggestions: completer.suggestions
    readonly property bool suggesting: popup.visible
    property int chosen: -1

    function take(index) {
        field.text = completer.suggestions[index]
        field.cursorPosition = field.text.length
        // The list follows with what is inside the folder taken.
        completer.complete(field.text)
        field.chosen = -1
    }

    // Shows suggestions for the text as it is.
    function completeNow() {
        completer.complete(field.text)
    }

    function close() {
        completer.clear()
        field.chosen = -1
    }

    // Below the box, or above it if there is more room and the list needs it.
    function placeList() {
        const top = field.mapToItem(null, 0, 0).y
        const below = (field.Window.height || 0) - top - field.height - 4
        popup.above = popup.implicitHeight > below && top - 4 > below
        popup.height = Math.min(popup.implicitHeight, popup.above ? top - 4 : below)
    }

    selectByMouse: true
    onTextEdited: {
        field.chosen = -1
        completer.complete(field.text)
    }
    onActiveFocusChanged: if (!activeFocus) close()
    onAccepted: close()

    Keys.priority: Keys.BeforeItem
    Keys.onPressed: event => {
        if (!popup.visible)
            return
        const count = completer.suggestions.length
        if (event.key === Qt.Key_Down) {
            field.chosen = (field.chosen + 1) % count
            event.accepted = true
        } else if (event.key === Qt.Key_Up) {
            field.chosen = field.chosen <= 0 ? count - 1 : field.chosen - 1
            event.accepted = true
        } else if (event.key === Qt.Key_Tab) {
            field.take(Math.max(field.chosen, 0))
            event.accepted = true
        } else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && field.chosen >= 0) {
            field.take(field.chosen)
            event.accepted = true
        } else if (event.key === Qt.Key_Escape) {
            field.close()
            event.accepted = true
        }
    }

    PathCompleter {
        id: completer
    }

    Popup {
        id: popup
        objectName: "pathSuggestions"

        // Found on 2026-12-24: with the box low in the window, most of the list was outside it.
        property bool above: false

        y: above ? -height - 2 : field.height + 2
        width: field.width
        padding: 2
        visible: field.activeFocus && completer.suggestions.length > 0
        closePolicy: Popup.NoAutoClose // it follows the box; the box closes it
        focus: false
        onAboutToShow: field.placeList()
        onImplicitHeightChanged: if (visible) field.placeList()

        contentItem: ListView {
            id: list
            implicitHeight: contentHeight
            interactive: contentHeight > height
            clip: true
            model: completer.suggestions
            currentIndex: field.chosen

            delegate: ItemDelegate {
                id: suggestion

                required property int index
                required property string modelData

                objectName: "pathSuggestion"
                width: ListView.view.width
                highlighted: index === field.chosen
                focusPolicy: Qt.NoFocus
                onClicked: field.take(index)

                contentItem: Label {
                    // The folder's name, after where it is.
                    text: {
                        const path = suggestion.modelData.replace(/\/$/, "")
                        const cut = path.lastIndexOf("/")
                        return "<font color=\"" + Theme.dim + "\">" + field.escaped(path.slice(0, cut + 1))
                            + "</font>" + field.escaped(path.slice(cut + 1))
                    }
                    textFormat: Text.StyledText
                    elide: Text.ElideLeft
                }
            }
        }
    }

    function escaped(text) {
        return text.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;")
    }
}
