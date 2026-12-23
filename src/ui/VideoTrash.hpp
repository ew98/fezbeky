// SPDX-License-Identifier: MIT
#pragma once

#include "library/DuplicateChecker.hpp"
#include "trash/FileTrash.hpp"
#include "trash/TrashMover.hpp"

#include <QElapsedTimer>
#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <filesystem>
#include <memory>
#include <vector>

namespace fezbeky
{

class LibraryService;

// Moves the files of videos chosen in the library to the Trash, when Settings allows it. A video
// waits a few seconds first, so that Undo can take it back; then the file the tile plays is checked
// to be the one that was chosen and handed to the file manager (FileTrash). Other copies of the
// video stay where they are, and keep the video in the library.
class VideoTrash : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the app")
    // The ids of the videos waiting or being moved; their tiles are dimmed.
    Q_PROPERTY(QVariantList pending READ pending NOTIFY pendingChanged)
    // How many are waiting, and how many seconds are left before they go.
    Q_PROPERTY(int waiting READ waiting NOTIFY pendingChanged)
    Q_PROPERTY(int secondsLeft READ secondsLeft NOTIFY secondsLeftChanged)
    Q_PROPERTY(bool moving READ moving NOTIFY pendingChanged)
    // What happened last, for the bar under the grid. Empty when there is nothing to say.
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)

public:
    static constexpr int kWaitMs = 5000;

    VideoTrash(LibraryService* library, std::unique_ptr<FileTrash> trash,
               QObject* parent = nullptr);

    QVariantList pending() const;
    int waiting() const;
    int secondsLeft() const;
    bool moving() const;
    QString message() const;

    // Starts the wait again, also for videos already waiting. Videos whose file can't be reached
    // now are left out, and the message says so.
    Q_INVOKABLE void moveLater(const QVariantList& videoIds);
    Q_INVOKABLE void undo();
    Q_INVOKABLE void clearMessage();
    // Opens the Trash in the Files app.
    Q_INVOKABLE void openTrash();

    // For tests: shorter waits.
    void setTimes(int waitMs, int moveTimeoutMs);

signals:
    void pendingChanged();
    void secondsLeftChanged();
    void messageChanged();

private:
    struct Entry
    {
        std::int64_t videoId = 0;
        DuplicateChecker::Copy file;
    };

    void moveNow();
    void moved(const std::vector<std::filesystem::path>& gone, int stillThere);
    void setMessage(const QString& message);
    void tick();

    LibraryService* library_;
    std::unique_ptr<FileTrash> trash_;
    TrashMover mover_; // after trash_, which it uses
    std::vector<Entry> waiting_;
    std::vector<Entry> moving_;
    int changed_ = 0; // left out when moving, because the file had changed
    QTimer waitTimer_;
    QTimer tickTimer_;
    QElapsedTimer sinceChosen_;
    int waitMs_ = kWaitMs;
    int secondsLeft_ = 0;
    QString message_;
};

} // namespace fezbeky
