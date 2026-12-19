// SPDX-License-Identifier: MIT
#pragma once

namespace fezbeky
{

// Writes a note with the call stack to the log when the process crashes, and keeps the crash
// to the app: no memory dump is made, so the system's crash reporter isn't started.
// With FEZBEKY_CORE_DUMP=1 in the environment the system handles the crash as usual.
class CrashHandler
{
public:
    // Call after AppLog is started. Without a log, the note goes to stderr.
    static void install(const char* role);
};

} // namespace fezbeky
