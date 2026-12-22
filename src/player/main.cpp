// SPDX-License-Identifier: MIT
#include "core/AppLog.hpp"
#include "core/CrashHandler.hpp"
#include "core/NetworkGuard.hpp"
#include "player/PlayerHost.hpp"

#include <QCoreApplication>

#include <clocale>
#include <cstdio>
#include <exception>

using namespace fezbeky;

int main(int argc, char* argv[])
{
    if (!NetworkGuard::install())
    {
        std::fputs("Could not block network access\n", stderr);
        return 1;
    }
    AppLog::startFromParent("player");
    CrashHandler::install("player");
    QCoreApplication app(argc, argv);
    // mpv requires this, and Qt changes it.
    std::setlocale(LC_NUMERIC, "C");
    bool ok = false;
    const int socket = QCoreApplication::arguments().value(1).toInt(&ok);
    if (!ok)
    {
        std::fputs("This program is started by the main app.\n", stderr);
        return 2;
    }
    try
    {
        PlayerHost host{UniqueFd(socket)};
        return QCoreApplication::exec();
    }
    catch (const std::exception& error)
    {
        qCritical("Cannot go on: %s", error.what());
        return 1;
    }
}
