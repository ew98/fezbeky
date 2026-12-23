// SPDX-License-Identifier: MIT
#pragma once

#include "db/ComparisonStore.hpp"
#include "duplicates/DuplicateGrouping.hpp"
#include "duplicates/StripComparer.hpp"
#include "library/DuplicateChecker.hpp"

#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QString>
#include <QThreadPool>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <future>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace fezbeky
{

class LibraryService;

struct DuplicateResults
{
    DuplicateChecker::Result files;
    // Only pairs from DuplicateSearch::kLeastAlike, and those that can't be told apart.
    DuplicateGrouping::Percentages percentages;
    int notCompared = 0; // videos without usable pictures
    bool lookFailed = false;
};

// Searches the library for identical files, and for other versions of videos by their pictures,
// on a thread of its own. Everything public belongs to the window's thread, signals included.
class DuplicateSearch : public QObject
{
    Q_OBJECT

public:
    static constexpr int kLeastAlike = 30; // percent

    // saved: where results are kept, to make the next search quick. library has to outlive this.
    DuplicateSearch(LibraryService& library, std::filesystem::path saved,
                    QObject* parent = nullptr);
    // Stops a search and waits for its thread.
    ~DuplicateSearch() override;

    // Every start is answered once, with finished. Ignored while a search is running.
    void start();
    // Ends a search within moments, or at once while the folders are still checked: finished then
    // comes before this returns.
    void cancel();
    // A search stands still while paused. It stops within a few seconds and goes on where it was.
    void setPaused(bool paused);

signals:
    void progressed(double progress, const QString& step);
    void finished(const fezbeky::DuplicateResults& results);

private:
    void check(const std::vector<DuplicateChecker::Group>& candidates);
    void finish(DuplicateResults results);

    // These run on the pool's thread.
    void compare(DuplicateResults& found, const QHash<std::int64_t, std::int64_t>& durations);
    std::optional<std::vector<QByteArray>> look(const std::filesystem::path& file,
                                                const std::vector<std::int64_t>& timesMs);
    void report(double progress, const QString& step);
    void waitWhilePaused() const;
    std::int64_t stripTime(std::int64_t videoId) const;

    LibraryService& library_;
    std::filesystem::path saved_;

    // Used by the window's thread.
    bool running_ = false;
    bool checkingFolders_ = false; // waiting for the library to rescan, before comparing
    // The question the pool's thread is waiting on.
    std::shared_ptr<std::promise<std::optional<std::vector<QByteArray>>>> answer_;
    std::int64_t lookJob_ = 0;

    // Used by both.
    std::atomic<bool> cancel_{false};
    std::atomic<bool> paused_{false};

    // Used by the pool's one thread, and kept to make searching again quick.
    std::optional<ComparisonStore> store_;
    std::map<std::pair<std::int64_t, qint64>, std::optional<StripComparer::Video>> videos_;
    std::map<ComparisonStore::Pair, int> compared_;
    QElapsedTimer sinceReport_; // also by the window's thread, before the pool's starts

    QThreadPool pool_;
};

} // namespace fezbeky
