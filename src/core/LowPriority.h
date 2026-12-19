// SPDX-License-Identifier: MIT
#pragma once

#include <linux/ioprio.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace fezbeky
{

// For work that must never make playback or the desktop stutter.
class LowPriority
{
public:
    // Gives way to everything else for processor time and disk access. Applies to the calling
    // thread and those it starts later, and can't be undone.
    static void enter()
    {
        ::setpriority(PRIO_PROCESS, 0, 19);
        ::syscall(SYS_ioprio_set, IOPRIO_WHO_PROCESS, 0, IOPRIO_PRIO_VALUE(IOPRIO_CLASS_IDLE, 0));
    }
};

} // namespace fezbeky
