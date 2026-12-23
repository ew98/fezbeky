// SPDX-License-Identifier: MIT
#pragma once

#include "core/UniqueFd.hpp"

#include <filesystem>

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

private:
    UniqueFd fd_; // closing it releases the lock
    bool held_ = false;
};

} // namespace fezbeky
