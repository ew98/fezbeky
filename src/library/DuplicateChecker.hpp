// SPDX-License-Identifier: MIT
#pragma once

#include "db/ComparisonStore.hpp"

#include <QByteArray>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <vector>

namespace fezbeky
{

// Finds out which files are truly identical by reading them in full. The library's own identity
// looks at only three samples of a file, which is not enough to remove one.
class DuplicateChecker
{
public:
    struct Copy
    {
        std::filesystem::path path;
        std::int64_t size = 0;
        std::int64_t mtimeNs = 0;
    };

    struct Group
    {
        std::int64_t videoId = 0;
        std::vector<Copy> copies;
    };

    struct Result
    {
        std::vector<Group> groups; // each with at least two identical files
        // One readable file of every video that isn't in groups.
        std::vector<Group> singles;
        int different = 0; // looked alike, but their contents differ
        int unreadable = 0;
        bool cancelled = false;
    };

    // store: keeps the hashes of files that were read.
    // candidates: each video's files, which the library takes for the same. One file reached by
    // several paths counts once. progress gets the bytes read so far and in total.
    static Result check(const std::vector<Group>& candidates, ComparisonStore& store,
                        const std::atomic<bool>& cancel,
                        const std::function<void(std::int64_t, std::int64_t)>& progress);

    // Whether the file is there and hasn't changed since it was checked.
    static bool isUnchanged(const Copy& copy);

private:
    // Empty if the file can't be read, changed meanwhile, or the check was cancelled.
    static QByteArray digest(const Copy& copy, ComparisonStore& store,
                             const std::atomic<bool>& cancel,
                             const std::function<void(std::int64_t)>& read);
};

} // namespace fezbeky
