// SPDX-License-Identifier: MIT
#pragma once

#include <QObject>
#include <QString>

class QQuickWindow;

namespace fezbeky
{

class App;

// For checking the screens without a desktop: opens one, saves the window as an image, and quits.
// Asked for with these environment variables:
//   FEZBEKY_SCREENSHOT         the image file
//   FEZBEKY_SCREENSHOT_SCREEN  settings, licences, duplicates or player; otherwise the library
//   FEZBEKY_SCREENSHOT_DELAY   how long to wait first, in ms; for duplicates, the search decides
//   FEZBEKY_SCREENSHOT_SEARCH  if set, searches for duplicates behind the screen
class ScreenPicture : public QObject
{
    Q_OBJECT

public:
    static bool wanted();

    // The app must be open.
    explicit ScreenPicture(App& app);

private:
    void showScreen(const QString& screen);
    void searchForDuplicates();
    void playFirstVideo();
    void save();

    App& app_;
    QQuickWindow* window_ = nullptr;
};

} // namespace fezbeky
