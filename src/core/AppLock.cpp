// SPDX-License-Identifier: MIT
#include "core/AppLock.hpp"

#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>

namespace fezbeky
{

AppLock::AppLock(const std::filesystem::path& file)
    : fd_(::open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600))
{
    held_ = fd_.isValid() && ::flock(fd_.get(), LOCK_EX | LOCK_NB) == 0;
    if (!held_ && (!fd_.isValid() || errno != EWOULDBLOCK))
    {
        error_ = {errno, std::generic_category()};
    }
}

bool AppLock::isHeld() const
{
    return held_;
}

std::error_code AppLock::error() const
{
    return error_;
}

} // namespace fezbeky
