// SPDX-License-Identifier: MIT
#include "library/DuplicateChecker.hpp"

#include "library/SourceFile.hpp"

#include <QCryptographicHash>

#include <algorithm>
#include <map>
#include <set>
#include <utility>

namespace fezbeky
{

bool DuplicateChecker::isUnchanged(const Copy& copy)
{
    const auto now = SourceFile::stat(copy.path);
    return now && now->regular && now->size == copy.size && now->mtimeNs == copy.mtimeNs;
}

DuplicateChecker::Result
DuplicateChecker::check(const std::vector<Group>& candidates, ComparisonStore& store,
                        const std::atomic<bool>& cancel,
                        const std::function<void(std::int64_t, std::int64_t)>& progress)
{
    Result result;
    std::vector<Group> wanted;
    std::int64_t total = 0;
    for (const Group& candidate : candidates)
    {
        Group group;
        group.videoId = candidate.videoId;
        std::set<std::pair<std::uint64_t, std::uint64_t>> seen;
        for (Copy copy : candidate.copies)
        {
            const auto stat = SourceFile::stat(copy.path);
            if (!stat || !stat->regular)
            {
                ++result.unreadable;
                continue;
            }
            if (!seen.insert({stat->device, stat->inode}).second)
            {
                // The same file again: a link, or a folder mounted in two places. Removing it
                // could remove the only copy.
                continue;
            }
            copy.size = stat->size;
            copy.mtimeNs = stat->mtimeNs;
            group.copies.push_back(std::move(copy));
        }
        if (group.copies.size() > 1)
        {
            for (const Copy& copy : group.copies)
            {
                total += copy.size;
            }
            wanted.push_back(std::move(group));
        }
        else if (group.copies.size() == 1)
        {
            result.singles.push_back(std::move(group));
        }
    }

    std::int64_t done = 0;
    progress(0, total);
    for (const Group& group : wanted)
    {
        std::vector<std::pair<QByteArray, Group>> byContent; // in the order they were found
        for (const Copy& copy : group.copies)
        {
            const std::int64_t before = done;
            const QByteArray content = digest(copy, store, cancel,
                                              [&](std::int64_t bytes)
                                              {
                                                  done += bytes;
                                                  progress(done, total);
                                              });
            if (cancel)
            {
                result.cancelled = true;
                return result;
            }
            done = before + copy.size;
            progress(done, total);
            if (content.isEmpty())
            {
                ++result.unreadable;
                continue;
            }
            auto same = std::find_if(byContent.begin(), byContent.end(),
                                     [&content](const auto& entry)
                                     {
                                         return entry.first == content;
                                     });
            if (same == byContent.end())
            {
                byContent.push_back({content, Group{group.videoId, {}}});
                same = std::prev(byContent.end());
            }
            same->second.copies.push_back(copy);
        }
        if (!byContent.empty() && std::none_of(byContent.begin(), byContent.end(),
                                               [](const auto& entry)
                                               {
                                                   return entry.second.copies.size() > 1;
                                               }))
        {
            result.singles.push_back(byContent.front().second);
        }
        for (auto& [content, identical] : byContent)
        {
            if (identical.copies.size() > 1)
            {
                result.groups.push_back(std::move(identical));
            }
            else if (byContent.size() > 1)
            {
                ++result.different;
            }
        }
    }
    return result;
}

QByteArray DuplicateChecker::digest(const Copy& copy, ComparisonStore& store,
                                    const std::atomic<bool>& cancel,
                                    const std::function<void(std::int64_t)>& read)
{
    if (const QByteArray known = store.digest(copy.path, copy.size, copy.mtimeNs); !known.isEmpty())
    {
        return known;
    }
    const UniqueFd file = SourceFile::openForReading(copy.path);
    if (!file.isValid())
    {
        return {};
    }
    QCryptographicHash hasher(QCryptographicHash::Blake2b_256);
    QByteArray buffer(4 * 1024 * 1024, Qt::Uninitialized);
    std::int64_t offset = 0;
    while (offset < copy.size)
    {
        if (cancel)
        {
            return {};
        }
        const std::int64_t got =
            SourceFile::readAt(file.get(), buffer.data(), buffer.size(), offset);
        if (got <= 0)
        {
            return {};
        }
        hasher.addData(QByteArrayView(buffer.constData(), static_cast<qsizetype>(got)));
        offset += got;
        read(got);
    }
    if (offset != copy.size || !isUnchanged(copy))
    {
        return {};
    }
    const QByteArray result = hasher.result();
    store.saveDigest(copy.path, copy.size, copy.mtimeNs, result);
    return result;
}

} // namespace fezbeky
