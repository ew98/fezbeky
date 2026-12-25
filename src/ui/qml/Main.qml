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
    required property LogFolder logs
    required property LicenceNotices notices

    required property DuplicateFinder duplicates
    required property VideoTrash trash

    property bool settingsOpen: false
    property bool duplicatesOpen: false
    readonly property bool playing: controller.fileName !== ""

    required property var about
    required property size startSize
    required property bool startMaximized

    width: startSize.width
    height: startSize.height
    visibility: startMaximized ? Window.Maximized : Window.Windowed
    title: playing ? controller.fileName + " - " + Application.displayName : Application.displayName
    color: Theme.window

    palette.window: Theme.window
    palette.base: Theme.panel
    palette.alternateBase: Theme.raised
    palette.button: Theme.raised
    palette.text: Theme.text
    palette.windowText: Theme.text
    // Found on 2026-12-24: buttons that couldn't be used looked like the others. Each state is named,
    // because "palette.buttonText: Theme.text" is evaluated last and sets the colour for all of them.
    palette.active.buttonText: Theme.text
    palette.active.brightText: Theme.text
    palette.inactive.buttonText: Theme.text
    palette.inactive.brightText: Theme.text
    palette.disabled.buttonText: Theme.disabled
    palette.disabled.brightText: Theme.disabled
    palette.placeholderText: Theme.dim
    palette.highlight: Theme.accent
    palette.highlightedText: "white"
    palette.mid: Theme.raised
    palette.dark: "#15171a"
    palette.light: "#3a3f45"
    palette.toolTipBase: Theme.raised
    palette.toolTipText: Theme.text

    Shortcut {
        sequence: "Ctrl+Q" // StandardKey.Quit is the same keys, and both together are ambiguous
        context: Qt.ApplicationShortcut
        onActivated: Qt.quit()
    }

    LibraryView {
        anchors.fill: parent
        visible: !window.playing && !window.settingsOpen && !window.duplicatesOpen
        library: window.library
        model: window.model
        settings: window.settings
        trash: window.trash
        activity: window.duplicates.state === DuplicateFinder.Searching
                  ? qsTr("Finding duplicates: %1%").arg(Math.floor(window.duplicates.progress * 100)) : ""
        onSettingsRequested: window.settingsOpen = true
        onDuplicatesRequested: window.duplicatesOpen = true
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
        about: window.about
        logs: window.logs
        notices: window.notices
        onClosed: window.settingsOpen = false
    }

    DuplicatesView {
        anchors.fill: parent
        visible: window.duplicatesOpen && !window.settingsOpen && !window.playing
        finder: window.duplicates
        onClosed: window.duplicatesOpen = false
    }

    PlayerView {
        anchors.fill: parent
        visible: window.playing
        controller: window.controller
        fullScreen: window.visibility === Window.FullScreen
        onFullScreenToggled: {
            if (window.visibility === Window.FullScreen) {
                window.visibility = window.beforeFullScreen
            } else {
                window.beforeFullScreen = window.visibility
                window.visibility = Window.FullScreen
            }
        }
        onClosed: {
            if (window.visibility === Window.FullScreen)
                window.visibility = window.beforeFullScreen
            window.controller.close()
        }
    }

    property int beforeFullScreen: Window.Windowed

    // The size to open with next time. Saved once it has settled: while the window is maximized or
    // restored, its size and its state change one after the other.
    function saveWindow() {
        if (visibility === Window.Windowed) {
            settings.saveWindowSize(width, height)
            settings.saveWindowMaximized(false)
        } else if (visibility === Window.Maximized) {
            settings.saveWindowMaximized(true)
        }
    }
    onWidthChanged: windowSettled.restart()
    onHeightChanged: windowSettled.restart()
    onVisibilityChanged: windowSettled.restart()
    Timer {
        id: windowSettled
        interval: 500
        onTriggered: window.saveWindow()
    }
    Connections {
        target: Application
        function onAboutToQuit() {
            if (windowSettled.running)
                window.saveWindow()
        }
    }

    WindowEdges {
        anchors.fill: parent
        z: 100
    }

    // The end of a search, told when no video is in the way, unless its results are on screen.
    property bool searchEnded: false
    onPlayingChanged: tellSearchEnded()
    Connections {
        target: window.duplicates
        function onSearchFinished() {
            window.searchEnded = true
            window.tellSearchEnded()
        }
    }

    function tellSearchEnded() {
        if (!searchEnded || playing)
            return
        searchEnded = false
        if (!duplicatesOpen || settingsOpen)
            showMessage(qsTr("The search for duplicates is done. %1").arg(duplicates.summary))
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
