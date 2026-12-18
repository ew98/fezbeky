// SPDX-License-Identifier: MIT
#include "core/NetworkGuard.h"
#include "player/PlayerHost.h"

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
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
