// SPDX-License-Identifier: MIT
#pragma once

#include <QStringList>

namespace fezbeky
{

// Commands that run without a window, such as backup and restore. They work over SSH and in a
// terminal with no desktop.
class CommandLine
{
public:
    // True if the arguments ask for a command rather than the app's window.
    static bool wanted(int argc, char* argv[]);
    // Runs the command and returns the exit code. Needs a QCoreApplication.
    static int run();

private:
    static int backup(const QString& target, bool withThumbnails);
    static int restore(const QString& source, const QStringList& maps, bool keepSettings);
    static int info(const QString& source);
};

} // namespace fezbeky
