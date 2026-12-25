// SPDX-License-Identifier: MIT
#pragma once

#include <QGuiApplication>

namespace fezbeky
{

// The QGuiApplication with everything a window of ours needs. Some of it has to be chosen before
// the QGuiApplication is made, and some only works afterwards.
class GuiProgram
{
public:
    // Both have to outlive this.
    GuiProgram(int& argc, char** argv);

    QGuiApplication& application();
    // Shows that the app is already open, until the user closes the message.
    static void showAlreadyOpen();

private:
    // Returns argc, so that it can run before application_ is made.
    static int& prepare(int& argc);

    QGuiApplication application_;
};

} // namespace fezbeky
