// SPDX-License-Identifier: MIT
#include "core/AppLog.hpp"
#include "core/CrashHandler.hpp"
#include "core/LowPriority.hpp"
#include "core/NetworkGuard.hpp"
#include "worker/WorkerHost.hpp"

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
    AppLog::startFromParent("worker");
    CrashHandler::install("worker");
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
        qCritical("Cannot go on: %s", error.what());
        return 1;
    }
}
