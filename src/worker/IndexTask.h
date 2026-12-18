// SPDX-License-Identifier: MIT
#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>

#include <atomic>
#include <cstdint>
#include <filesystem>

namespace fezbeky
{

// Reads video details and makes posters, newest videos first, on its own thread. Each file is
// recorded as running before it is opened, so a crash is blamed on that file.
class IndexTask : public QObject
{
    Q_OBJECT

public:
    struct Paths
    {
        std::filesystem::path libraryDb;
        std::filesystem::path derivedDb;
        std::filesystem::path thumbnails;
        bool previousCrashed = false;
    };

    static constexpr int kPosterSide = 480;
    static constexpr int kMaxAttempts = 5;

    explicit IndexTask(Paths paths);

    // volume id -> where it is mounted now
    void run(const QHash<std::int64_t, QByteArray>& mounts);
    void cancel();

signals:
    void started(std::int64_t videoId);
    void indexed(std::int64_t videoId, bool ok, const QString& error);
    // done: files read this time; unreachable: skipped because their drive is not mounted.
    void idle(int recoveredCrashes, int done, int unreachable);

private:
    Paths paths_;
    std::atomic<bool> cancel_{false};
    bool recovered_ = false;
    QSet<std::int64_t> tried_; // videos read since the indexer started
};

} // namespace fezbeky
