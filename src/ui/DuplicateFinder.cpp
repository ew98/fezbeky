// SPDX-License-Identifier: MIT
#include "ui/DuplicateFinder.hpp"

#include "core/LowPriority.hpp"
#include "core/PictureStrip.hpp"
#include "library/SourceFile.hpp"
#include "ui/Duration.hpp"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QThread>

#include <algorithm>
#include <chrono>

namespace fezbeky
{

DuplicateFinder::DuplicateFinder(LibraryService* library, std::unique_ptr<FileTrash> trash,
                                 std::filesystem::path saved, QObject* parent)
    : QObject(parent), library_(library), trash_(std::move(trash)), saved_(std::move(saved))
{
    pool_.setMaxThreadCount(1);
    moveTimer_.setInterval(250);
    connect(&moveTimer_, &QTimer::timeout, this, &DuplicateFinder::lookForMoved);
    connect(library_, &LibraryService::copiesFound, this,
            [this](const std::vector<DuplicateChecker::Group>& candidates)
            {
                if (state_ == State::Searching)
                {
                    check(candidates);
                }
            });
    connect(library_, &LibraryService::foldersChecked, this,
            [this]
            {
                if (state_ == State::Searching && checkingFolders_)
                {
                    checkingFolders_ = false;
                    if (cancel_)
                    {
                        Found cancelled;
                        cancelled.files.cancelled = true;
                        show(cancelled);
                        return;
                    }
                    report(0, tr("Comparing files"));
                    library_->findCopies();
                }
            });
    // Thumbnails and details can arrive after the search.
    connect(library_, &LibraryService::snapshotChanged, this, &DuplicateFinder::publish);
    connect(library_, &LibraryService::restoreStarted, this, &DuplicateFinder::discard);
    connect(library_, &LibraryService::looked, this,
            [this](std::int64_t job, const std::vector<QByteArray>& pictures)
            {
                if (answer_ && (job == lookJob_ || job == 0))
                {
                    answer_->set_value(job == 0 ? std::nullopt : std::make_optional(pictures));
                    answer_.reset();
                }
            });
    connect(trash_.get(), &FileTrash::asked, this,
            [this](bool ok, const QString& error)
            {
                if (state_ != State::Moving)
                {
                    return;
                }
                if (!ok)
                {
                    qWarning("The file manager did not take the request: %s", qPrintable(error));
                    moving_.clear();
                    setMessage(tr("Nothing was moved. The Files app, which moves files to the "
                                  "Trash, can't be reached: %1")
                                   .arg(error));
                    setState(State::Idle);
                    return;
                }
                sinceAsked_.start();
                moveTimer_.start();
            });
}

DuplicateFinder::~DuplicateFinder()
{
    cancel_ = true;
    pool_.waitForDone();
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
    for (const Group& group : groups_)
    {
        for (const Item& item : group.items)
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
    for (const Group& group : groups_)
    {
        extra += static_cast<int>(group.items.size()) - 1;
        bytes += savedBy(group);
    }
    const QString videos = groups_.size() == 1
                               ? tr("1 video has duplicates")
                               : tr("%1 videos have duplicates").arg(groups_.size());
    return extra == 1 ? tr("%1: 1 extra file, %2").arg(videos, sizeText(bytes))
                      : tr("%1: %2 extra files, %3").arg(videos).arg(extra).arg(sizeText(bytes));
}

std::int64_t DuplicateFinder::savedBy(const Group& group)
{
    std::int64_t bytes = 0;
    for (std::size_t i = 1; i < group.items.size(); ++i)
    {
        bytes += group.items[i].file.size;
    }
    return bytes;
}

QString DuplicateFinder::sizeText(std::int64_t bytes)
{
    return QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeSIFormat);
}

DuplicateFinder::Pair DuplicateFinder::pair(std::int64_t a, std::int64_t b)
{
    return {std::min(a, b), std::max(a, b)};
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
    moveTimeout_ = ms;
}

void DuplicateFinder::search()
{
    if (state_ != State::Idle)
    {
        return;
    }
    clearResults();
    cancel_ = false;
    progress_ = 0;
    step_.clear();
    emit progressChanged();
    step_ = tr("Checking the video folders");
    setState(State::Searching);
    // The library can be behind the disk, as right after folders were renamed, and the search
    // reads the files themselves.
    checkingFolders_ = true;
    library_->checkFolders();
}

void DuplicateFinder::clearResults()
{
    searched_ = false;
    groups_.clear();
    sets_.clear();
    scores_.clear();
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
    if (state_ == State::Searching)
    {
        cancel_ = true;
    }
}

void DuplicateFinder::setPaused(bool paused)
{
    paused_ = paused;
}

void DuplicateFinder::waitWhilePaused() const
{
    while (paused_ && !cancel_)
    {
        QThread::msleep(100);
    }
}

std::int64_t DuplicateFinder::stripTime(std::int64_t videoId) const
{
    const QFileInfo strip(
        QFile::decodeName(PictureStrip::file(library_->thumbnailFolder(), videoId).c_str()));
    return strip.exists() ? strip.lastModified().toMSecsSinceEpoch() : 0;
}

void DuplicateFinder::report(double progress, const QString& step)
{
    if (sinceReport_.isValid() && sinceReport_.elapsed() < 100)
    {
        return;
    }
    sinceReport_.start();
    QMetaObject::invokeMethod(this,
                              [this, progress, step]
                              {
                                  progress_ = progress;
                                  step_ = step;
                                  emit progressChanged();
                              });
}

void DuplicateFinder::check(const std::vector<DuplicateChecker::Group>& candidates)
{
    QHash<std::int64_t, std::int64_t> durations;
    if (const auto snapshot = library_->snapshot())
    {
        for (const TileData& tile : snapshot->videos)
        {
            durations.insert(tile.id, tile.durationMs);
        }
    }
    pool_.start(
        [this, candidates, durations]
        {
            LowPriority::enter(); // the thread does nothing else
            waitWhilePaused();
            if (!store_)
            {
                store_.emplace(saved_, StripComparer::kRevision);
                store_->prune(
                    [this](std::int64_t videoId)
                    {
                        return stripTime(videoId);
                    });
                compared_ = store_->percentages();
            }
            Found found;
            found.files = DuplicateChecker::check(candidates, *store_, cancel_,
                                                  [this](std::int64_t done, std::int64_t total)
                                                  {
                                                      waitWhilePaused();
                                                      if (total > 0)
                                                      {
                                                          report(static_cast<double>(done) /
                                                                     static_cast<double>(total),
                                                                 tr("Comparing files"));
                                                      }
                                                  });
            if (!cancel_)
            {
                compare(found, durations);
            }
            found.files.cancelled = cancel_;
            QMetaObject::invokeMethod(this,
                                      [this, found]
                                      {
                                          show(found);
                                      });
        });
}

void DuplicateFinder::compare(Found& found, const QHash<std::int64_t, std::int64_t>& durations)
{
    struct Entry
    {
        std::int64_t id = 0;
        qint64 stamp = 0; // of its strip
        std::filesystem::path file;
        const StripComparer::Video* video = nullptr;
    };
    std::vector<Entry> entries;
    QSet<std::int64_t> seen;
    const std::size_t total = found.files.groups.size() + found.files.singles.size();
    std::size_t done = 0;
    for (const auto* list : {&found.files.groups, &found.files.singles})
    {
        for (const DuplicateChecker::Group& group : *list)
        {
            if (cancel_)
            {
                return;
            }
            waitWhilePaused();
            report(static_cast<double>(++done) / static_cast<double>(total),
                   tr("Reading pictures"));
            if (seen.contains(group.videoId))
            {
                continue;
            }
            seen.insert(group.videoId);
            Entry entry{group.videoId, 0, group.copies.front().path, nullptr};
            QFile strip(QFile::decodeName(
                PictureStrip::file(library_->thumbnailFolder(), group.videoId).c_str()));
            if (strip.open(QIODevice::ReadOnly))
            {
                entry.stamp = stripTime(entry.id);
                auto known = videos_.find({entry.id, entry.stamp});
                if (known == videos_.end())
                {
                    known =
                        videos_
                            .emplace(std::pair{entry.id, entry.stamp}, StripComparer::read(strip))
                            .first;
                    if (known->second && durations.value(entry.id) > 0)
                    {
                        known->second->lengthMs = durations.value(entry.id);
                    }
                }
                entry.video = known->second ? &*known->second : nullptr;
            }
            if (entry.video == nullptr)
            {
                ++found.notCompared;
                continue;
            }
            entries.push_back(entry);
        }
    }
    const double pairs = static_cast<double>(entries.size()) *
                         static_cast<double>(std::max<std::size_t>(entries.size(), 1) - 1) / 2;
    double compared = 0;
    int failures = 0;
    int lookedAt = 0; // pairs
    QElapsedTimer sinceStart;
    sinceStart.start();
    for (std::size_t i = 0; i < entries.size(); ++i)
    {
        for (std::size_t j = i + 1; j < entries.size(); ++j)
        {
            if (cancel_)
            {
                return;
            }
            waitWhilePaused();
            report(compared++ / pairs, tr("Comparing pictures"));
            const bool longer = StripComparer::isLonger(*entries[i].video, *entries[j].video);
            const Entry& part = longer ? entries[j] : entries[i];
            const Entry& whole = longer ? entries[i] : entries[j];
            const ComparisonStore::Pair key{part.id, part.stamp, whole.id, whole.stamp};
            auto known = compared_.find(key);
            if (known == compared_.end())
            {
                bool failed = false;
                bool looked = false;
                const int percent = StripComparer::percent(
                    *part.video, *whole.video,
                    [&](const std::vector<std::int64_t>& times)
                    {
                        looked = true;
                        auto pictures = look(whole.file, times);
                        failed = failed || !pictures;
                        return pictures.value_or(std::vector<QByteArray>(times.size()));
                    });
                lookedAt += looked ? 1 : 0;
                if (failed)
                {
                    found.lookFailed = true;
                    if (++failures >= 3)
                    {
                        return; // keep what there is
                    }
                    continue;
                }
                known = compared_.emplace(key, percent).first;
                if (looked) // the others take no time
                {
                    store_->savePercentage(key, percent);
                }
            }
            if (known->second >= kLeastAlike || known->second < 0)
            {
                found.alike[pair(part.id, whole.id)] = known->second;
            }
        }
    }
    qInfo("Duplicates: compared %zu videos, looking closer at %d pairs, in %.1f s", entries.size(),
          lookedAt, static_cast<double>(sinceStart.elapsed()) / 1000.0);
}

std::optional<std::vector<QByteArray>>
DuplicateFinder::look(const std::filesystem::path& file, const std::vector<std::int64_t>& timesMs)
{
    // In parts, because a message to the worker and back has a size limit.
    constexpr std::size_t kMost = 25;
    std::vector<QByteArray> result;
    for (std::size_t from = 0; from < timesMs.size(); from += kMost)
    {
        waitWhilePaused();
        const std::vector<std::int64_t> times(
            timesMs.begin() + static_cast<std::ptrdiff_t>(from),
            timesMs.begin() + static_cast<std::ptrdiff_t>(std::min(from + kMost, timesMs.size())));
        auto answer = std::make_shared<std::promise<std::optional<std::vector<QByteArray>>>>();
        auto future = answer->get_future();
        QMetaObject::invokeMethod(this,
                                  [this, answer, file, times]
                                  {
                                      answer_ = answer;
                                      library_->look(++lookJob_, file, times);
                                  });
        // The worker gives up after a minute itself, so this is for when it can't answer.
        const auto giveUp = std::chrono::steady_clock::now() + std::chrono::seconds(90);
        while (future.wait_for(std::chrono::milliseconds(50)) != std::future_status::ready)
        {
            if (cancel_ || std::chrono::steady_clock::now() > giveUp)
            {
                return std::nullopt;
            }
        }
        const auto part = future.get();
        if (!part || part->size() != times.size())
        {
            return std::nullopt;
        }
        result.insert(result.end(), part->begin(), part->end());
    }
    return result;
}

void DuplicateFinder::show(const Found& found)
{
    answer_.reset();
    setState(State::Idle);
    if (found.files.cancelled || cancel_) // it can be stopped after the search itself is done
    {
        setMessage(
            tr("The search was stopped. What it has compared so far is kept for the next one."));
        return;
    }
    searched_ = true;
    scores_ = found.alike;
    for (const auto* list : {&found.files.groups, &found.files.singles})
    {
        for (const DuplicateChecker::Group& group : *list)
        {
            std::vector<Item> set;
            for (const DuplicateChecker::Copy& copy : group.copies)
            {
                set.push_back(Item{nextId_++, group.videoId, sets_.size(), copy});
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
    struct Facts
    {
        std::int64_t durationMs = 0;
        std::int64_t pixels = 0;
    };
    QHash<std::int64_t, Facts> facts;
    if (const auto snapshot = library_->snapshot())
    {
        for (const TileData& tile : snapshot->videos)
        {
            facts.insert(tile.id, Facts{tile.durationMs, std::int64_t{tile.width} * tile.height});
        }
    }
    // Every group is built around its longest video, so that each percentage is against the same
    // one, and shorter versions come with the one they are part of.
    std::vector<const std::vector<Item>*> order;
    for (const std::vector<Item>& set : sets_)
    {
        if (!set.empty())
        {
            order.push_back(&set);
        }
    }
    std::stable_sort(order.begin(), order.end(),
                     [&facts](const auto* a, const auto* b)
                     {
                         return facts.value(a->front().videoId).durationMs >
                                facts.value(b->front().videoId).durationMs;
                     });
    groups_.clear();
    std::vector<bool> taken(order.size(), false);
    std::vector<std::vector<const std::vector<Item>*>> found(order.size());
    for (std::size_t i = 0; i < order.size(); ++i)
    {
        if (taken[i])
        {
            continue;
        }
        std::vector<const std::vector<Item>*>& members = found[i];
        members.push_back(order[i]);
        for (std::size_t j = i + 1; j < order.size() && alike_ < 100; ++j)
        {
            const auto score =
                scores_.find(pair(order[i]->front().videoId, order[j]->front().videoId));
            if (!taken[j] && score != scores_.end() && score->second >= alike_)
            {
                taken[j] = true;
                members.push_back(order[j]);
            }
        }
    }
    // Then those that look alike but can't be told apart, for the user to judge. They come after
    // the others, so that they don't take a video from the group it surely belongs to.
    for (std::size_t i = 0; i < order.size(); ++i)
    {
        if (found[i].empty())
        {
            continue;
        }
        std::vector<const std::vector<Item>*>& members = found[i];
        std::vector<const std::vector<Item>*> unsure;
        for (std::size_t j = i + 1; j < order.size() && alike_ < 100; ++j)
        {
            const auto score =
                scores_.find(pair(order[i]->front().videoId, order[j]->front().videoId));
            if (!found[j].empty() && score != scores_.end() && score->second < 0)
            {
                unsure.insert(unsure.end(), found[j].begin(), found[j].end());
                found[j].clear();
            }
        }
        // First the one most likely worth keeping: of the full-length ones, the sharpest, then the
        // largest.
        const std::int64_t full = facts.value(order[i]->front().videoId).durationMs * 95 / 100;
        const auto worth = [&](const std::vector<Item>* set)
        {
            const Facts fact = facts.value(set->front().videoId);
            return std::tuple(fact.durationMs >= full, fact.pixels, set->front().file.size);
        };
        std::stable_sort(members.begin(), members.end(),
                         [&worth](const auto* a, const auto* b)
                         {
                             return worth(a) > worth(b);
                         });
        members.insert(members.end(), unsure.begin(), unsure.end());
        Group group;
        for (const std::vector<Item>* set : unsure)
        {
            group.unsure.insert(set->front().set);
        }
        for (const std::vector<Item>* set : members)
        {
            group.items.insert(group.items.end(), set->begin(), set->end());
        }
        if (group.items.size() > 1)
        {
            groups_.push_back(std::move(group));
        }
    }
    // What frees the most space first.
    std::stable_sort(groups_.begin(), groups_.end(),
                     [](const Group& a, const Group& b)
                     {
                         return savedBy(a) > savedBy(b);
                     });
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
    for (const Group& group : groups_)
    {
        QVariantList copies;
        QSet<std::size_t> sets;
        const Item& first = group.items.front();
        for (const Item& item : group.items)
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
                const auto score = scores_.find(pair(first.videoId, item.videoId));
                // 100% would read as identical.
                match =
                    group.unsure.contains(item.set) || (score != scores_.end() && score->second < 0)
                        ? tr("Might be alike")
                    : score != scores_.end() ? tr("%1% alike").arg(std::min(score->second, 99))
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
    return static_cast<int>(std::count_if(groups_[group].items.begin(), groups_[group].items.end(),
                                          [this](const Item& item)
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
        for (const Item& item : groups_[i].items)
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
    for (const Group& group : groups_)
    {
        QSet<std::size_t> sets;
        for (const Item& item : group.items)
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
    for (const Group& group : groups_)
    {
        QSet<std::size_t> staying;
        for (const Item& item : group.items)
        {
            if (!selected_.contains(item.id))
            {
                staying.insert(item.set);
            }
        }
        for (const Item& item : group.items)
        {
            count += selected_.contains(item.id) && !staying.contains(item.set) ? 1 : 0;
        }
    }
    return count;
}

QStringList DuplicateFinder::selectedPaths() const
{
    QStringList paths;
    for (const Group& group : groups_)
    {
        for (const Item& item : group.items)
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
    for (const Group& group : groups_)
    {
        const bool chosen = std::any_of(group.items.begin(), group.items.end(),
                                        [this](const Item& item)
                                        {
                                            return selected_.contains(item.id);
                                        });
        if (!chosen)
        {
            continue;
        }
        // Looked at again now: files can change between the search and the confirmation.
        const bool oneStays = std::any_of(group.items.begin(), group.items.end(),
                                          [this](const Item& item)
                                          {
                                              return !selected_.contains(item.id) &&
                                                     DuplicateChecker::isUnchanged(item.file);
                                          });
        for (const Item& item : group.items)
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
    trash_->request(files);
}

void DuplicateFinder::play(int copyId)
{
    for (const Group& group : groups_)
    {
        for (const Item& item : group.items)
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

void DuplicateFinder::lookForMoved()
{
    QSet<int> gone;
    std::int64_t bytes = 0;
    for (const Item& item : moving_)
    {
        if (SourceFile::isGone(item.file.path))
        {
            gone.insert(item.id);
            bytes += item.file.size;
        }
    }
    const qsizetype left = static_cast<qsizetype>(moving_.size()) - gone.size();
    if (left > 0 && sinceAsked_.elapsed() < moveTimeout_)
    {
        return;
    }
    moveTimer_.stop();
    moving_.clear();
    for (const Group& group : groups_)
    {
        const auto kept = std::find_if(group.items.begin(), group.items.end(),
                                       [&gone](const Item& item)
                                       {
                                           return !gone.contains(item.id);
                                       });
        for (const Item& item : group.items)
        {
            const bool fileLeft =
                std::any_of(group.items.begin(), group.items.end(),
                            [&](const Item& other)
                            {
                                return other.videoId == item.videoId && !gone.contains(other.id);
                            });
            if (!fileLeft && kept != group.items.end())
            {
                // The last file of this version: its tags and categories go to the one that stays.
                library_->addLabelsOf(item.videoId, kept->videoId);
            }
        }
    }
    // Out of the library at once, rather than after the next scan.
    QList<std::int64_t> removed;
    for (const std::vector<Item>& set : sets_)
    {
        for (const Item& item : set)
        {
            if (gone.contains(item.id))
            {
                removed.append(item.videoId);
            }
        }
    }
    library_->forgetRemoved(removed);
    for (std::vector<Item>& set : sets_)
    {
        std::erase_if(set,
                      [&gone](const Item& item)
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
    if (left > 0)
    {
        text += (text.isEmpty() ? QString() : QStringLiteral(" ")) +
                tr("Still in place: %1. The Files app may be asking you something, or may not be "
                   "allowed to move them.")
                    .arg(left);
    }
    setMessage(text);
    setState(State::Idle);
    regroup();
    library_->rescanNow();
}

} // namespace fezbeky
