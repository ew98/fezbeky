// SPDX-License-Identifier: MIT
import QtQuick

// Scrolls a list or page by a good part of its height per wheel notch: Qt's own step is a few lines.
// Touchpads scroll by their own distance.
WheelHandler {
    required property Flickable view
    property real step: view.height / 4

    parent: view
    target: null
    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
    onWheel: event => {
        const dy = event.pixelDelta.y !== 0 ? event.pixelDelta.y : event.angleDelta.y / 120 * step
        const top = view.originY - view.topMargin
        const bottom = Math.max(top, view.originY + view.contentHeight + view.bottomMargin - view.height)
        view.contentY = Math.min(bottom, Math.max(top, view.contentY - dy))
        event.accepted = true
    }
}
