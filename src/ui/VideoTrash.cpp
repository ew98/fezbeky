// SPDX-License-Identifier: MIT
#include "ui/VideoTrash.hpp"

#include "catalog/LibraryService.hpp"
#include "library/SourceFile.hpp"

#include <algorithm>

namespace fezbeky
{

VideoTrash::VideoTrash(LibraryService* library, std::unique_ptr<FileTrash> trash, QObject* parent)
    : QObject(parent), library_(library), trash_(std::move(trash))
{
    waitTimer_.setSingleShot(true);
    connect(&waitTimer_, &QTimer::timeout, this, &VideoTrash::moveNow);
    tickTimer_.setInterval(100);
    connect(&tickTimer_, &QTimer::timeout, this, &VideoTrash::tick);
    moveTimer_.setInterval(250);
    connect(&moveTimer_, &QTimer::timeout, this, &VideoTrash::lookForMoved);
    connect(trash_.get(), &FileTrash::asked, this,
            [this](bool ok, const QString& error)
            {
                if (moving_.empty())
                {
                    return;
                }
                if (!ok)
                {
                    qWarning("The file manager did not take the request: %s", qPrintable(error));
                    moving_.clear();
                    emit pendingChanged();
                    setMessage(tr("Nothing was moved. The Files app, which moves files to the "
                                  "Trash, can't be reached: %1")
                                   .arg(error));
                    return;
                }
                sinceAsked_.start();
                moveTimer_.start();
            });
    connect(
        trash_.get(), &FileTrash::shown, this,
        [this](bool ok, const QString& error)
        {
            if (!ok)
            {
                qWarning("The file manager did not open the Trash: %s", qPrintable(error));
                setMessage(
                    tr("The Trash can't be shown: the Files app can't be reached. %1").arg(error));
            }
        });
}

QVariantList VideoTrash::pending() const
{
    QVariantList ids;
    for (const std::vector<Entry>* list : {&waiting_, &moving_})
    {
        for (const Entry& entry : *list)
        {
            ids.append(static_cast<qint64>(entry.videoId));
        }
    }
    return ids;
}

int VideoTrash::waiting() const
{
    return static_cast<int>(waiting_.size());
}

int VideoTrash::secondsLeft() const
{
    return secondsLeft_;
}

bool VideoTrash::moving() const
{
    return !moving_.empty();
}

QString VideoTrash::message() const
{
    return message_;
}

void VideoTrash::moveLater(const QVariantList& videoIds)
{
    const auto snapshot = library_->snapshot();
    if (!snapshot)
    {
        return;
    }
    const auto isPending = [this](std::int64_t id)
    {
        const auto same = [id](const Entry& entry)
        {
            return entry.videoId == id;
        };
        return std::any_of(waiting_.begin(), waiting_.end(), same) ||
               std::any_of(moving_.begin(), moving_.end(), same);
    };
    int unreachable = 0;
    for (const QVariant& value : videoIds)
    {
        const std::int64_t id = value.toLongLong();
        if (isPending(id))
        {
            continue;
        }
        const auto tile = std::find_if(snapshot->videos.begin(), snapshot->videos.end(),
                                       [id](const TileData& tile)
                                       {
                                           return tile.id == id;
                                       });
        if (tile == snapshot->videos.end())
        {
            continue;
        }
        const auto stat = tile->state == LocationState::Present && !tile->path.empty()
                              ? SourceFile::stat(tile->path)
                              : std::nullopt;
        if (!stat || !stat->regular)
        {
            ++unreachable;
            continue;
        }
        waiting_.push_back({id, {tile->path, stat->size, stat->mtimeNs}});
    }
    setMessage(unreachable == 0
                   ? QString()
                   : (unreachable == 1
                          ? tr("1 video can't be moved to the Trash: its drive isn't connected or "
                               "its file can't be found.")
                          : tr("%1 videos can't be moved to the Trash: their drive isn't connected "
                               "or their file can't be found.")
                                .arg(unreachable)));
    if (waiting_.empty())
    {
        return;
    }
    sinceChosen_.start();
    waitTimer_.start(waitMs_);
    tickTimer_.start();
    tick();
    emit pendingChanged();
}

void VideoTrash::undo()
{
    if (waiting_.empty())
    {
        return;
    }
    waiting_.clear();
    waitTimer_.stop();
    tickTimer_.stop();
    tick();
    emit pendingChanged();
}

void VideoTrash::clearMessage()
{
    setMessage({});
}

void VideoTrash::openTrash()
{
    trash_->show();
}

void VideoTrash::setTimes(int waitMs, int moveTimeoutMs)
{
    waitMs_ = waitMs;
    moveTimeoutMs_ = moveTimeoutMs;
}

void VideoTrash::tick()
{
    const int left =
        waiting_.empty()
            ? 0
            : std::max<int>(0, static_cast<int>((waitMs_ - sinceChosen_.elapsed() + 999) / 1000));
    if (left != secondsLeft_)
    {
        secondsLeft_ = left;
        emit secondsLeftChanged();
    }
}

void VideoTrash::moveNow()
{
    tickTimer_.stop();
    if (!moving_.empty())
    {
        // The file manager is still on the last ones.
        waitTimer_.start(500);
        return;
    }
    // Looked at again now: a file that changed since it was chosen may not be the one the user
    // meant any more.
    changed_ = 0;
    std::vector<std::filesystem::path> files;
    for (Entry& entry : waiting_)
    {
        if (DuplicateChecker::isUnchanged(entry.file))
        {
            files.push_back(entry.file.path);
            moving_.push_back(std::move(entry));
        }
        else
        {
            ++changed_;
        }
    }
    waiting_.clear();
    tick();
    emit pendingChanged();
    if (moving_.empty())
    {
        setMessage(tr("Nothing was moved, because the file changed after it was chosen."));
        return;
    }
    trash_->request(files);
}

void VideoTrash::lookForMoved()
{
    QList<std::int64_t> gone;
    for (const Entry& entry : moving_)
    {
        if (SourceFile::isGone(entry.file.path))
        {
            gone.append(entry.videoId);
        }
    }
    const qsizetype left = static_cast<qsizetype>(moving_.size()) - gone.size();
    if (left > 0 && sinceAsked_.elapsed() < moveTimeoutMs_)
    {
        return;
    }
    moveTimer_.stop();
    moving_.clear();
    // Out of the library at once, rather than after the next scan.
    library_->forgetRemoved(gone);
    emit pendingChanged();
    qInfo("Moved %lld video file(s) to the Trash; %lld still in place, %d changed meanwhile",
          static_cast<long long>(gone.size()), static_cast<long long>(left), changed_);
    QStringList parts;
    if (!gone.isEmpty())
    {
        parts.append(gone.size() == 1 ? tr("1 video was moved to the Trash.")
                                      : tr("%1 videos were moved to the Trash.").arg(gone.size()));
    }
    if (left > 0)
    {
        parts.append(tr("Still in place: %1. The Files app may be asking you something, or may "
                        "not be allowed to move them.")
                         .arg(left));
    }
    if (changed_ > 0)
    {
        parts.append(
            tr("Not moved: %1, because the file changed after it was chosen.").arg(changed_));
    }
    setMessage(parts.join(u' '));
}

void VideoTrash::setMessage(const QString& message)
{
    if (message != message_)
    {
        message_ = message;
        emit messageChanged();
    }
}

} // namespace fezbeky
