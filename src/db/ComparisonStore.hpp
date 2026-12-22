// SPDX-License-Identifier: MIT
#pragma once

#include "db/Database.hpp"

#include <QByteArray>

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>

namespace fezbeky
{

// What searches for duplicates have worked out, so that the next one, also after a restart, only
// has to do what is new. It can all be worked out again, so a file that can't be used is replaced,
// and if that fails too, results are only kept in memory. Nothing here throws.
class ComparisonStore
{
public:
    static constexpr int kSchemaVersion = 1;

    // The shorter video's id, the time of its picture strip, and the same of the longer one.
    using Pair = std::array<std::int64_t, 4>;

    // revision: of the way videos are compared. Percentages from another one are dropped.
    ComparisonStore(const std::filesystem::path& file, int revision);

    // The hash of a file's contents, if it was read when it had this size and time.
    QByteArray digest(const std::filesystem::path& path, std::int64_t size, std::int64_t mtimeNs);
    void saveDigest(const std::filesystem::path& path, std::int64_t size, std::int64_t mtimeNs,
                    const QByteArray& digest);

    std::map<Pair, int> percentages();
    void savePercentage(const Pair& pair, int percent);

    // Drops what is about files that were deleted, and about strips that were replaced. stripTime
    // returns the time of a video's strip now, or 0.
    void prune(const std::function<std::int64_t(std::int64_t)>& stripTime);

private:
    void open(const std::filesystem::path& file, int revision);

    std::optional<Database> db_;
};

} // namespace fezbeky
