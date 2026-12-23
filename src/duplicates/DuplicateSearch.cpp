// SPDX-License-Identifier: MIT
#include "duplicates/DuplicateSearch.hpp"

#include "catalog/LibraryService.hpp"
#include "core/LowPriority.hpp"
#include "core/PictureStrip.hpp"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QThread>

#include <algorithm>
#include <chrono>
#include <utility>

namespace fezbeky
{

DuplicateSearch::DuplicateSearch(LibraryService& library, std::filesystem::path saved,
                                 QObject* parent)
    : QObject(parent), library_(library), saved_(std::move(saved))
{
    pool_.setMaxThreadCount(1);
    connect(&library_, &LibraryService::copiesFound, this,
            [this](const std::vector<DuplicateChecker::Group>& candidates)
            {
                if (running_)
                {
                    check(candidates);
                }
            });
    connect(&library_, &LibraryService::foldersChecked, this,
            [this]
            {
                if (running_ && checkingFolders_)
                {
                    checkingFolders_ = false;
                    report(0, tr("Comparing files"));
                    library_.findCopies();
                }
            });
    connect(&library_, &LibraryService::looked, this,
            [this](std::int64_t job, const std::vector<QByteArray>& pictures)
            {
                if (answer_ && (job == lookJob_ || job == 0))
                {
                    answer_->set_value(job == 0 ? std::nullopt : std::make_optional(pictures));
                    answer_.reset();
                }
            });
}

DuplicateSearch::~DuplicateSearch()
{
    cancel_ = true;
    pool_.waitForDone();
}

void DuplicateSearch::start()
{
    if (running_)
    {
        return;
    }
    running_ = true;
    cancel_ = false;
    // The library can be behind the disk, as right after folders were renamed, and the search
    // reads the files themselves.
    checkingFolders_ = true;
    library_.checkFolders();
}

void DuplicateSearch::cancel()
{
    if (!running_)
    {
        return;
    }
    cancel_ = true;
    if (std::exchange(checkingFolders_, false))
    {
        finish({}); // nothing is running yet, and the check can take long on a slow drive
    }
}

void DuplicateSearch::setPaused(bool paused)
{
    paused_ = paused;
}

void DuplicateSearch::finish(DuplicateResults results)
{
    answer_.reset();
    running_ = false;
    // It can be stopped after the search itself is done.
    results.files.cancelled = results.files.cancelled || cancel_;
    emit finished(results);
}

void DuplicateSearch::waitWhilePaused() const
{
    while (paused_ && !cancel_)
    {
        QThread::msleep(100);
    }
}

std::int64_t DuplicateSearch::stripTime(std::int64_t videoId) const
{
    const QFileInfo strip(
        QFile::decodeName(PictureStrip::file(library_.thumbnailFolder(), videoId).c_str()));
    return strip.exists() ? strip.lastModified().toMSecsSinceEpoch() : 0;
}

void DuplicateSearch::report(double progress, const QString& step)
{
    if (sinceReport_.isValid() && sinceReport_.elapsed() < 100)
    {
        return;
    }
    sinceReport_.start();
    QMetaObject::invokeMethod(this,
                              [this, progress, step]
                              {
                                  emit progressed(progress, step);
                              });
}

void DuplicateSearch::check(const std::vector<DuplicateChecker::Group>& candidates)
{
    QHash<std::int64_t, std::int64_t> durations;
    if (const auto snapshot = library_.snapshot())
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
            DuplicateResults found;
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
                                          finish(found);
                                      });
        });
}

void DuplicateSearch::compare(DuplicateResults& found,
                              const QHash<std::int64_t, std::int64_t>& durations)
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
                PictureStrip::file(library_.thumbnailFolder(), group.videoId).c_str()));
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
                found.percentages.set(part.id, whole.id, known->second);
            }
        }
    }
    qInfo("Duplicates: compared %zu videos, looking closer at %d pairs, in %.1f s", entries.size(),
          lookedAt, static_cast<double>(sinceStart.elapsed()) / 1000.0);
}

std::optional<std::vector<QByteArray>>
DuplicateSearch::look(const std::filesystem::path& file, const std::vector<std::int64_t>& timesMs)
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
                                      library_.look(++lookJob_, file, times);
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

} // namespace fezbeky
