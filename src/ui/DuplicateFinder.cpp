// SPDX-License-Identifier: MIT
#include "ui/DuplicateFinder.hpp"

#include "ui/Duration.hpp"

#include <QDateTime>
#include <QFile>
#include <QLocale>

#include <algorithm>
#include <set>
#include <utility>

namespace fezbeky
{

DuplicateFinder::DuplicateFinder(LibraryService* library, std::unique_ptr<FileTrash> trash,
                                 std::filesystem::path saved, QObject* parent)
    : QObject(parent), library_(library), trash_(std::move(trash)), mover_(*trash_),
      search_(*library, std::move(saved))
{
    connect(&search_, &DuplicateSearch::progressed, this,
            [this](double progress, const QString& step)
            {
                progress_ = progress;
                step_ = step;
                emit progressChanged();
            });
    connect(&search_, &DuplicateSearch::finished, this, &DuplicateFinder::show);
    // Thumbnails and details can arrive after the search.
    connect(library_, &LibraryService::snapshotChanged, this, &DuplicateFinder::publish);
    connect(library_, &LibraryService::restoreStarted, this, &DuplicateFinder::discard);
    connect(&mover_, &TrashMover::finished, this, &DuplicateFinder::moved);
    connect(&mover_, &TrashMover::failed, this,
            [this](const QString& error)
            {
                moving_.clear();
                setMessage(TrashMover::failedText(error));
                setState(State::Idle);
            });
}

DuplicateFinder::State DuplicateFinder::state() const
{
    return state_;
}

double DuplicateFinder::progress() const
{
    return progress_;
}

QVariantList DuplicateFinder::groups() const
{
    return shown_;
}

QList<int> DuplicateFinder::selected() const
{
    return selected_.values();
}

QString DuplicateFinder::selectedSize() const
{
    std::int64_t bytes = 0;
    for (const DuplicateGroup& group : groups_)
    {
        for (const DuplicateFile& item : group.files)
        {
            bytes += selected_.contains(item.id) ? item.file.size : 0;
        }
    }
    return sizeText(bytes);
}

QString DuplicateFinder::summary() const
{
    if (!searched_)
    {
        return {};
    }
    if (groups_.empty())
    {
        return tr("No duplicates.");
    }
    int extra = 0;
    std::int64_t bytes = 0;
    for (const DuplicateGroup& group : groups_)
    {
        extra += static_cast<int>(group.files.size()) - 1;
        bytes += group.extraBytes();
    }
    const QString videos = groups_.size() == 1
                               ? tr("1 video has duplicates")
                               : tr("%1 videos have duplicates").arg(groups_.size());
    return extra == 1 ? tr("%1: 1 extra file, %2").arg(videos, sizeText(bytes))
                      : tr("%1: %2 extra files, %3").arg(videos).arg(extra).arg(sizeText(bytes));
}

QString DuplicateFinder::sizeText(std::int64_t bytes)
{
    return QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeSIFormat);
}

QString DuplicateFinder::step() const
{
    return step_;
}

int DuplicateFinder::alike() const
{
    return alike_;
}

void DuplicateFinder::setAlike(int percent)
{
    percent = std::clamp(percent, kLeastAlike, 100);
    if (percent == alike_ || state_ == State::Moving)
    {
        return;
    }
    alike_ = percent;
    emit alikeChanged();
    if (searched_)
    {
        // What was ticked may now be listed with other files, so it has to be judged again.
        selected_.clear();
        emit selectionChanged();
        regroup();
    }
}

QString DuplicateFinder::message() const
{
    return message_;
}

void DuplicateFinder::setState(State state)
{
    if (state_ != state)
    {
        state_ = state;
        emit stateChanged();
    }
}

void DuplicateFinder::setMessage(const QString& message)
{
    if (message_ != message)
    {
        message_ = message;
        emit messageChanged();
    }
}

void DuplicateFinder::setMoveTimeout(int ms)
{
    mover_.setTimeout(ms);
}

