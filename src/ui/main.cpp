// SPDX-License-Identifier: MIT
#include "catalog/LibraryService.hpp"
#include "core/AppInfo.hpp"
#include "core/AppLock.hpp"
#include "core/AppLog.hpp"
#include "core/AppPaths.hpp"
#include "core/AppSettings.hpp"
#include "core/CrashHandler.hpp"
#include "core/NetworkGuard.hpp"
#include "core/QuitSignals.hpp"
#include "core/SessionMark.hpp"
#include "ui/BuildInfo.hpp"
#include "ui/CommandLine.hpp"
#include "ui/CursorTheme.hpp"
#include "ui/DuplicateFinder.hpp"
#include "ui/LibraryModel.hpp"
#include "ui/LicenceNotices.hpp"
#include "ui/LogFolder.hpp"
#include "ui/PlayerController.hpp"
#include "ui/PosterProvider.hpp"
#include "ui/VideoTrash.hpp"

#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QScreen>
#include <QSysInfo>
#include <QTimer>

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
        return 0;
    }

    // From here on, messages go to the app's own log instead of the system's.
    if (!AppLog::start(AppPaths::logFile(), "window"))
    {
        std::fputs("Could not open the log file.\n", stderr);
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

    QGuiApplication app(argc, argv);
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
    QObject::connect(&quitSignals, &QuitSignals::quitRequested, &app, &QCoreApplication::quit);

    const QString programs = QCoreApplication::applicationDirPath() + u'/';
    AppSettings settings(AppPaths::configDir() / "settings.ini");
    LibraryService library(
        &settings,
        {AppPaths::libraryDatabase(), AppPaths::derivedDatabase(), AppPaths::thumbnailDir()},
        programs + QStringLiteral(WORKER_PATH));
    LibraryModel model;
    QObject::connect(&library, &LibraryService::snapshotChanged, &model,
                     [&model, &library]
                     {
                         model.setSnapshot(library.snapshot());
                     });
    // Hidden labels are remembered, and come back from the settings after a restore.
    model.setHiddenLabels(settings.hiddenLabels());
    QObject::connect(&model, &LibraryModel::hiddenLabelsChanged, &settings,
                     [&model, &settings]
                     {
                         QList<qint64> ids;
                         for (const QVariant& id : model.hiddenLabels())
                         {
                             ids.append(id.toLongLong());
                         }
                         settings.setHiddenLabels(ids);
                     });
    QObject::connect(&settings, &AppSettings::hiddenLabelsChanged, &model,
                     [&model, &settings]
                     {
                         model.setHiddenLabels(settings.hiddenLabels());
                     });
    DuplicateFinder duplicates(&library, std::make_unique<FileTrash>(),
                               AppPaths::comparisonDatabase());
    VideoTrash trash(&library, std::make_unique<FileTrash>());
    PlayerController controller(programs + QStringLiteral(PLAYER_PATH), &settings);
    controller.setThumbnailFolder(AppPaths::thumbnailDir());
    QObject::connect(&library, &LibraryService::stripReady, &controller,
                     &PlayerController::stripMade);
    // A search for duplicates and the indexer give way to a video that is playing.
    const auto giveWay = [&controller, &duplicates, &library]
    {
        duplicates.setPaused(controller.needsQuiet());
        library.setPaused(controller.needsQuiet());
    };
    QObject::connect(&controller, &PlayerController::stateChanged, &duplicates, giveWay);
    QObject::connect(&controller, &PlayerController::fileChanged, &duplicates, giveWay);
    QObject::connect(&controller, &PlayerController::problemChanged, &duplicates, giveWay);
    QObject::connect(&duplicates, &DuplicateFinder::playRequested, &controller,
                     &PlayerController::preview);
    QObject::connect(&model, &LibraryModel::playRequested, &controller, &PlayerController::open);
    QObject::connect(&controller, &PlayerController::stopped, &library,
                     &LibraryService::savePosition);

    LogFolder logs(AppPaths::logDir());
    LicenceNotices notices(QCoreApplication::applicationDirPath() +
                           QStringLiteral("/../share/licenses/fezbeky/THIRD-PARTY-NOTICES.txt"));
    QQmlApplicationEngine engine;
    engine.addImageProvider(
        QStringLiteral("poster"),
        new PosterProvider(AppPaths::thumbnailDir(), PosterProvider::Kind::Poster));
    engine.addImageProvider(
        QStringLiteral("strip"),
        new PosterProvider(AppPaths::thumbnailDir(), PosterProvider::Kind::Strip));
    const QScreen* screen = QGuiApplication::primaryScreen();
    const QSize room = screen != nullptr ? screen->availableSize() : QSize(1280, 800);
    engine.setInitialProperties(
        {{QStringLiteral("startSize"), settings.windowSize(room)},
         {QStringLiteral("startMaximized"), settings.windowMaximized()},
         {QStringLiteral("minimumWidth"), AppSettings::kLeastWindow.width()},
         {QStringLiteral("minimumHeight"), AppSettings::kLeastWindow.height()},
         {QStringLiteral("about"),
          QVariantMap{{QStringLiteral("built"), QString::fromLatin1(BuildInfo::kDate)},
                      {QStringLiteral("copyright"), QString::fromLatin1(AppInfo::kCopyright)},
                      {QStringLiteral("url"), QString::fromLatin1(AppInfo::kUrl)}}},
         {QStringLiteral("controller"), QVariant::fromValue(&controller)},
         {QStringLiteral("library"), QVariant::fromValue(&library)},
         {QStringLiteral("logs"), QVariant::fromValue(&logs)},
         {QStringLiteral("notices"), QVariant::fromValue(&notices)},
         {QStringLiteral("duplicates"), QVariant::fromValue(&duplicates)},
         {QStringLiteral("trash"), QVariant::fromValue(&trash)},
         {QStringLiteral("model"), QVariant::fromValue(&model)},
         {QStringLiteral("settings"), QVariant::fromValue(&settings)}});
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreationFailed, &app,
        []
        {
            QCoreApplication::exit(1);
        },
        Qt::QueuedConnection);
    engine.loadFromModule("Fezbeky", "Main");
    library.start();

    // For checking the screens without a desktop: saves the window as an image, then quits.
    if (const QString shot = qEnvironmentVariable("FEZBEKY_SCREENSHOT"); !shot.isEmpty())
    {
        const QString screen = qEnvironmentVariable("FEZBEKY_SCREENSHOT_SCREEN");
        if (screen == u"settings" || screen == u"licences")
        {
            engine.rootObjects().value(0)->setProperty("settingsOpen", true);
        }
        if (screen == u"licences")
        {
            if (auto* dialog = engine.rootObjects().value(0)->findChild<QObject*>("licences"))
            {
                QMetaObject::invokeMethod(dialog, "open");
            }
        }
        if (screen == u"duplicates")
        {
            engine.rootObjects().value(0)->setProperty("duplicatesOpen", true);
        }
        // A search for duplicates can also go on behind another screen.
        if (screen == u"duplicates" || qEnvironmentVariableIsSet("FEZBEKY_SCREENSHOT_SEARCH"))
        {
            QObject::connect(&library, &LibraryService::statusChanged, &duplicates,
                             [&library, &duplicates]
                             {
                                 if (!library.busy() && duplicates.summary().isEmpty())
                                 {
                                     duplicates.search();
                                 }
                             });
        }
        if (screen == u"player")
        {
            QObject::connect(&model, &LibraryModel::rowsRebuilt, &model,
                             [&model]
                             {
                                 if (model.currentId() == 0)
                                 {
                                     model.moveCurrent(1, 0);
                                     model.play(model.currentId());
                                 }
                             });
        }
        const auto save = [&engine, shot]
        {
            if (auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().value(0)))
            {
                window->grabWindow().save(shot);
            }
            QCoreApplication::quit();
        };
        if (screen == u"duplicates")
        {
            // Once the search is done and its thumbnails have loaded.
            QObject::connect(&duplicates, &DuplicateFinder::summaryChanged, &app,
                             [&app, &duplicates, save]
                             {
                                 if (!duplicates.summary().isEmpty())
                                 {
                                     QTimer::singleShot(500, &app, save);
                                 }
                             });
        }
        else
        {
            const int delay = qEnvironmentVariableIntValue("FEZBEKY_SCREENSHOT_DELAY");
            QTimer::singleShot(delay > 0 ? delay : 5000, &app, save);
        }
    }
    const int code = QGuiApplication::exec();
    qInfo("Closing");
    return code;
}
