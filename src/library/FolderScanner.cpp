// SPDX-License-Identifier: MIT
#include "library/FolderScanner.hpp"

#include "library/SourceFile.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <string_view>

namespace fezbeky
{

bool FolderScanner::isVideoName(const std::string& name)
{
    static constexpr std::array<std::string_view, 24> kExtensions = {
        "3g2",  "3gp", "asf", "avi", "divx", "f4v", "flv", "m2ts", "m4v", "mkv", "mov",  "mp4",
        "mpeg", "mpg", "mts", "mxf", "ogm",  "ogv", "rm",  "rmvb", "ts",  "vob", "webm", "wmv"};
    const auto dot = name.rfind('.');
    if (dot == std::string::npos || dot == 0 || name.size() - dot > 5)
    {
        return false;
    }
    std::string extension = name.substr(dot + 1);
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](unsigned char c)
                   {
                       return static_cast<char>(std::tolower(c));
                   });
    return std::find(kExtensions.begin(), kExtensions.end(), extension) != kExtensions.end();
}

FolderScanner::Result FolderScanner::scan(const std::filesystem::path& root, std::int64_t nowNs,
                                          const std::function<void(const Found&)>& found,
                                          const std::atomic<bool>* cancel)
{
    Result result;
    const auto rootStat = SourceFile::stat(root);
    if (!rootStat || !rootStat->directory)
    {
        result.rootMissing = true;
        return result;
    }
    std::vector<std::filesystem::path> pending{root};
    while (!pending.empty())
    {
        if (cancel != nullptr && cancel->load())
        {
            result.cancelled = true;
            return result;
        }
        const std::filesystem::path folder = std::move(pending.back());
        pending.pop_back();
        const UniqueFd fd = SourceFile::openFolder(folder);
        std::vector<SourceFile::Entry> entries;
        if (!fd.isValid() || !SourceFile::list(fd.get(),
                                               [&entries](const SourceFile::Entry& entry)
                                               {
                                                   entries.push_back(entry);
                                               }))
        {
            result.unreadable.push_back(folder);
            continue;
        }
        std::sort(entries.begin(), entries.end(),
                  [](const SourceFile::Entry& a, const SourceFile::Entry& b)
                  {
                      return a.name > b.name; // popped from the back, so walked in name order
                  });
        for (const SourceFile::Entry& entry : entries)
        {
            // Hidden folders hold trash, previews and app data rather than the user's videos.
            if (entry.name.front() == '.')
            {
                continue;
            }
            if (entry.directory)
            {
                pending.push_back(folder / entry.name);
                continue;
            }
            // Symlinked folders are skipped so a link to a parent cannot loop.
            if (!isVideoName(entry.name))
            {
                continue;
            }
            const auto info = SourceFile::statAt(fd.get(), entry.name.c_str());
            if (!info)
            {
                result.unreadable.push_back(folder / entry.name);
                continue;
            }
            if (!info->regular)
            {
                continue;
            }
            const bool settling = nowNs - info->mtimeNs < kSettleNs;
            result.settling += settling ? 1 : 0;
            found(Found{folder / entry.name, info->size, info->mtimeNs, settling});
        }
    }
    return result;
}

} // namespace fezbeky
