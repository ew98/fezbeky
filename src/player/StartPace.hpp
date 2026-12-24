// SPDX-License-Identifier: MIT
#pragma once

#include <QString>

#include <algorithm>
#include <vector>

namespace fezbeky
{

// Measures how evenly the first pictures of a video come, for the log: PlaybackStats leaves out
// the start, but that is where a video stutters most easily. Times are in nanoseconds, from any
// clock that only goes forward.
class StartPace
{
public:
    static constexpr qint64 kLengthNs = 2'000'000'000;

    // A video was opened. Nothing is measured before the first call.
    void begin(qint64 now)
    {
        opened_ = now;
        pictures_.clear();
        open_ = true;
    }

    // A picture came at now. drawingNs: how long it took to draw; waitedNs: how long it had to wait
    // for the window before that.
    void addPicture(qint64 now, qint64 drawingNs = 0, qint64 waitedNs = 0)
    {
        if (open_ && (pictures_.empty() || now - pictures_.front().at <= kLengthNs))
        {
            pictures_.push_back({now, drawingNs, waitedNs});
        }
        else
        {
            open_ = false;
        }
    }

    // A pause or a jump: what comes now is no longer the start.
    void end()
    {
        open_ = open_ && pictures_.empty();
    }

    // Whether the whole start has been measured.
    bool isComplete() const
    {
        return !open_ && !pictures_.empty();
    }

    // Empty if there were too few pictures to tell.
    QString text() const
    {
        if (pictures_.size() < 4)
        {
            return {};
        }
        std::vector<qint64> gaps;
        for (size_t i = 1; i < pictures_.size(); ++i)
        {
            gaps.push_back(pictures_[i].at - pictures_[i - 1].at);
        }
        const size_t longest =
            static_cast<size_t>(std::max_element(gaps.begin(), gaps.end()) - gaps.begin());
        std::vector<qint64> sorted = gaps;
        const auto middle = sorted.begin() + static_cast<std::ptrdiff_t>(sorted.size() / 2);
        std::nth_element(sorted.begin(), middle, sorted.end());
        const qint64 usual = *middle;
        int late = 0;
        qint64 lastLate = 0;
        for (size_t i = 0; i < gaps.size(); ++i)
        {
            if (double(gaps[i]) > 1.75 * double(usual)) // screens round to whole refreshes
            {
                ++late;
                lastLate = pictures_[i + 1].at - pictures_.front().at;
            }
        }
        QString text = QStringLiteral("first picture after %1 ms, then one every %2 ms")
                           .arg(ms(pictures_.front().at - opened_), ms(usual));
        if (late == 0)
        {
            return text + QStringLiteral(", none late");
        }
        return text + QStringLiteral(", %1 of %2 late, the last %3 ms in; longest gap %4 ms (%5 ms "
                                     "drawing, %6 ms waiting for the window)")
                          .arg(late)
                          .arg(gaps.size())
                          .arg(ms(lastLate), ms(gaps[longest]), ms(pictures_[longest].drawing),
                               ms(pictures_[longest + 1].waited));
    }

private:
    struct Picture
    {
        qint64 at = 0;
        qint64 drawing = 0;
        qint64 waited = 0;
    };

    static QString ms(qint64 ns)
    {
        return QString::number((ns + 500'000) / 1'000'000);
    }

    qint64 opened_ = 0;
    std::vector<Picture> pictures_;
    bool open_ = false;
};

} // namespace fezbeky
