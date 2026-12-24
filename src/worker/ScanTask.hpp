// SPDX-License-Identifier: MIT
#pragma once

#include "core/ScanEntry.hpp"
#include "worker/PauseGate.hpp"

#include <QByteArray>
#include <QList>
#include <QObject>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace fezbeky
{

struct ScanRequest
{
    std::int64_t job = 0;
    std::int64_t volumeId = 0;
    std::filesystem::path mountPoint;
    std::filesystem::path folder;
};

// Runs scans on its own thread. Files whose size and modification time match the library are not
// read; others are hashed to find their identity.
class ScanTask : public QObject
{
    Q_OBJECT

public:
    static constexpr int kBatch = 200;

    // gate: held up here between files. It has to outlive this.
    ScanTask(std::filesystem::path libraryDb, PauseGate& gate);

    void scan(const fezbeky::ScanRequest& request);
    void cancel();

signals:
    void found(std::int64_t job, std::int64_t volumeId,
               const std::vector<fezbeky::ScanEntry>& entries);
    void finished(std::int64_t job, std::int64_t volumeId, const QByteArray& relPrefix,
                  const QList<QByteArray>& unreadable, bool rootMissing, bool cancelled,
                  int settling);

private:
    std::filesystem::path libraryDb_;
    PauseGate& gate_;
    std::atomic<bool> cancel_{false};
};

} // namespace fezbeky
