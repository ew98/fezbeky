// SPDX-License-Identifier: MIT
#pragma once

#include <condition_variable>
#include <mutex>

namespace fezbeky
{

// Lets one thread hold up others, at the places where these can wait without harm.
class PauseGate
{
public:
    void setPaused(bool paused)
    {
        {
            const std::lock_guard lock(mutex_);
            paused_ = paused;
        }
        changed_.notify_all();
    }

    void waitWhilePaused()
    {
        std::unique_lock lock(mutex_);
        changed_.wait(lock,
                      [this]
                      {
                          return !paused_;
                      });
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    bool paused_ = false;
};

} // namespace fezbeky
