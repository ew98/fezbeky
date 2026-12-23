// SPDX-License-Identifier: MIT
#pragma once

#include <filesystem>
#include <fstream>
#include <system_error>
#include <utility>

namespace fezbeky
{

// A file that exists while the app is open. If it is there at the start, the app didn't end
// properly last time: it crashed, was killed, or the computer lost power.
class SessionMark
{
public:
    explicit SessionMark(std::filesystem::path file) : file_(std::move(file))
    {
        std::error_code ignored;
        leftOver_ = std::filesystem::exists(file_, ignored);
        std::ofstream{file_};
    }

    ~SessionMark()
    {
        std::error_code ignored;
        std::filesystem::remove(file_, ignored);
    }

    SessionMark(const SessionMark&) = delete;
    SessionMark& operator=(const SessionMark&) = delete;

    bool lastEndedBadly() const
    {
        return leftOver_;
    }

private:
    std::filesystem::path file_;
    bool leftOver_ = false;
};

} // namespace fezbeky
