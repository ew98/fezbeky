// SPDX-License-Identifier: MIT
#include "ui/ScreenPicture.hpp"

#include "ui/App.hpp"

#include <QCoreApplication>
#include <QImage>
#include <QQuickWindow>
#include <QTimer>

namespace fezbeky
{

bool ScreenPicture::wanted()
{
    return !qEnvironmentVariableIsEmpty("FEZBEKY_SCREENSHOT");
}

ScreenPicture::ScreenPicture(App& app)
    : app_(app), window_(qobject_cast<QQuickWindow*>(app.engine_.rootObjects().value(0)))
{
    if (window_ == nullptr)
    {
        return; // the app quits by itself then
    }
    const QString screen = qEnvironmentVariable("FEZBEKY_SCREENSHOT_SCREEN");
    showScreen(screen);
    // A search for duplicates can also go on behind another screen.
    if (screen == u"duplicates" || qEnvironmentVariableIsSet("FEZBEKY_SCREENSHOT_SEARCH"))
    {
        searchForDuplicates();
    }
    if (screen == u"duplicates")
    {
        // Once the search is done and its thumbnails have loaded.
        connect(&app_.duplicates_, &DuplicateFinder::summaryChanged, this,
                [this]
                {
                    if (!app_.duplicates_.summary().isEmpty())
                    {
                        QTimer::singleShot(500, this, &ScreenPicture::save);
                    }
                });
        return;
    }
    const int delay = qEnvironmentVariableIntValue("FEZBEKY_SCREENSHOT_DELAY");
    QTimer::singleShot(delay > 0 ? delay : 5000, this, &ScreenPicture::save);
}

void ScreenPicture::showScreen(const QString& screen)
{
    if (screen == u"settings" || screen == u"licences")
    {
        window_->setProperty("settingsOpen", true);
    }
    if (screen == u"licences")
    {
        if (auto* dialog = window_->findChild<QObject*>("licences"))
        {
            QMetaObject::invokeMethod(dialog, "open");
        }
    }
    if (screen == u"duplicates")
    {
        window_->setProperty("duplicatesOpen", true);
    }
    if (screen == u"player")
    {
        playFirstVideo();
    }
}

void ScreenPicture::searchForDuplicates()
{
    connect(&app_.library_, &LibraryService::statusChanged, this,
            [this]
            {
                if (!app_.library_.busy() && app_.duplicates_.summary().isEmpty())
                {
                    app_.duplicates_.search();
                }
            });
}

void ScreenPicture::playFirstVideo()
{
    connect(&app_.model_, &LibraryModel::rowsRebuilt, this,
            [this]
            {
                if (app_.model_.currentId() == 0)
                {
                    app_.model_.moveCurrent(1, 0);
                    app_.model_.play(app_.model_.currentId());
                }
            });
}

void ScreenPicture::save()
{
    window_->grabWindow().save(qEnvironmentVariable("FEZBEKY_SCREENSHOT"));
    QCoreApplication::quit();
}

} // namespace fezbeky
