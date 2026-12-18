// SPDX-License-Identifier: MIT
#pragma once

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
    ~AppLock();
    AppLock(const AppLock&) = delete;
    AppLock& operator=(const AppLock&) = delete;

    bool isHeld() const;

private:
    int fd_ = -1;
    bool held_ = false;
};

} // namespace fezbeky
