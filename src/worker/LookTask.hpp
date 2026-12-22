// SPDX-License-Identifier: MIT
#pragma once

#include <QByteArray>
#include <QObject>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace fezbeky
{

// Reads pictures at exact times from one video, for the app to compare videos with. Runs on its
// own thread, so it doesn't wait for the indexer.
class LookTask : public QObject
{
    Q_OBJECT

public:
    static constexpr int kSide = 96;

    void run(std::int64_t job, const std::filesystem::path& file,
             const std::vector<std::int64_t>& timesMs);
    // Only this job is wanted from now on: an older one stops. Called from another thread.
    void expect(std::int64_t job);

signals:
    // One picture for each time; empty ones could not be read.
    void looked(std::int64_t job, const std::vector<QByteArray>& pictures);

private:
    std::atomic<std::int64_t> wanted_{0};
};

} // namespace fezbeky
