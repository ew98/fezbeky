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
    static constexpr int kHopelessFrames = 10;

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
        return average > 0.9 * interval(videoRate);
    }

    // Adds a frame, steady playback or not, and returns whether the card is hopelessly slow: so
    // many in a row took so long that there is no need to wait for a whole series.
    bool hopeless(qint64 drawingNs, double videoRate)
    {
        slowInARow_ = double(drawingNs) > 2 * interval(videoRate) ? slowInARow_ + 1 : 0;
        return slowInARow_ >= kHopelessFrames;
    }

    // Playback was disturbed, so the frames so far say little.
    void reset()
    {
        totalNs_ = 0;
        frames_ = 0;
    }

private:
    // From one frame to the next, in nanoseconds.
    static double interval(double videoRate)
    {
        // Screens rarely show more than 60 frames per second, so more aren't needed.
        return 1e9 / (videoRate > 0 ? std::min(videoRate, 60.0) : 25.0);
    }

    qint64 totalNs_ = 0;
    int frames_ = 0;
    int slowInARow_ = 0;
};

} // namespace fezbeky
