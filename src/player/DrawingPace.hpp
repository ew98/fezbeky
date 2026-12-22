// SPDX-License-Identifier: MIT
#pragma once

#include <QtTypes>

#include <algorithm>

namespace fezbeky
{

// Decides when the graphics card is too slow to draw a video: when, over a whole series of
// frames, drawing one takes nearly all the time there is until the next.
class DrawingPace
{
public:
    static constexpr int kFrames = 25;

    // Adds a frame and returns whether the card is too slow. videoRate is in frames per second, or
    // 0 if it isn't known.
    bool tooSlow(qint64 drawingNs, double videoRate)
    {
        totalNs_ += drawingNs;
        if (++frames_ < kFrames)
        {
            return false;
        }
        const double average = double(totalNs_) / frames_;
        reset();
        // Screens rarely show more than 60 frames per second, so more aren't needed.
        const double rate = videoRate > 0 ? std::min(videoRate, 60.0) : 25.0;
        return average > 0.9 * 1e9 / rate;
    }

    // Playback was disturbed, so the frames so far say little.
    void reset()
    {
        totalNs_ = 0;
        frames_ = 0;
    }

private:
    qint64 totalNs_ = 0;
    int frames_ = 0;
};

} // namespace fezbeky
