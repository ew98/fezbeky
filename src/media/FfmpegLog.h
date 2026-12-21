// SPDX-License-Identifier: MIT
#pragma once

#include <cstdarg>
#include <filesystem>

namespace fezbeky
{

// Passes FFmpeg's warnings and errors to the app's log instead of letting FFmpeg print them. A
// damaged video can cause a message for every frame, so only the first few of each file are kept
// and the rest are counted.
class FfmpegLog
{
public:
    static constexpr int kKept = 10;

    // Messages from now on are about this file. Ends with the count of those left out.
    class File
    {
    public:
        explicit File(const std::filesystem::path& path);
        ~File();
        File(const File&) = delete;
        File& operator=(const File&) = delete;

    private:
        std::filesystem::path path_;
    };

private:
    static void install();
    static void message(void* context, int level, const char* format, va_list arguments);
};

} // namespace fezbeky
