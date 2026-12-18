// SPDX-License-Identifier: MIT
#include "core/AppInfo.h"
#include "core/AppLock.h"
#include "core/AppPaths.h"
#include "core/NetworkGuard.h"
#include "core/QuitSignals.h"
#include "ui/AppSettings.h"
#include "ui/CommandLine.h"
#include "ui/LibraryModel.h"
#include "ui/LibraryService.h"
#include "ui/PlayerController.h"
#include "ui/PosterProvider.h"

#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>

#include <cstdio>
#include <exception>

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
        QCoreApplication::setApplicationVersion(QString::fromLatin1(AppInfo::kVersion));
        return CommandLine::run();
    }

    // Shared video frames need OpenGL on both sides.
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    // On X11 Qt would pick GLX, which cannot share frames with the player process.
    if (!qEnvironmentVariableIsSet("QT_XCB_GL_INTEGRATION"))
    {
        qputenv("QT_XCB_GL_INTEGRATION", "xcb_egl");
    }

    QGuiApplication app(argc, argv);
    QGuiApplication::setApplicationName(QString::fromLatin1(AppInfo::kName));
    QGuiApplication::setApplicationDisplayName(QString::fromLatin1(AppInfo::kDisplayName));
    QGuiApplication::setApplicationVersion(QString::fromLatin1(AppInfo::kVersion));
    QGuiApplication::setDesktopFileName(QString::fromLatin1(AppInfo::kAppId));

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
    AppLock lock(AppPaths::dataDir() / "app.lock");
    if (!lock.isHeld())
    {
        std::fputs("Fezbeky is already open.\n", stderr);
        return 0;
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
    PlayerController controller(programs + QStringLiteral(PLAYER_PATH), &settings);
    controller.setThumbnailFolder(AppPaths::thumbnailDir());
    QObject::connect(&library, &LibraryService::stripReady, &controller,
                     &PlayerController::stripMade);
    QObject::connect(&model, &LibraryModel::playRequested, &controller, &PlayerController::open);
    QObject::connect(&controller, &PlayerController::stopped, &library,
                     &LibraryService::savePosition);

    QQmlApplicationEngine engine;
    engine.addImageProvider(
        QStringLiteral("poster"),
        new PosterProvider(AppPaths::thumbnailDir(), PosterProvider::Kind::Poster));
    engine.addImageProvider(
        QStringLiteral("strip"),
        new PosterProvider(AppPaths::thumbnailDir(), PosterProvider::Kind::Strip));
    engine.setInitialProperties({{QStringLiteral("controller"), QVariant::fromValue(&controller)},
                                 {QStringLiteral("library"), QVariant::fromValue(&library)},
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
        if (screen == u"settings")
        {
            engine.rootObjects().value(0)->setProperty("settingsOpen", true);
        }
        else if (screen == u"player")
        {
            QObject::connect(&library, &LibraryService::snapshotChanged, &model,
                             [&model]
                             {
                                 if (model.currentId() == 0)
                                 {
                                     model.moveCurrent(1, 0);
                                     model.play(model.currentId());
                                 }
                             });
        }
        const int delay = qEnvironmentVariableIntValue("FEZBEKY_SCREENSHOT_DELAY");
        QTimer::singleShot(delay > 0 ? delay : 5000, &app,
                           [&engine, shot]
                           {
                               if (auto* window =
                                       qobject_cast<QQuickWindow*>(engine.rootObjects().value(0)))
                               {
                                   window->grabWindow().save(shot);
                               }
                               QCoreApplication::quit();
                           });
    }
    return QGuiApplication::exec();
}
