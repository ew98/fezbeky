// SPDX-License-Identifier: MIT
pragma Singleton
import QtQuick

QtObject {
    readonly property color window: "#1b1d20"
    readonly property color panel: "#23262a"
    readonly property color raised: "#2d3136"
    readonly property color text: "#e8e8e8"
    readonly property color dim: "#9aa0a6"
    readonly property color disabled: "#6b7178" // on a button that can't be used now
    readonly property color accent: "#4c9eff"
    readonly property color selected: "#2b4c74"
    readonly property color warning: "#e0a030"
    readonly property color danger: "#e06060"
    readonly property int gap: 12
}
