// SPDX-License-Identifier: MIT
#include "library/SourceFile.hpp"

#include <cerrno>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>

namespace fezbeky
{

UniqueFd SourceFile::openForReading(const std::filesystem::path& path)
{
    // O_NONBLOCK keeps a FIFO that replaced a video from blocking the open.
    constexpr int kFlags = O_RDONLY | O_CLOEXEC | O_NOCTTY | O_NONBLOCK;
    int fd = ::open(path.c_str(), kFlags | O_NOATIME);
    if (fd < 0 && errno == EPERM)
    {
        // O_NOATIME is only allowed on files the user owns.
        fd = ::open(path.c_str(), kFlags);
    }
    UniqueFd file(fd);
    if (!file.isValid())
    {
        return file;
    }
    struct stat info
    {
    };
    if (::fstat(file.get(), &info) != 0 || !S_ISREG(info.st_mode))
    {
        errno = EINVAL;
        return UniqueFd();
    }
    const int flags = ::fcntl(file.get(), F_GETFL);
    ::fcntl(file.get(), F_SETFL, flags & ~O_NONBLOCK);
    return file;
}

UniqueFd SourceFile::openFolder(const std::filesystem::path& path)
{
    constexpr int kFlags = O_RDONLY | O_CLOEXEC | O_DIRECTORY;
    int fd = ::open(path.c_str(), kFlags | O_NOATIME);
    if (fd < 0 && errno == EPERM)
    {
        fd = ::open(path.c_str(), kFlags);
    }
    return UniqueFd(fd);
}

SourceFile::Stat SourceFile::fromStat(const struct stat& info)
{
    Stat result;
    result.size = info.st_size;
    result.mtimeNs =
        static_cast<std::int64_t>(info.st_mtim.tv_sec) * 1'000'000'000 + info.st_mtim.tv_nsec;
    result.device = info.st_dev;
    result.inode = info.st_ino;
    result.regular = S_ISREG(info.st_mode);
    result.directory = S_ISDIR(info.st_mode);
    return result;
}

std::optional<SourceFile::Stat> SourceFile::stat(const std::filesystem::path& path)
{
    struct stat info
    {
    };
    if (::stat(path.c_str(), &info) != 0)
    {
        return std::nullopt;
    }
    return fromStat(info);
}

bool SourceFile::isGone(const std::filesystem::path& path)
{
    return !stat(path) && stat(path.parent_path());
}

std::optional<SourceFile::Stat> SourceFile::statAt(int folder, const char* name)
{
    struct stat info
    {
    };
    if (::fstatat(folder, name, &info, 0) != 0)
    {
        return std::nullopt;
    }
    return fromStat(info);
}

std::optional<SourceFile::Stat> SourceFile::statFd(int fd)
{
    struct stat info
    {
    };
    if (::fstat(fd, &info) != 0)
    {
        return std::nullopt;
    }
    return fromStat(info);
}

bool SourceFile::list(int folder, const std::function<void(const Entry&)>& visit)
{
    // fdopendir takes ownership, so it gets its own copy of the descriptor.
    const int copy = ::fcntl(folder, F_DUPFD_CLOEXEC, 0);
    if (copy < 0)
    {
        return false;
    }
    DIR* dir = ::fdopendir(copy);
    if (dir == nullptr)
    {
        ::close(copy);
        return false;
    }
    ::rewinddir(dir);
    errno = 0;
    while (const dirent* item = ::readdir(dir))
    {
        const std::string name = item->d_name;
        if (name == "." || name == "..")
        {
            continue;
        }
        Entry entry;
        entry.name = name;
        entry.symlink = item->d_type == DT_LNK;
        entry.directory = item->d_type == DT_DIR;
        if (item->d_type == DT_UNKNOWN)
        {
            struct stat info
            {
            };
            if (::fstatat(folder, item->d_name, &info, AT_SYMLINK_NOFOLLOW) == 0)
            {
                entry.symlink = S_ISLNK(info.st_mode);
                entry.directory = S_ISDIR(info.st_mode);
            }
        }
        visit(entry);
        errno = 0;
    }
    const bool ok = errno == 0;
    ::closedir(dir);
    return ok;
}

std::int64_t SourceFile::readAt(int fd, void* buffer, std::int64_t size, std::int64_t offset)
{
    auto* bytes = static_cast<char*>(buffer);
    std::int64_t done = 0;
    while (done < size)
    {
        const ssize_t got =
            ::pread(fd, bytes + done, static_cast<size_t>(size - done), offset + done);
        if (got < 0)
        {
            if (errno == EINTR)
            {
                continue;
            }
            return -1;
        }
        if (got == 0)
        {
            break;
        }
        done += got;
    }
    return done;
}

} // namespace fezbeky