void DuplicateFinder::search()
{
    if (state_ != State::Idle)
    {
        return;
    }
    clearResults();
    progress_ = 0;
    step_.clear();
    emit progressChanged();
    step_ = tr("Checking the video folders");
    setState(State::Searching);
    search_.start();
}

void DuplicateFinder::clearResults()
{
    searched_ = false;
    groups_.clear();
    sets_.clear();
    percentages_ = {};
    publish();
    emit summaryChanged();
    setMessage({});
}

void DuplicateFinder::discard()
{
    cancel();
    clearResults();
}

void DuplicateFinder::cancel()
{
    search_.cancel();
}

void DuplicateFinder::setPaused(bool paused)
{
    search_.setPaused(paused);
}

void DuplicateFinder::show(const DuplicateResults& found)
{
    setState(State::Idle);
    if (found.files.cancelled)
    {
        setMessage(
            tr("The search was stopped. What it has compared so far is kept for the next one."));
        return;
    }
    searched_ = true;
    percentages_ = found.percentages;
    for (const auto* list : {&found.files.groups, &found.files.singles})
    {
        for (const DuplicateChecker::Group& group : *list)
        {
            DuplicateGrouping::Set set;
            for (const DuplicateChecker::Copy& copy : group.copies)
            {
                set.push_back(DuplicateFile{nextId_++, group.videoId, sets_.size(), copy});
            }
            sets_.push_back(std::move(set));
        }
    }
    QStringList notes;
    if (found.files.different > 0)
    {
        notes.append(
            tr("Nearly the same file, but their contents differ: %1.").arg(found.files.different));
    }
    if (found.files.unreadable > 0)
    {
        qWarning("Duplicates: %d files could not be read", found.files.unreadable);
        notes.append(
            (found.files.unreadable == 1
                 ? tr("1 file couldn't be read and was left out.")
                 : tr("%1 files couldn't be read and were left out.").arg(found.files.unreadable)) +
            u' ' + tr("If folders were renamed or moved, check the video folders in Settings."));
    }
    if (found.notCompared > 0)
    {
        notes.append(tr("Checked only for identical files, because they are too short or plain, or "
                        "their pictures aren't ready: %1.")
                         .arg(found.notCompared));
    }
    if (found.lookFailed)
    {
        notes.append(tr("Some videos could not be compared. Search again to retry."));
    }
    setMessage(notes.join(u' '));
    regroup();
    emit searchFinished();
}

void DuplicateFinder::regroup()
{
    QHash<std::int64_t, DuplicateGrouping::VideoFacts> facts;
    if (const auto snapshot = library_->snapshot())
    {
        for (const TileData& tile : snapshot->videos)
        {
            facts.insert(tile.id, {tile.durationMs, std::int64_t{tile.width} * tile.height});
        }
    }
    groups_ = DuplicateGrouping::group(sets_, percentages_, facts, alike_);
    publish();
    emit summaryChanged();
}

