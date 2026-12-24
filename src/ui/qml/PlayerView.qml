// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Fezbeky

Rectangle {
    id: view

    required property PlayerController controller
    readonly property string backText: controller.previewPath !== "" ? qsTr("Back to duplicates") : qsTr("Back to library")
    property bool fullScreen: false

    signal closed
    signal fullScreenToggled

    readonly property bool controlsShown: controlsVisible || !controller.playing || seekBar.pressed
                                          || volumeSlider.pressed || bar.hovered || speedMenu.visible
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

    function clock(seconds) {
        const total = Math.max(0, Math.floor(seconds))
        const h = Math.floor(total / 3600)
        const m = Math.floor(total / 60) % 60
        const s = total % 60
        const pad = n => (n < 10 ? "0" : "") + n
        return h > 0 ? h + ":" + pad(m) + ":" + pad(s) : m + ":" + pad(s)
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

    // A brief message after each command, like "1:23 / 5:00" or "Volume 40%".
    Rectangle {
        id: osd
        anchors.horizontalCenter: parent.horizontalCenter
        y: 40
        width: Math.max(osdText.implicitWidth + 32, osdBar.visible ? 260 : 0)
        height: osdColumn.implicitHeight + 20
        radius: 8
        color: "#cc000000"
        opacity: 0
        visible: opacity > 0

        Column {
            id: osdColumn
            anchors.centerIn: parent
            spacing: 8

            Label {
                id: osdText
                anchors.horizontalCenter: parent.horizontalCenter
                font.pixelSize: 20
                textFormat: Text.PlainText // it can hold a track's title, from the file
                color: "white"
            }

            Rectangle {
                id: osdBar
                width: osd.width - 32
                height: 4
                radius: 2
                color: "#55ffffff"

                Rectangle {
                    width: view.controller.duration > 0 ? parent.width * view.controller.position / view.controller.duration : 0
                    height: parent.height
                    radius: 2
                    color: Theme.accent
                }
            }
        }

        Behavior on opacity {
            NumberAnimation {
                duration: 150
            }
        }

        Timer {
            id: osdTimer
            interval: 1200
            onTriggered: osd.opacity = 0
        }

        Connections {
            target: view.controller
            function onNotice(text, showPosition) {
                osdText.text = text
                osdBar.visible = showPosition
                osd.opacity = 1
                osdTimer.restart()
            }
        }
    }

    Control {
        id: bar
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        opacity: view.controlsShown ? 1 : 0
        visible: opacity > 0
        hoverEnabled: true
        padding: 12
        topPadding: 28
        Behavior on opacity {
            NumberAnimation {
                duration: 200
            }
        }

        background: Rectangle {
            gradient: Gradient {
                GradientStop {
                    position: 0
                    color: "#00000000"
                }
                GradientStop {
                    position: 1
                    color: "#dd000000"
                }
            }
        }

        contentItem: ColumnLayout {
            spacing: 4

            // Pictures from the whole video, to find a moment by eye.
            ListView {
                id: strip
                objectName: "strip"
                Layout.fillWidth: true
                Layout.preferredHeight: 76
                Layout.bottomMargin: 4
                visible: view.controller.stripShown && count > 0
                orientation: ListView.Horizontal
                spacing: 6
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                model: view.controller.strip

                function follow() {
                    // Not while someone is looking through it.
                    if (!stripHover.hovered && view.controller.stripIndex >= 0)
                        positionViewAtIndex(view.controller.stripIndex, ListView.Center)
                }

                onCountChanged: Qt.callLater(follow)
                onVisibleChanged: Qt.callLater(follow)
                onWidthChanged: Qt.callLater(follow)
                Connections {
                    target: view.controller
                    function onStripIndexChanged() {
                        strip.follow()
                    }
                }
                HoverHandler {
                    id: stripHover
                }
                WheelHandler {
                    target: null
                    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                    onWheel: event => {
                        const pixels = event.pixelDelta.x !== 0 ? event.pixelDelta.x : event.pixelDelta.y
                        const notches = event.angleDelta.y !== 0 ? event.angleDelta.y : event.angleDelta.x
                        const dx = pixels !== 0 ? pixels : notches / 120 * 252
                        const last = Math.max(strip.originX, strip.originX + strip.contentWidth - strip.width)
                        strip.contentX = Math.min(last, Math.max(strip.originX, strip.contentX - dx))
                        event.accepted = true
                    }
                }

                delegate: Rectangle {
                    id: picture

                    required property var modelData
                    required property int index
                    readonly property bool current: index === view.controller.stripIndex

                    width: 120
                    height: 76
                    color: "#c0000000"
                    border.width: current || pictureArea.containsMouse ? 2 : 0
                    border.color: current ? Theme.accent : "#a0ffffff"

                    Image {
                        anchors.fill: parent
                        anchors.margins: 3
                        source: picture.modelData.source
                        asynchronous: true
                        fillMode: Image.PreserveAspectFit
                    }
                    Label {
                        anchors.right: parent.right
                        anchors.bottom: parent.bottom
                        anchors.margins: 4
                        leftPadding: 4
                        rightPadding: 4
                        text: view.clock(picture.modelData.seconds)
                        font.pixelSize: 11
                        color: "white"
                        background: Rectangle {
                            color: "#b0000000"
                            radius: 3
                        }
                    }
                    MouseArea {
                        id: pictureArea
                        anchors.fill: parent
                        hoverEnabled: true
                        Accessible.role: Accessible.Button
                        Accessible.name: qsTr("Go to %1").arg(view.clock(picture.modelData.seconds))
                        onClicked: view.controller.seekTo(picture.modelData.seconds, true)
                    }
                }
            }

            AccentSlider {
                id: seekBar
                focusPolicy: Qt.NoFocus
                Layout.fillWidth: true
                from: 0
                to: Math.max(view.controller.duration, 0.001)
                Accessible.name: qsTr("Position")
                Binding on value {
                    when: !seekBar.pressed
                    value: view.controller.position
                }
                onMoved: view.controller.seekTo(value, false)
                onPressedChanged: if (!pressed) view.controller.seekTo(value, true)
            }

            RowLayout {
                spacing: 8

                ToolButton {
                    objectName: "playButton"
                    readonly property string purpose: view.controller.ended ? qsTr("Replay")
                                                     : view.controller.playing ? qsTr("Pause") : qsTr("Play")
                    icon.source: view.controller.ended ? "icons/replay.svg"
                                 : view.controller.playing ? "icons/pause.svg" : "icons/playw.svg"
                    icon.width: 26
                    icon.height: 26
                    focusPolicy: Qt.NoFocus
                    Accessible.name: purpose
                    ToolTip.visible: hovered
                    ToolTip.text: purpose + " (Space)"
                    onClicked: view.controller.togglePause()
                }

                Label {
                    text: view.clock(seekBar.pressed ? seekBar.value : view.controller.position) + " / " + view.clock(view.controller.duration)
                    color: "white"
                    font.features: { "tnum": 1 }
                }

                Item {
                    Layout.fillWidth: true
                }

                ToolButton {
                    icon.source: view.controller.muted || view.controller.volume === 0 ? "icons/muted.svg" : "icons/volume.svg"
                    icon.width: 22
                    icon.height: 22
                    focusPolicy: Qt.NoFocus
                    Accessible.name: qsTr("Mute")
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Mute (M)")
                    onClicked: view.controller.toggleMute()
                }

                AccentSlider {
                    id: volumeSlider
                    focusPolicy: Qt.NoFocus
                    Layout.preferredWidth: 110
                    from: 0
                    to: view.controller.maxVolume
                    stepSize: 1
                    Accessible.name: qsTr("Volume")
                    Binding on value {
                        when: !volumeSlider.pressed
                        value: view.controller.muted ? 0 : view.controller.volume
                    }
                    onMoved: view.controller.setVolume(Math.round(value))
                }

                ToolButton {
                    id: speedButton
                    objectName: "speedButton"
                    // As wide as the longest, so that nothing beside it moves.
                    Layout.preferredWidth: widestSpeed.width + 20
                    text: view.controller.speed + "×"
                    palette.buttonText: view.controller.speed === 1 ? "white" : Theme.warning
                    focusPolicy: Qt.NoFocus
                    Accessible.name: qsTr("Speed %1").arg(text)
                    ToolTip.visible: hovered && !speedMenu.visible
                    ToolTip.text: qsTr("Speed ([ and ])")
                    onClicked: speedMenu.popup(speedButton, 0, -speedMenu.height)

                    TextMetrics {
                        id: widestSpeed
                        font: speedButton.font
                        text: "0.25×"
                    }

                    Menu {
                        id: speedMenu
                        objectName: "speedMenu"
                        width: 100
                        // A click beside it only closes it, and doesn't pause the video.
                        modal: true
                        dim: false
                        onClosed: video.forceActiveFocus()

                        Instantiator {
                            model: view.controller.speeds
                            delegate: MenuItem {
                                required property double modelData
                                text: modelData + "×"
                                checkable: true
                                autoExclusive: true
                                checked: modelData === view.controller.speed
                                onTriggered: view.controller.setSpeed(modelData)
                            }
                            onObjectAdded: (index, item) => speedMenu.insertItem(index, item)
                            onObjectRemoved: (index, item) => speedMenu.removeItem(item)
                        }
                    }
                }

                ToolButton {
                    objectName: "stripButton"
                    icon.source: "icons/strip.svg"
                    icon.width: 22
                    icon.height: 22
                    opacity: view.controller.stripShown ? 1 : 0.5
                    focusPolicy: Qt.NoFocus
                    Accessible.name: view.controller.stripShown ? qsTr("Hide pictures") : qsTr("Show pictures")
                    ToolTip.visible: hovered
                    ToolTip.text: (view.controller.stripShown ? qsTr("Hide pictures") : qsTr("Show pictures")) + " (P)"
                    onClicked: view.controller.toggleStrip()
                }

                ToolButton {
                    icon.source: "icons/help.svg"
                    icon.width: 22
                    icon.height: 22
                    focusPolicy: Qt.NoFocus
                    Accessible.name: qsTr("Keyboard shortcuts")
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Keyboard shortcuts (?)")
                    onClicked: help.open()
                }

                ToolButton {
                    icon.source: "icons/fullscreen.svg"
                    icon.width: 22
                    icon.height: 22
                    focusPolicy: Qt.NoFocus
                    Accessible.name: qsTr("Full screen")
                    ToolTip.visible: hovered
                    ToolTip.text: qsTr("Full screen (F)")
                    onClicked: view.fullScreenToggled()
                }
            }
        }
    }

    Popup {
        id: help
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        padding: 20
        onClosed: video.forceActiveFocus()

        readonly property var rows: [
            ["Space, K", qsTr("Play / pause, or replay at the end")],
            ["← / →", qsTr("Back / forward 5 s (hold to keep going)")],
            ["Shift+← / →", qsTr("Back / forward 1 s")],
            ["Ctrl+← / →", qsTr("Back / forward 60 s")],
            ["0 – 9", qsTr("Jump to 0% – 90% (keypad or top row)")],
            ["PageUp / PageDown", qsTr("Previous / next picture of the strip")],
            ["P", qsTr("Show or hide the picture strip")],
            ["↑ / ↓", qsTr("Volume up / down")],
            ["M", qsTr("Mute")],
            [", / .", qsTr("Previous / next frame")],
            ["[ / ]", qsTr("Slower / faster")],
            ["S / A", qsTr("Next subtitle / audio track")],
            ["F, double-click", qsTr("Full screen")],
            ["Esc", qsTr("Leave full screen, then go back")],
            ["?", qsTr("This list")]
        ]

        background: Rectangle {
            color: Theme.panel
            radius: 8
        }

        contentItem: GridLayout {
            columns: 2
            columnSpacing: 24
            rowSpacing: 8

            Label {
                Layout.columnSpan: 2
                Layout.bottomMargin: 8
                text: qsTr("Keyboard shortcuts")
                font.pixelSize: 18
                font.bold: true
            }

            Repeater {
                model: help.rows.length * 2

                Label {
                    required property int index
                    text: help.rows[Math.floor(index / 2)][index % 2]
                    font.bold: index % 2 === 0
                    color: index % 2 === 0 ? Theme.accent : Theme.text
                }
            }
        }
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
