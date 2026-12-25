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
#include "ui/CursorTheme.hpp"
#include "ui/ScreenPicture.hpp"

#include <QGuiApplication>
#include <QQuickStyle>
#include <QQuickWindow>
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

    // From here on, messages go to the app's own log instead of the system's.
    if (!AppLog::start(AppPaths::logFile(), "window"))
    {
        std::fputs("Could not open the log file.\n", stderr);
    }
    if (!lock.isHeld())
    {
        // No message window: GNOME starts no second copy from its menu, only shows the open window,
        // so one would appear for some ways of starting the app and not for others.
        qInfo("Fezbeky is already open, so this second start ends here");
        return 0;
    }
    CrashHandler::install("window");
    const SessionMark session(AppPaths::logDir() / "running");

    // Shared video frames need OpenGL on both sides.
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    // On X11 Qt would pick GLX, which cannot share frames with the player process.
    if (!qEnvironmentVariableIsSet("QT_XCB_GL_INTEGRATION"))
    {
        qputenv("QT_XCB_GL_INTEGRATION", "xcb_egl");
    }

    QGuiApplication application(argc, argv);
    CursorTheme::apply();
    QGuiApplication::setApplicationName(QString::fromLatin1(AppInfo::kName));
    QGuiApplication::setApplicationDisplayName(QString::fromLatin1(AppInfo::kDisplayName));
    QGuiApplication::setApplicationVersion(BuildInfo::version());
    QGuiApplication::setDesktopFileName(QString::fromLatin1(AppInfo::kAppId));

    qInfo().noquote() << AppInfo::kDisplayName << BuildInfo::version() << "started on"
                      << QSysInfo::prettyProductName() << QSysInfo::kernelVersion() << "with Qt"
                      << qVersion() << QGuiApplication::platformName();
    if (session.lastEndedBadly())
    {
        qWarning("The app didn't end properly last time: it crashed, was killed, or the computer "
                 "was switched off");
    }

    QuitSignals quitSignals;
    QObject::connect(&quitSignals, &QuitSignals::quitRequested, &application,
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