void DuplicateFinder::publish()
{
    QHash<std::int64_t, const TileData*> tiles;
    const auto snapshot = library_->snapshot();
    if (snapshot)
    {
        for (const TileData& tile : snapshot->videos)
        {
            tiles.insert(tile.id, &tile);
        }
    }
    QVariantList shown;
    QSet<int> ids;
    for (const DuplicateGroup& group : groups_)
    {
        QVariantList copies;
        QSet<std::size_t> sets;
        const DuplicateFile& first = group.files.front();
        for (const DuplicateFile& item : group.files)
        {
            ids.insert(item.id);
            const std::filesystem::path& path = item.file.path;
            const TileData* tile = tiles.value(item.videoId);
            QStringList details{sizeText(item.file.size)};
            if (tile != nullptr && tile->width > 0)
            {
                details.append(QStringLiteral("%1 × %2").arg(tile->width).arg(tile->height));
            }
            if (tile != nullptr && tile->durationMs > 0)
            {
                details.append(Duration::text(tile->durationMs));
            }
            details.append(
                QLocale().toString(QDateTime::fromMSecsSinceEpoch(item.file.mtimeNs / 1'000'000),
                                   QLocale::ShortFormat));
            QString match;
            if (item.set == first.set)
            {
                match = item.id == first.id ? QString() : tr("Identical");
            }
            else
            {
                const std::optional<int> percent = percentages_.of(first.videoId, item.videoId);
                // 100% would read as identical.
                match = group.unsure.contains(item.set) || percent.value_or(0) < 0
                            ? tr("Might be alike")
                        : percent ? tr("%1% alike").arg(std::min(*percent, 99))
                                  : tr("Under %1% alike").arg(kLeastAlike);
            }
            copies.append(QVariantMap{
                {QStringLiteral("id"), item.id},
                {QStringLiteral("name"), QFile::decodeName(path.filename().c_str())},
                {QStringLiteral("folder"), QFile::decodeName(path.parent_path().c_str())},
                {QStringLiteral("details"), details.join(QStringLiteral(" · "))},
                {QStringLiteral("match"), match},
                {QStringLiteral("identical"), sets.contains(item.set)},
                {QStringLiteral("poster"), tile != nullptr && tile->hasPoster
                                               ? QStringLiteral("image://poster/%1?g=%2")
                                                     .arg(item.videoId)
                                                     .arg(snapshot->generation)
                                               : QString()}});
            sets.insert(item.set);
        }
        shown.append(QVariantMap{
            {QStringLiteral("title"), QFile::decodeName(first.file.path.stem().c_str())},
            {QStringLiteral("copies"), copies}});
    }
    // Only when something differs, because the list on screen goes back to its top.
    if (shown != shown_)
    {
        shown_ = shown;
        emit groupsChanged();
    }
    if (!ids.contains(selected_))
    {
        selected_.intersect(ids);
        emit selectionChanged();
    }
}

int DuplicateFinder::keptIn(std::size_t group) const
{
    return static_cast<int>(std::count_if(groups_[group].files.begin(), groups_[group].files.end(),
                                          [this](const DuplicateFile& item)
                                          {
                                              return !selected_.contains(item.id);
                                          }));
}

void DuplicateFinder::setSelected(int copyId, bool on)
{
    if (state_ != State::Idle)
    {
        return;
    }
    for (std::size_t i = 0; i < groups_.size(); ++i)
    {
        for (const DuplicateFile& item : groups_[i].files)
        {
            if (item.id != copyId)
            {
                continue;
            }
            if (!on)
            {
                selected_.remove(copyId);
            }
            else if (!selected_.contains(copyId) && keptIn(i) > 1)
            {
                selected_.insert(copyId);
            }
            emit selectionChanged();
            return;
        }
    }
}

void DuplicateFinder::selectExtras()
{
    if (state_ != State::Idle)
    {
        return;
    }
    selected_.clear();
    for (const DuplicateGroup& group : groups_)
    {
        QSet<std::size_t> sets;
        for (const DuplicateFile& item : group.files)
        {
            if (sets.contains(item.set))
            {
                selected_.insert(item.id);
            }
            sets.insert(item.set);
        }
    }
    emit selectionChanged();
}

void DuplicateFinder::clearSelection()
{
    if (state_ == State::Idle)
    {
        selected_.clear();
        emit selectionChanged();
    }
}

int DuplicateFinder::selectedAlike() const
{
    int count = 0;
    for (const DuplicateGroup& group : groups_)
    {
        QSet<std::size_t> staying;
        for (const DuplicateFile& item : group.files)
        {
            if (!selected_.contains(item.id))
            {
                staying.insert(item.set);
            }
        }
        for (const DuplicateFile& item : group.files)
        {
            count += selected_.contains(item.id) && !staying.contains(item.set) ? 1 : 0;
        }
    }
    return count;
}

QStringList DuplicateFinder::selectedPaths() const
{
    QStringList paths;
    for (const DuplicateGroup& group : groups_)
    {
        for (const DuplicateFile& item : group.files)
        {
            if (selected_.contains(item.id))
            {
                paths.append(QFile::decodeName(item.file.path.c_str()));
            }
        }
    }
    return paths;
}

