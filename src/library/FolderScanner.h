// SPDX-License-Identifier: MIT
#pragma once

#include <QByteArray>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <vector>

namespace fezbeky
{

// Walks a video folder and reports the video files in it. It only lists folders and reads file
// details; it never opens videos.
class FolderScanner
{
public:
    struct Found
    {
        std::filesystem::path path;
        std::int64_t size = 0;
        std::int64_t mtimeNs = 0;
        // Changed in the last few seconds, so possibly still being copied.
        bool settling = false;
    };

    struct Result
    {
        std::vector<std::filesystem::path> unreadable;
        int settling = 0;
        bool cancelled = false;
        bool rootMissing = false;
    };

    static constexpr std::int64_t kSettleNs = 5'000'000'000;

    static bool isVideoName(const std::string& name);

    // nowNs is the current time on the same clock as file times.
    static Result scan(const std::filesystem::path& root, std::int64_t nowNs,
                       const std::function<void(const Found&)>& found,
                       const std::atomic<bool>* cancel = nullptr);
};

} // namespace fezbeky
