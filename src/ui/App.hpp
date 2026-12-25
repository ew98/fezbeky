// SPDX-License-Identifier: MIT
#pragma once

#include "catalog/LibraryService.hpp"
#include "core/AppSettings.hpp"
#include "ui/DuplicateFinder.hpp"
#include "ui/LibraryModel.hpp"
#include "ui/LicenceNotices.hpp"
#include "ui/LogFolder.hpp"
#include "ui/PlayerController.hpp"
#include "ui/VideoTrash.hpp"

#include <QObject>
#include <QQmlApplicationEngine>

namespace fezbeky
{

// The open app: owns its parts, connects them, and shows them in the window. The parts don't know
// each other, except where one is given to another here.
class App : public QObject
{
    Q_OBJECT

public:
    App();

    // Opens the window and starts reading the library. Without a window, the app quits with an
    // error as soon as it runs.
    void open();

private:
    friend class ScreenPicture; // looks at the parts, to know when a screen is ready

    void rememberHiddenLabels();
    void giveWayToVideos();
    void connectPlayer();
    QVariantMap windowProperties();

    // The window comes last, so that it goes first and never shows a part that is gone.
    AppSettings settings_;
    LibraryService library_;
    LibraryModel model_;
    DuplicateFinder duplicates_;
    VideoTrash trash_;
    PlayerController player_;
    LogFolder logs_;
    LicenceNotices notices_;
    QQmlApplicationEngine engine_;
};

} // namespace fezbeky
