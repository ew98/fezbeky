// SPDX-License-Identifier: MIT
#pragma once

#include <QString>

#include <algorithm>

namespace fezbeky
{

// Measures how well a video plays, for the log. Only steady playback counts: pauses, other
// speeds and the moment after a jump would make a good computer look slow. Times are in
// nanoseconds, from any clock that only goes forward.
class PlaybackStats
{
public:
    static constexpr qint64 kSettleNs = 1'000'000'000;

    // Where the time for drawing one frame went.
    struct Drawing
    {
        qint64 prepareNs = 0; // in mpv: converting and uploading the picture, giving orders
        qint64 finishNs = 0;  // until the graphics card reported that it was done
        qint64 cardNs = -1;   // what the card itself measured, or -1 if it can't
    };

    // Whether the video is playing at normal speed.
    void setPlaying(bool playing, qint64 now)
    {
        if (playing != playing_)
        {
            playing_ = playing;
            disturb(now);
        }
    }

    // Something other than playing drew or delayed frames, so wait until it is steady again.
    void disturb(qint64 now)
    {
        settled_ = now + kSettleNs;
        last_ = -1;
    }

    // A frame that began to be drawn at now, after it waited for a free buffer. Returns whether
    // it counts.
    bool addFrame(qint64 now, const Drawing& drawing, qint64 waitedNs)
    {
        if (!playing_ || now < settled_)
        {
            return false;
        }
        if (last_ >= 0)
        {
            steadyNs_ += now - last_;
            ++intervals_;
        }
        last_ = now;
        ++frames_;
        const qint64 total = drawing.prepareNs + drawing.finishNs;
        prepareNs_ += drawing.prepareNs;
        finishNs_ += drawing.finishNs;
        waitedNs_ += waitedNs;
        slowestNs_ = std::max(slowestNs_, total);
        if (drawing.cardNs >= 0)
        {
            cardNs_ += drawing.cardNs;
            ++cardFrames_;
        }
        return true;
    }

    // videoRate is in frames per second, or 0 if it isn't known.
    QString text(double videoRate) const
    {
        const QString video = videoRate > 0
                                  ? QStringLiteral("%1 fps video").arg(videoRate, 0, 'g', 4)
                                  : QStringLiteral("video of unknown frame rate");
        if (intervals_ == 0 || steadyNs_ <= 0)
        {
            return video + QStringLiteral(", too little steady playback to measure");
        }
        QString text = QStringLiteral("%1, %2 fps shown in %3 s of steady playback; drawing took "
                                      "%4 ms per frame, slowest %5 ms")
                           .arg(video)
                           .arg(double(intervals_) * 1e9 / double(steadyNs_), 0, 'f', 1)
                           .arg(double(steadyNs_) / 1e9, 0, 'f', 1)
                           .arg(average(prepareNs_ + finishNs_, frames_))
                           .arg(double(slowestNs_) / 1e6, 0, 'f', 1);
        if (finishNs_ > 0)
        {
            text += QStringLiteral(" (%1 ms preparing, %2 ms waiting for the graphics card")
                        .arg(average(prepareNs_, frames_), average(finishNs_, frames_));
            if (cardFrames_ > 0)
            {
                text += QStringLiteral(", which worked %1 ms").arg(average(cardNs_, cardFrames_));
            }
            text += u')';
        }
        return text +
               QStringLiteral("; waited %1 ms for the window").arg(average(waitedNs_, frames_));
    }

private:
    static QString average(qint64 ns, qint64 count)
    {
        return QString::number(double(ns) / 1e6 / double(count), 'f', 1);
    }

    bool playing_ = false;
    qint64 settled_ = 0;
    qint64 last_ = -1;
    qint64 steadyNs_ = 0;
    qint64 intervals_ = 0;
    qint64 frames_ = 0;
    qint64 prepareNs_ = 0;
    qint64 finishNs_ = 0;
    qint64 slowestNs_ = 0;
    qint64 waitedNs_ = 0;
    qint64 cardNs_ = 0;
    qint64 cardFrames_ = 0;
};

} // namespace fezbeky
