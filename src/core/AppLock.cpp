// SPDX-License-Identifier: MIT
#include "core/AppLock.hpp"

#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

namespace fezbeky
{

AppLock::AppLock(const std::filesystem::path& file)
{
    fd_ = ::open(file.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    held_ = fd_ >= 0 && ::flock(fd_, LOCK_EX | LOCK_NB) == 0;
}

AppLock::~AppLock()
{
    if (fd_ >= 0)
    {
        ::close(fd_);
    }
}

bool AppLock::isHeld() const
{
    return held_;
}

} // namespace fezbeky
