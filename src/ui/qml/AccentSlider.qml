// SPDX-License-Identifier: MIT
import QtQuick
import QtQuick.Controls
import Fezbeky

// The part up to the handle stands out and the rest is dim. Qt's own colours are almost the same as
// the app's dark background.
Slider {
    palette.dark: Theme.accent // the filled part
    palette.midlight: "#55ffffff" // the rest
    palette.window: "white" // the handle
    palette.light: "#cfe4ff" // the handle while it is held
}
