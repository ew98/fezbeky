// SPDX-License-Identifier: MIT
#pragma once

#include "worker/PauseGate.hpp"

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace fezbeky
{

class DerivedStore;

struct IndexCandidate
{
    std::int64_t videoId = 0;
    std::int64_t volumeId = 0;
    QByteArray relPath;
    std::int64_t mtimeNs = 0;
};

// Reads video details and makes posters, newest videos first, then makes the picture strips, all
// on its own thread. Strips take longest, so they come after every poster and stop when there is
// something new to read. Each file is recorded as running before it is opened, so a crash is
// blamed on that file.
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
    static constexpr int kStripSide = 192;
    static constexpr int kMaxAttempts = 5;

    // gate: held up here between files, and between the pictures of a strip. It has to outlive
    // this.
    IndexTask(Paths paths, PauseGate& gate);

    // volume id -> where it is mounted now
    void run(const QHash<std::int64_t, QByteArray>& mounts);
    // For good: a run that follows ends at once, too.
    void cancel();
    // Finish early, after the video being read, because run is wanted again. Both may be called
    // from another thread.
    void setHurry(bool hurry);

signals:
    void started(std::int64_t videoId, const QByteArray& file);
    void indexed(std::int64_t videoId, bool ok, const QString& error);
    // Also sent every few seconds during one strip, to show that it is still being made.
    void stripping(std::int64_t videoId, const QByteArray& file, int left);
    void stripped(std::int64_t videoId, bool ok, const QString& error);
    // done: files read this time; unreachable: skipped because their drive is not mounted.
    void idle(int recoveredCrashes, int done, int unreachable);

private:
    void makeStrips(DerivedStore& derived, const std::vector<IndexCandidate>& videos,
                    const QHash<std::int64_t, QByteArray>& mounts);
    // False if the picture can't be saved, for example because the disk is full.
    bool savePicture(const std::filesystem::path& file, const QByteArray& bytes);
    void removeLeftovers(DerivedStore& derived, const QSet<std::int64_t>& videoIds) const;

    Paths paths_;
    PauseGate& gate_;
    std::atomic<bool> cancel_{false};
    std::atomic<bool> hurry_{false};
    bool recovered_ = false;
    bool canSavePictures_ = true; // in this run
    // Videos read since the indexer started, for details and posters, and for strips.
    QSet<std::int64_t> tried_;
    QSet<std::int64_t> triedStrips_;
};

} // namespace fezbeky
