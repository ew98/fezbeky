// SPDX-License-Identifier: MIT
#include "duplicates/DuplicateGrouping.hpp"

#include <algorithm>
#include <tuple>

namespace fezbeky
{

namespace
{

using Set = DuplicateGrouping::Set;
using Percentages = DuplicateGrouping::Percentages;
using Facts = QHash<std::int64_t, DuplicateGrouping::VideoFacts>;

class Grouper
{
public:
    Grouper(const std::vector<Set>& sets, const Percentages& percentages, const Facts& facts,
            int leastAlike)
        : percentages_(percentages), facts_(facts), leastAlike_(leastAlike)
    {
        for (const Set& set : sets)
        {
            if (!set.empty())
            {
                longestFirst_.push_back(&set);
            }
        }
        std::stable_sort(longestFirst_.begin(), longestFirst_.end(),
                         [this](const Set* a, const Set* b)
                         {
                             return factsOf(a).durationMs > factsOf(b).durationMs;
                         });
    }

    std::vector<DuplicateGroup> run()
    {
        gatherAlike();
        std::vector<DuplicateGroup> groups;
        for (std::size_t i = 0; i < longestFirst_.size(); ++i)
        {
            if (members_[i].empty())
            {
                continue; // listed with a longer one
            }
            const std::vector<const Set*> unsure = takeUnsure(i);
            sortByWorth(members_[i], factsOf(longestFirst_[i]).durationMs);
            DuplicateGroup group = build(members_[i], unsure);
            if (group.files.size() > 1)
            {
                groups.push_back(std::move(group));
            }
        }
        std::stable_sort(groups.begin(), groups.end(),
                         [](const DuplicateGroup& a, const DuplicateGroup& b)
                         {
                             return a.extraBytes() > b.extraBytes();
                         });
        return groups;
    }

private:
    DuplicateGrouping::VideoFacts factsOf(const Set* set) const
    {
        return facts_.value(set->front().videoId);
    }

    std::optional<int> percent(std::size_t a, std::size_t b) const
    {
        return leastAlike_ < 100 ? percentages_.of(longestFirst_[a]->front().videoId,
                                                   longestFirst_[b]->front().videoId)
                                 : std::nullopt;
    }

    // Puts every video with the longest one it is alike to.
    void gatherAlike()
    {
        members_.assign(longestFirst_.size(), {});
        std::vector<bool> taken(longestFirst_.size(), false);
        for (std::size_t i = 0; i < longestFirst_.size(); ++i)
        {
            if (taken[i])
            {
                continue;
            }
            members_[i].push_back(longestFirst_[i]);
            for (std::size_t j = i + 1; j < longestFirst_.size(); ++j)
            {
                if (!taken[j] && percent(i, j).value_or(-1) >= leastAlike_)
                {
                    taken[j] = true;
                    members_[i].push_back(longestFirst_[j]);
                }
            }
        }
    }

    // Those that look alike but can't be told apart, for the user to judge. Taken only once the
    // others are placed, so that they don't take a video from the group it surely belongs to.
    std::vector<const Set*> takeUnsure(std::size_t i)
    {
        std::vector<const Set*> unsure;
        for (std::size_t j = i + 1; j < longestFirst_.size(); ++j)
        {
            if (!members_[j].empty() && percent(i, j).value_or(0) < 0)
            {
                unsure.insert(unsure.end(), members_[j].begin(), members_[j].end());
                members_[j].clear();
            }
        }
        return unsure;
    }

    // First the one most likely worth keeping: of the full-length ones, the sharpest, then the
    // largest.
    void sortByWorth(std::vector<const Set*>& sets, std::int64_t longestMs) const
    {
        const std::int64_t full = longestMs * 95 / 100;
        const auto worth = [this, full](const Set* set)
        {
            const DuplicateGrouping::VideoFacts facts = factsOf(set);
            return std::tuple(facts.durationMs >= full, facts.pixels, set->front().file.size);
        };
        std::stable_sort(sets.begin(), sets.end(),
                         [&worth](const Set* a, const Set* b)
                         {
                             return worth(a) > worth(b);
                         });
    }

    static DuplicateGroup build(const std::vector<const Set*>& sure,
                                const std::vector<const Set*>& unsure)
    {
        DuplicateGroup group;
        for (const Set* set : sure)
        {
            group.files.insert(group.files.end(), set->begin(), set->end());
        }
        for (const Set* set : unsure)
        {
            group.files.insert(group.files.end(), set->begin(), set->end());
            group.unsure.insert(set->front().set);
        }
        return group;
    }

    const Percentages& percentages_;
    const Facts& facts_;
    int leastAlike_;
    std::vector<const Set*> longestFirst_;
    // For each of longestFirst_, the sets listed with it. Empty if it is listed with another.
    std::vector<std::vector<const Set*>> members_;
};

} // namespace

std::int64_t DuplicateGroup::extraBytes() const
{
    std::int64_t bytes = 0;
    for (std::size_t i = 1; i < files.size(); ++i)
    {
        bytes += files[i].file.size;
    }
    return bytes;
}

DuplicateGrouping::Percentages::Pair DuplicateGrouping::Percentages::pair(std::int64_t a,
                                                                          std::int64_t b)
{
    return {std::min(a, b), std::max(a, b)};
}

void DuplicateGrouping::Percentages::set(std::int64_t a, std::int64_t b, int percent)
{
    percents_[pair(a, b)] = percent;
}

std::optional<int> DuplicateGrouping::Percentages::of(std::int64_t a, std::int64_t b) const
{
    const auto found = percents_.find(pair(a, b));
    return found == percents_.end() ? std::nullopt : std::optional(found->second);
}

std::vector<DuplicateGroup> DuplicateGrouping::group(const std::vector<Set>& sets,
                                                     const Percentages& percentages,
                                                     const QHash<std::int64_t, VideoFacts>& facts,
                                                     int leastAlike)
{
    return Grouper(sets, percentages, facts, leastAlike).run();
}

} // namespace fezbeky
