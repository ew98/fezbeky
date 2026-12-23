// SPDX-License-Identifier: MIT
#pragma once

#include "core/UniqueFd.hpp"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <sys/stat.h>

namespace fezbeky
{

// The only way the app touches files and folders in a video folder. It can list, stat and open for
// reading, and it has no way to write, rename, delete or change permissions or timestamps.
class SourceFile
{
public:
    struct Stat
    {
        std::int64_t size = 0;
        std::int64_t mtimeNs = 0;
        // Together these tell whether two paths lead to one file.
        std::uint64_t device = 0;
        std::uint64_t inode = 0;
        bool regular = false;
        bool directory = false;
    };

    struct Entry
    {
        std::string name;
        bool directory = false;
        bool symlink = false;
    };

    // Opens a regular file read-only. Access times are left alone when the kernel allows it.
    // Returns an invalid fd, with errno set, on failure.
    static UniqueFd openForReading(const std::filesystem::path& path);
    static UniqueFd openFolder(const std::filesystem::path& path);
    static std::optional<Stat> stat(const std::filesystem::path& path);
    // Whether a file was moved or deleted. Not if its folder can't be seen either: then its drive
    // has gone.
    static bool isGone(const std::filesystem::path& path);
    static std::optional<Stat> statAt(int folder, const char* name);
    static std::optional<Stat> statFd(int fd);
    // Calls visit for each entry of an open folder. Returns false if it could not be read.
    static bool list(int folder, const std::function<void(const Entry&)>& visit);
    // Reads up to size bytes at offset, retrying short reads. Returns bytes read or -1.
    static std::int64_t readAt(int fd, void* buffer, std::int64_t size, std::int64_t offset);

private:
    static Stat fromStat(const struct stat& info);
};

} // namespace fezbeky
