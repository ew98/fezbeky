// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import Fezbeky

Rectangle {
    id: view

    required property PlayerController controller
    readonly property string backText: controller.previewPath !== "" ? qsTr("Back to duplicates") : qsTr("Back to library")
    property bool fullScreen: false

    signal closed
    signal fullScreenToggled

    readonly property bool controlsShown: controlsVisible || !controller.playing || controls.inUse
    property bool controlsVisible: true
    property bool clickCanBeUndone: false

    color: "black"
    onVisibleChanged: {
        if (visible) {
            video.forceActiveFocus()
            view.poke()
        }
    }

    function poke() {
        controlsVisible = true
        hideTimer.restart()
    }

    // Keypad keys with Num Lock off arrive as navigation keys with the keypad flag.
    readonly property var keypadDigits: ({
        [Qt.Key_Insert]: 0, [Qt.Key_End]: 1, [Qt.Key_Down]: 2, [Qt.Key_PageDown]: 3,
        [Qt.Key_Left]: 4, [Qt.Key_Clear]: 5, [Qt.Key_Right]: 6, [Qt.Key_Home]: 7,
        [Qt.Key_Up]: 8, [Qt.Key_PageUp]: 9
    })

    function handleKey(event) {
        const c = view.controller
        const keypad = event.modifiers & Qt.KeypadModifier
        const shift = event.modifiers & Qt.ShiftModifier
        const ctrl = event.modifiers & Qt.ControlModifier
        const repeat = event.isAutoRepeat
        if (event.key >= Qt.Key_0 && event.key <= Qt.Key_9 && !ctrl) {
            c.seekPercent((event.key - Qt.Key_0) * 10)
        } else if (keypad && view.keypadDigits[event.key] !== undefined) {
            c.seekPercent(view.keypadDigits[event.key] * 10)
        } else if (event.key === Qt.Key_Space || event.key === Qt.Key_K) {
            if (!repeat)
                c.togglePause()
        } else if (event.key === Qt.Key_Left || event.key === Qt.Key_Right) {
            const sign = event.key === Qt.Key_Left ? -1 : 1
            if (shift)
                c.seekRelative(sign * 1, true, repeat)
            else if (ctrl)
                c.seekRelative(sign * 60, false, repeat)
            else
                c.seekRelative(sign * 5, false, repeat)
        } else if (event.key === Qt.Key_Up) {
            c.changeVolume(5)
        } else if (event.key === Qt.Key_Down) {
            c.changeVolume(-5)
        } else if (event.key === Qt.Key_M) {
            if (!repeat)
                c.toggleMute()
        } else if (event.key === Qt.Key_Comma) {
            c.frameStep(-1)
        } else if (event.key === Qt.Key_Period) {
            c.frameStep(1)
        } else if (event.key === Qt.Key_BracketLeft) {
            c.changeSpeed(-1)
        } else if (event.key === Qt.Key_BracketRight) {
            c.changeSpeed(1)
        } else if (event.key === Qt.Key_S) {
            c.cycleSubtitles()
        } else if (event.key === Qt.Key_A) {
            c.cycleAudio()
        } else if (event.key === Qt.Key_PageUp || event.key === Qt.Key_PageDown) {
            c.jumpPicture(event.key === Qt.Key_PageUp ? -1 : 1)
            view.poke()
        } else if (event.key === Qt.Key_P) {
            if (!repeat)
                c.toggleStrip()
            view.poke()
        } else if (event.key === Qt.Key_F) {
            if (!repeat)
                view.fullScreenToggled()
        } else if (event.key === Qt.Key_Escape) {
            if (view.fullScreen)
                view.fullScreenToggled()
            else
                view.closed()
        } else if (event.key === Qt.Key_Backspace) {
            view.closed()
        } else if (event.key === Qt.Key_Question || (event.key === Qt.Key_Slash && shift)) {
            help.open()
        } else {
            return
        }
        event.accepted = true
    }

    VideoItem {
        id: video
        anchors.fill: parent
        focus: true
        player: view.controller.player
        onReady: (renderNode, card) => view.controller.videoReady(renderNode, card)
        Accessible.name: qsTr("Video")
        Keys.onPressed: event => view.handleKey(event)
        Keys.onReleased: event => {
            const arrow = event.key === Qt.Key_Left || event.key === Qt.Key_Right
            if (arrow && !event.isAutoRepeat && !(event.modifiers & Qt.KeypadModifier)) {
                view.controller.finishSeek()
                event.accepted = true
            }
        }
    }

    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton
        onPositionChanged: view.poke()
        onClicked: {
            video.forceActiveFocus()
            // At the end a click plays from the start, and that stays so.
            view.clickCanBeUndone = !view.controller.ended
            view.controller.togglePause()
        }
        // Found on 2026-12-24: the first click of the two has already paused the video, and it
        // stayed paused in full screen.
        onDoubleClicked: {
            if (view.clickCanBeUndone)
                view.controller.togglePause()
            view.clickCanBeUndone = false
            view.fullScreenToggled()
        }
        cursorShape: view.controlsShown ? Qt.ArrowCursor : Qt.BlankCursor
    }

    Timer {
        id: hideTimer
        interval: 2500
        onTriggered: view.controlsVisible = false
    }

    // Which of several copies is playing: they can all have the same name.
    Label {
        objectName: "previewPath"
        anchors.left: back.right
        anchors.leftMargin: 12
        anchors.verticalCenter: back.verticalCenter
        width: Math.min(implicitWidth, view.width - back.width - 60)
        visible: text !== "" && back.visible
        opacity: back.opacity
        text: view.controller.previewPath
        textFormat: Text.PlainText
        elide: Text.ElideMiddle
        color: "white"
        padding: 8
        background: Rectangle {
            color: "#c0000000"
            radius: 4
        }
    }

    RoundButton {
        id: back
        x: 16
        y: 16
        opacity: view.controlsShown ? 1 : 0
        visible: opacity > 0
        icon.source: "icons/back.svg"
        icon.width: 22
        icon.height: 22
        Accessible.name: view.backText
        ToolTip.visible: hovered
        ToolTip.text: view.backText + " (Esc)"
        onClicked: view.closed()
        focusPolicy: Qt.NoFocus
        Behavior on opacity {
            NumberAnimation {
                duration: 200
            }
        }
    }

    PlayerMessage {
        id: message
        anchors.horizontalCenter: parent.horizontalCenter
        y: 40
        progress: view.controller.duration > 0 ? view.controller.position / view.controller.duration : 0
    }

    Connections {
        target: view.controller
        function onNotice(text, showPosition) {
            message.show(text, showPosition)
        }
    }

    PlayerControls {
        id: controls
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        controller: view.controller
        opacity: view.controlsShown ? 1 : 0
        visible: opacity > 0
        onHelpRequested: help.open()
        onFullScreenToggled: view.fullScreenToggled()
        onSpeedMenuClosed: video.forceActiveFocus()
        Behavior on opacity {
            NumberAnimation {
                duration: 200
            }
        }
    }

    MouseBack {
        onBack: view.closed()
    }

    ShortcutHelp {
        id: help
        onClosed: video.forceActiveFocus()
    }

    Dialog {
        id: problemDialog
        objectName: "problemDialog"
        anchors.centerIn: parent
        width: Math.min(parent.width - 40, 440)
        modal: true
        // Found on 2026-12-24: Esc did nothing here, though it goes back everywhere else.
        closePolicy: Popup.CloseOnEscape
        onRejected: view.closed()
        visible: view.visible && view.controller.problem !== ""
        title: view.controller.fileName

        // Like the usual one, but a file name can hold "<" or "&".
        header: Label {
            objectName: "problemTitle"
            text: problemDialog.title
            textFormat: Text.PlainText
            elide: Text.ElideRight
            font.bold: true
            padding: 12
        }

        Label {
            width: parent.width
            wrapMode: Text.Wrap
            text: view.controller.problem
        }

        footer: DialogButtonBox {
            Button {
                text: qsTr("Try again")
                onClicked: view.controller.retry()
            }
            Button {
                text: view.backText
                onClicked: view.closed()
            }
        }
    }
}
