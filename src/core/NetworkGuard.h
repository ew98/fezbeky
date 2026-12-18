// SPDX-License-Identifier: MIT
#pragma once

namespace fezbeky
{

// Makes the kernel refuse network sockets for this process and everything it starts.
// Unix domain sockets keep working, so D-Bus, Wayland, X11 and our own IPC are unaffected.
class NetworkGuard
{
public:
    // Must run first in main(), before any other thread exists. Cannot be undone.
    // Returns false if the kernel rejected the filter.
    [[nodiscard]] static bool install();
};

} // namespace fezbeky
