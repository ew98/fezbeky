// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import Fezbeky

// The bar at the bottom of the player: pictures, position, volume, speed and buttons.
Control {
    id: controls

    required property PlayerController controller
    // Whether someone is at it now, so that it mustn't be hidden.
    readonly property bool inUse: hovered || seekBar.pressed || volumeSlider.pressed || speedMenu.visible

    signal helpRequested
    signal fullScreenToggled
    signal speedMenuClosed

    hoverEnabled: true
    padding: 12
    topPadding: 28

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

        PictureStripView {
            Layout.fillWidth: true
            Layout.bottomMargin: 4
            controller: controls.controller
            visible: controls.controller.stripShown && count > 0
        }

        AccentSlider {
            id: seekBar
            focusPolicy: Qt.NoFocus
            Layout.fillWidth: true
            from: 0
            to: Math.max(controls.controller.duration, 0.001)
            Accessible.name: qsTr("Position")
            Binding on value {
                when: !seekBar.pressed
                value: controls.controller.position
            }
            onMoved: controls.controller.seekTo(value, false)
            onPressedChanged: if (!pressed) controls.controller.seekTo(value, true)
        }

        RowLayout {
            spacing: 8

            ToolButton {
                objectName: "playButton"
                readonly property string purpose: controls.controller.ended ? qsTr("Replay")
                                                 : controls.controller.playing ? qsTr("Pause") : qsTr("Play")
                icon.source: controls.controller.ended ? "icons/replay.svg"
                             : controls.controller.playing ? "icons/pause.svg" : "icons/playw.svg"
                icon.width: 26
                icon.height: 26
                focusPolicy: Qt.NoFocus
                Accessible.name: purpose
                ToolTip.visible: hovered
                ToolTip.text: purpose + " (Space)"
                onClicked: controls.controller.togglePause()
            }

            Label {
                text: controls.controller.timeText(seekBar.pressed ? seekBar.value : controls.controller.position) + " / " + controls.controller.timeText(controls.controller.duration)
                color: "white"
                font.features: { "tnum": 1 }
            }

            Item {
                Layout.fillWidth: true
            }

            ToolButton {
                icon.source: controls.controller.muted || controls.controller.volume === 0 ? "icons/muted.svg" : "icons/volume.svg"
                icon.width: 22
                icon.height: 22
                focusPolicy: Qt.NoFocus
                Accessible.name: qsTr("Mute")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Mute (M)")
                onClicked: controls.controller.toggleMute()
            }

            AccentSlider {
                id: volumeSlider
                focusPolicy: Qt.NoFocus
                Layout.preferredWidth: 110
                from: 0
                to: controls.controller.maxVolume
                stepSize: 1
                Accessible.name: qsTr("Volume")
                Binding on value {
                    when: !volumeSlider.pressed
                    value: controls.controller.muted ? 0 : controls.controller.volume
                }
                onMoved: controls.controller.setVolume(Math.round(value))
            }

            ToolButton {
                id: speedButton
                objectName: "speedButton"
                // As wide as the longest, so that nothing beside it moves.
                Layout.preferredWidth: widestSpeed.width + 20
                text: controls.controller.speed + "×"
                palette.buttonText: controls.controller.speed === 1 ? "white" : Theme.warning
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
                    onClosed: controls.speedMenuClosed()

                    Instantiator {
                        model: controls.controller.speeds
                        delegate: MenuItem {
                            required property double modelData
                            text: modelData + "×"
                            checkable: true
                            autoExclusive: true
                            checked: modelData === controls.controller.speed
                            onTriggered: controls.controller.setSpeed(modelData)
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
                opacity: controls.controller.stripShown ? 1 : 0.5
                focusPolicy: Qt.NoFocus
                Accessible.name: controls.controller.stripShown ? qsTr("Hide pictures") : qsTr("Show pictures")
                ToolTip.visible: hovered
                ToolTip.text: (controls.controller.stripShown ? qsTr("Hide pictures") : qsTr("Show pictures")) + " (P)"
                onClicked: controls.controller.toggleStrip()
            }

            ToolButton {
                icon.source: "icons/help.svg"
                icon.width: 22
                icon.height: 22
                focusPolicy: Qt.NoFocus
                Accessible.name: qsTr("Keyboard shortcuts")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Keyboard shortcuts (?)")
                onClicked: controls.helpRequested()
            }

            ToolButton {
                icon.source: "icons/fullscreen.svg"
                icon.width: 22
                icon.height: 22
                focusPolicy: Qt.NoFocus
                Accessible.name: qsTr("Full screen")
                ToolTip.visible: hovered
                ToolTip.text: qsTr("Full screen (F)")
                onClicked: controls.fullScreenToggled()
            }
        }
    }
}
