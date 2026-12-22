// SPDX-License-Identifier: MIT
#pragma once

#include <QtGlobal>

#include <filesystem>

namespace fezbeky
{

// The app's own log, for finding out afterwards what went wrong. All three processes write to
// one file that only the user can read. Once it is started, messages no longer reach the
// system journal, where the desktop would otherwise send them.
class AppLog
{
public:
    static constexpr qint64 kMaxBytes = 2 * 1024 * 1024;
    static constexpr int kFiles = 5;

    // Sends all Qt messages to the file, and whatever else is written to stdout and stderr.
    // In a terminal, messages are shown there as well. The role names the process in each line.
    // Processes started later find the file with startFromParent.
    static bool start(const std::filesystem::path& file, const char* role,
                      qint64 maxBytes = kMaxBytes);
    // Joins the log of the process that started this one. Does nothing if it has none.
    static bool startFromParent(const char* role);
    // Empties the log and removes the older files.
    static void clear();
    // The open file, or -1. For the crash handler, which can only use the simplest calls.
    static int descriptor();
};

} // namespace fezbeky
