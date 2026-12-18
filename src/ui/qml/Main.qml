// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import Fezbeky

ApplicationWindow {
    id: window

    required property PlayerController controller
    required property LibraryService library
    required property LibraryModel model
    required property AppSettings settings

    property bool settingsOpen: false
    readonly property bool playing: controller.fileName !== ""

    width: 1280
    height: 800
    visible: true
    title: playing ? controller.fileName + " - " + Application.displayName : Application.displayName
    color: Theme.window

    palette.window: Theme.window
    palette.base: Theme.panel
    palette.alternateBase: Theme.raised
    palette.button: Theme.raised
    palette.text: Theme.text
    palette.windowText: Theme.text
    palette.buttonText: Theme.text
    palette.brightText: Theme.text
    palette.placeholderText: Theme.dim
    palette.highlight: Theme.accent
    palette.highlightedText: "white"
    palette.mid: Theme.raised
    palette.dark: "#15171a"
    palette.light: "#3a3f45"
    palette.toolTipBase: Theme.raised
    palette.toolTipText: Theme.text

    Shortcut {
        sequences: [StandardKey.Quit, "Ctrl+Q"]
        context: Qt.ApplicationShortcut
        onActivated: Qt.quit()
    }

    LibraryView {
        anchors.fill: parent
        visible: !window.playing && !window.settingsOpen
        library: window.library
        model: window.model
        settings: window.settings
        onSettingsRequested: window.settingsOpen = true
        onPlayRequested: videoId => {
            if (!window.model.play(videoId))
                window.showMessage(qsTr("“%1” can't be played right now: its drive isn't connected or the file is gone.").arg(window.model.titleOf(videoId)))
        }
    }

    SettingsView {
        anchors.fill: parent
        visible: window.settingsOpen && !window.playing
        library: window.library
        settings: window.settings
        onClosed: window.settingsOpen = false
    }

    PlayerView {
        anchors.fill: parent
        visible: window.playing
        controller: window.controller
        fullScreen: window.visibility === Window.FullScreen
        onFullScreenToggled: window.visibility = window.visibility === Window.FullScreen ? Window.Windowed : Window.FullScreen
        onClosed: {
            if (window.visibility === Window.FullScreen)
                window.visibility = Window.Windowed
            window.controller.close()
        }
    }

    function showMessage(text) {
        toast.text = text
        toast.opacity = 1
        toastTimer.restart()
    }

    Label {
        id: toast
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 32
        width: Math.min(implicitWidth, parent.width - 80)
        padding: 12
        wrapMode: Text.Wrap
        opacity: 0
        background: Rectangle {
            color: Theme.raised
            radius: 6
        }
        Behavior on opacity {
            NumberAnimation {
                duration: 200
            }
        }
        Timer {
            id: toastTimer
            interval: 5000
            onTriggered: toast.opacity = 0
        }
    }

    Label {
        anchors.centerIn: parent
        visible: window.library.problem !== ""
        width: parent.width * 0.6
        wrapMode: Text.Wrap
        text: window.library.problem
        color: Theme.danger
        padding: 20
        background: Rectangle {
            color: Theme.panel
        }
    }
}
