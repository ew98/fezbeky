// SPDX-License-Identifier: MIT
#pragma once

#include <QString>
#include <QVariant>

namespace fezbeky
{

// Makes Qt use the desktop's mouse pointers. Qt only looks at the environment, which desktops don't
// set for this, and otherwise takes the theme called "default". On Ubuntu that is a link the
// Flatpak can't follow, which leaves a few built-in pointers without any for resizing.
class CursorTheme
{
public:
    // To be called once the QGuiApplication is there and before a window is shown.
    static void apply();

private:
    // A setting of the desktop, from its portal. Invalid if there is none.
    static QVariant setting(const QString& key);
};

} // namespace fezbeky
