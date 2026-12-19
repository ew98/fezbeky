// SPDX-License-Identifier: MIT
#include "core/LowPriority.h"
#include "core/NetworkGuard.h"
#include "worker/WorkerHost.h"

#include <QCoreApplication>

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
    LowPriority::enter();

    QCoreApplication app(argc, argv);
    bool ok = false;
    const int socket = QCoreApplication::arguments().value(1).toInt(&ok);
    if (!ok)
    {
        std::fputs("This program is started by the main app.\n", stderr);
        return 2;
    }
    qRegisterMetaType<std::vector<ScanEntry>>();
    try
    {
        WorkerHost host{UniqueFd(socket)};
        return QCoreApplication::exec();
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
