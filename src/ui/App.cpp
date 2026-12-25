// SPDX-License-Identifier: MIT
#include "ui/App.hpp"

#include "core/AppInfo.hpp"
#include "core/AppPaths.hpp"
#include "ui/BuildInfo.hpp"
#include "ui/PosterProvider.hpp"

#include <QCoreApplication>
#include <QGuiApplication>
#include <QScreen>

#include <memory>

namespace fezbeky
{

namespace
{

class Installed
{
public:
    // A file of the app, by its path from the folder of the main program.
    static QString file(const char* path)
    {
        return QCoreApplication::applicationDirPath() + u'/' + QString::fromLatin1(path);
    }
};

} // namespace

App::App()
    : settings_(AppPaths::configDir() / "settings.ini"),
      library_(&settings_,
               {AppPaths::libraryDatabase(), AppPaths::derivedDatabase(), AppPaths::thumbnailDir()},
               Installed::file(WORKER_PATH)),
      duplicates_(&library_, std::make_unique<FileTrash>(), AppPaths::comparisonDatabase()),
      trash_(&library_, std::make_unique<FileTrash>()),
      player_(Installed::file(PLAYER_PATH), &settings_), logs_(AppPaths::logDir()),
      notices_(Installed::file("../share/licenses/fezbeky/THIRD-PARTY-NOTICES.txt"))
{
    connect(&library_, &LibraryService::snapshotChanged, &model_,
            [this]
            {
                model_.setSnapshot(library_.snapshot());
            });
    rememberHiddenLabels();
    connectPlayer();
    giveWayToVideos();
}

void App::rememberHiddenLabels()
{
    // They also come back from the settings after a restore.
    model_.setHiddenLabels(settings_.hiddenLabels());
    connect(&model_, &LibraryModel::hiddenLabelsChanged, &settings_,
            [this]
            {
                QList<qint64> ids;
                for (const QVariant& id : model_.hiddenLabels())
                {
                    ids.append(id.toLongLong());
                }
                settings_.setHiddenLabels(ids);
            });
    connect(&settings_, &AppSettings::hiddenLabelsChanged, &model_,
            [this]
            {
                model_.setHiddenLabels(settings_.hiddenLabels());
            });
}

void App::connectPlayer()
{
    player_.setThumbnailFolder(AppPaths::thumbnailDir());
    connect(&library_, &LibraryService::stripReady, &player_, &PlayerController::stripMade);
    connect(&model_, &LibraryModel::playRequested, &player_, &PlayerController::open);
    connect(&duplicates_, &DuplicateFinder::playRequested, &player_, &PlayerController::preview);
    connect(&player_, &PlayerController::stopped, &library_, &LibraryService::savePosition);
}

void App::giveWayToVideos()
{
    // A search for duplicates and the indexer wait while a video is playing.
    const auto giveWay = [this]
    {
        duplicates_.setPaused(player_.needsQuiet());
        library_.setPaused(player_.needsQuiet());
    };
    connect(&player_, &PlayerController::stateChanged, &duplicates_, giveWay);
    connect(&player_, &PlayerController::fileChanged, &duplicates_, giveWay);
    connect(&player_, &PlayerController::problemChanged, &duplicates_, giveWay);
}

QVariantMap App::windowProperties()
{
    const QScreen* screen = QGuiApplication::primaryScreen();
    const QSize room = screen != nullptr ? screen->availableSize() : QSize(1280, 800);
    return {{QStringLiteral("startSize"), settings_.windowSize(room)},
            {QStringLiteral("startMaximized"), settings_.windowMaximized()},
            {QStringLiteral("minimumWidth"), AppSettings::kLeastWindow.width()},
            {QStringLiteral("minimumHeight"), AppSettings::kLeastWindow.height()},
            {QStringLiteral("about"),
             QVariantMap{{QStringLiteral("built"), QString::fromLatin1(BuildInfo::kDate)},
                         {QStringLiteral("copyright"), QString::fromLatin1(AppInfo::kCopyright)},
                         {QStringLiteral("url"), QString::fromLatin1(AppInfo::kUrl)}}},
            {QStringLiteral("controller"), QVariant::fromValue(&player_)},
            {QStringLiteral("library"), QVariant::fromValue(&library_)},
            {QStringLiteral("logs"), QVariant::fromValue(&logs_)},
            {QStringLiteral("notices"), QVariant::fromValue(&notices_)},
            {QStringLiteral("duplicates"), QVariant::fromValue(&duplicates_)},
            {QStringLiteral("trash"), QVariant::fromValue(&trash_)},
            {QStringLiteral("model"), QVariant::fromValue(&model_)},
            {QStringLiteral("settings"), QVariant::fromValue(&settings_)}};
}

void App::open()
{
    for (const auto& [name, kind] : {std::pair{"poster", PosterProvider::Kind::Poster},
                                     std::pair{"strip", PosterProvider::Kind::Strip}})
    {
        engine_.addImageProvider(QString::fromLatin1(name),
                                 new PosterProvider(AppPaths::thumbnailDir(), kind));
    }
    engine_.setInitialProperties(windowProperties());
    connect(
        &engine_, &QQmlApplicationEngine::objectCreationFailed, this,
        []
        {
            QCoreApplication::exit(1);
        },
        Qt::QueuedConnection);
    engine_.loadFromModule("Fezbeky", "Main");
    library_.start();
}

} // namespace fezbeky
