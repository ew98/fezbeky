// SPDX-License-Identifier: MIT
#include "core/AppInfo.hpp"
#include "core/AppLock.hpp"
#include "core/AppLog.hpp"
#include "core/AppPaths.hpp"
#include "core/CrashHandler.hpp"
#include "core/NetworkGuard.hpp"
#include "core/QuitSignals.hpp"
#include "core/SessionMark.hpp"
#include "ui/App.hpp"
#include "ui/BuildInfo.hpp"
#include "ui/CommandLine.hpp"
#include "ui/GuiProgram.hpp"
#include "ui/ScreenPicture.hpp"

#include <QSysInfo>

#include <cstdio>
#include <exception>
#include <memory>

using namespace fezbeky;

int main(int argc, char* argv[])
{
    if (!NetworkGuard::install())
    {
        std::fputs("Could not block network access, so the app will not start.\n", stderr);
        return 1;
    }

    if (CommandLine::wanted(argc, argv))
    {
        QCoreApplication app(argc, argv);
        QCoreApplication::setApplicationName(QString::fromLatin1(AppInfo::kName));
        QCoreApplication::setApplicationVersion(BuildInfo::version());
        return CommandLine::run();
    }

    try
    {
        AppPaths::createAll();
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "Could not create the app's folders: %s\n", error.what());
        return 1;
    }

    // One app per library: a second copy would write the same files.
    const AppLock lock(AppPaths::dataDir() / "app.lock");
    if (lock.error())
    {
        std::fprintf(stderr, "Fezbeky can't write to its folder %s: %s\n",
                     AppPaths::dataDir().c_str(), lock.error().message().c_str());
        return 1;
    }
    if (!lock.isHeld())
    {
        std::fputs("Fezbeky is already open.\n", stderr);
        GuiProgram program(argc, argv);
        GuiProgram::showAlreadyOpen(); // from the desktop's menu, nobody sees the line above
        return 0;
    }

    // From here on, messages go to the app's own log instead of the system's.
    if (!AppLog::start(AppPaths::logFile(), "window"))
    {
        std::fputs("Could not open the log file.\n", stderr);
    }
    CrashHandler::install("window");
    const SessionMark session(AppPaths::logDir() / "running");

    GuiProgram program(argc, argv);
    qInfo().noquote() << AppInfo::kDisplayName << BuildInfo::version() << "started on"
                      << QSysInfo::prettyProductName() << QSysInfo::kernelVersion() << "with Qt"
                      << qVersion() << QGuiApplication::platformName();
    if (session.lastEndedBadly())
    {
        qWarning("The app didn't end properly last time: it crashed, was killed, or the computer "
                 "was switched off");
    }

    QuitSignals quitSignals;
    QObject::connect(&quitSignals, &QuitSignals::quitRequested, &program.application(),
                     &QCoreApplication::quit);

    App app;
    app.open();
    std::unique_ptr<ScreenPicture> picture;
    if (ScreenPicture::wanted())
    {
        picture = std::make_unique<ScreenPicture>(app);
    }
    const int code = QGuiApplication::exec();
    qInfo("Closing");
    return code;
}
