// SPDX-License-Identifier: MIT
#pragma once

#include "library/DuplicateChecker.hpp"

#include <QHash>
#include <QSet>

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace fezbeky
{

struct DuplicateFile
{
    int id = 0;
    std::int64_t videoId = 0;
    std::size_t set = 0; // files in the same set are identical
    DuplicateChecker::Copy file;
};

// Files that show the same video, the one most likely worth keeping first.
struct DuplicateGroup
{
    std::vector<DuplicateFile> files;
    QSet<std::size_t> unsure; // sets that only might belong here

    // What removing all but the first would free.
    std::int64_t extraBytes() const;
};

// Decides which files are listed together, and in what order. A plain calculation: the same input
// always gives the same groups.
class DuplicateGrouping
{
public:
    using Set = std::vector<DuplicateFile>; // identical files

    // How alike pairs of videos are, in percent. Below 0 if they look alike but can't be told
    // apart, see StripComparer::percent. Pairs that aren't alike are left out.
    class Percentages
    {
    public:
        void set(std::int64_t a, std::int64_t b, int percent);
        std::optional<int> of(std::int64_t a, std::int64_t b) const;

    private:
        using Pair = std::pair<std::int64_t, std::int64_t>; // the lower video id first
        static Pair pair(std::int64_t a, std::int64_t b);

        std::map<Pair, int> percents_;
    };

    struct VideoFacts
    {
        std::int64_t durationMs = 0;
        std::int64_t pixels = 0;
    };

    // Lists videos together that are at least this alike, in percent; at 100 only identical files.
    // Every group is built around its longest video, so that each percentage is against the same
    // one, and shorter versions come with the one they are part of. The group that frees the most
    // space comes first.
    static std::vector<DuplicateGroup> group(const std::vector<Set>& sets,
                                             const Percentages& percentages,
                                             const QHash<std::int64_t, VideoFacts>& facts,
                                             int leastAlike);
};

} // namespace fezbeky