void DuplicateFinder::moveSelectedToTrash()
{
    if (state_ != State::Idle || selected_.isEmpty())
    {
        return;
    }
    std::vector<std::filesystem::path> files;
    moving_.clear();
    for (const DuplicateGroup& group : groups_)
    {
        const bool chosen = std::any_of(group.files.begin(), group.files.end(),
                                        [this](const DuplicateFile& item)
                                        {
                                            return selected_.contains(item.id);
                                        });
        if (!chosen)
        {
            continue;
        }
        // Looked at again now: files can change between the search and the confirmation.
        const bool oneStays = std::any_of(group.files.begin(), group.files.end(),
                                          [this](const DuplicateFile& item)
                                          {
                                              return !selected_.contains(item.id) &&
                                                     DuplicateChecker::isUnchanged(item.file);
                                          });
        for (const DuplicateFile& item : group.files)
        {
            if (!selected_.contains(item.id))
            {
                continue;
            }
            if (!oneStays || !DuplicateChecker::isUnchanged(item.file))
            {
                moving_.clear();
                setMessage(tr("Nothing was moved, because some of these files have changed since "
                              "the search. Search again first."));
                return;
            }
            files.push_back(item.file.path);
            moving_.push_back(item);
        }
    }
    setMessage({});
    setState(State::Moving);
    mover_.move(std::move(files));
}

void DuplicateFinder::play(int copyId)
{
    for (const DuplicateGroup& group : groups_)
    {
        for (const DuplicateFile& item : group.files)
        {
            if (item.id != copyId)
            {
                continue;
            }
            if (DuplicateChecker::isUnchanged(item.file))
            {
                emit playRequested(item.file.path, item.videoId);
            }
            else
            {
                setMessage(tr("%1 has changed or can't be reached since the search. Search again.")
                               .arg(QFile::decodeName(item.file.path.c_str())));
            }
            return;
        }
    }
}

void DuplicateFinder::moved(const std::vector<std::filesystem::path>& files, int stillThere)
{
    const std::set<std::filesystem::path> paths(files.begin(), files.end());
    QSet<int> gone;
    std::int64_t bytes = 0;
    for (const DuplicateFile& item : moving_)
    {
        if (paths.contains(item.file.path))
        {
            gone.insert(item.id);
            bytes += item.file.size;
        }
    }
    moving_.clear();
    for (const DuplicateGroup& group : groups_)
    {
        const auto kept = std::find_if(group.files.begin(), group.files.end(),
                                       [&gone](const DuplicateFile& item)
                                       {
                                           return !gone.contains(item.id);
                                       });
        for (const DuplicateFile& item : group.files)
        {
            const bool fileLeft =
                std::any_of(group.files.begin(), group.files.end(),
                            [&](const DuplicateFile& other)
                            {
                                return other.videoId == item.videoId && !gone.contains(other.id);
                            });
            if (!fileLeft && kept != group.files.end())
            {
                // The last file of this version: its tags and categories go to the one that stays.
                library_->addLabelsOf(item.videoId, kept->videoId);
            }
        }
    }
    // Out of the library at once, rather than after the next scan.
    QList<std::int64_t> removed;
    for (const DuplicateGrouping::Set& set : sets_)
    {
        for (const DuplicateFile& item : set)
        {
            if (gone.contains(item.id))
            {
                removed.append(item.videoId);
            }
        }
    }
    library_->forgetRemoved(removed);
    for (DuplicateGrouping::Set& set : sets_)
    {
        std::erase_if(set,
                      [&gone](const DuplicateFile& item)
                      {
                          return gone.contains(item.id);
                      });
    }
    QString text;
    if (!gone.isEmpty())
    {
        const QString size = sizeText(bytes);
        text = gone.size() == 1
                   ? tr("1 file was moved to the Trash. Emptying the Trash frees %1.").arg(size)
                   : tr("%1 files were moved to the Trash. Emptying the Trash frees %2.")
                         .arg(gone.size())
                         .arg(size);
    }
    if (stillThere > 0)
    {
        text += (text.isEmpty() ? QString() : QStringLiteral(" ")) +
                TrashMover::stillThereText(stillThere);
    }
    setMessage(text);
    setState(State::Idle);
    regroup();
    library_->rescanNow();
}

} // namespace fezbeky
