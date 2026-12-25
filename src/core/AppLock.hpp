// SPDX-License-Identifier: MIT
#pragma once

#include "core/UniqueFd.hpp"

#include <filesystem>
#include <system_error>

namespace fezbeky
{

// Held by the running app, so that a restore can't replace the library under it and a second
// copy of the app doesn't write to the same library. Released when the process ends, even if
// it crashes.
class AppLock
{
public:
    explicit AppLock(const std::filesystem::path& file);
    AppLock(const AppLock&) = delete;
    AppLock& operator=(const AppLock&) = delete;

    bool isHeld() const;
    // Why the file can't be used, such as a folder without write permission. No error if it is only
    // that another copy of the app holds the lock.
    std::error_code error() const;

private:
    UniqueFd fd_; // closing it releases the lock
    std::error_code error_;
    bool held_ = false;
};

} // namespace fezbeky
