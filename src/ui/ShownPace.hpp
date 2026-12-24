// SPDX-License-Identifier: MIT
#pragma once

#include <QString>

namespace fezbeky
{

// Measures how many of a video's pictures the window really shows, for the log: the player only
// knows how many it handed over. Times are in nanoseconds, from any clock that only goes forward.
class ShownPace
{
public:
    // A longer gap than this is a pause or a jump.
    static constexpr qint64 kPauseNs = 500'000'000;

    void begin()
    {
        *this = {};
    }

    // A picture is about to be shown. openingNs: how long it took to get it ready for the window.
    void addPicture(qint64 now, qint64 openingNs)
    {
        if (last_ >= 0 && now - last_ <= kPauseNs)
        {
            shownNs_ += now - last_;
            ++gaps_;
        }
        last_ = now;
        ++pictures_;
        openingNs_ += openingNs;
    }

    // Never shown, because the next one was there already.
    void addSkipped()
    {
        ++skipped_;
    }

    // The window drew itself with everything in it.
    void addDrawing(qint64 ns)
    {
        drawingNs_ += ns;
        ++drawings_;
    }

    // Empty if there were too few pictures to tell.
    QString text() const
    {
        if (gaps_ < 10 || shownNs_ <= 0)
        {
            return {};
        }
        QString text = QStringLiteral("%1 pictures per second for %2 s, %3 skipped; %4 ms to get "
                                      "one ready")
                           .arg(double(gaps_) * 1e9 / double(shownNs_), 0, 'f', 1)
                           .arg(double(shownNs_) / 1e9, 0, 'f', 1)
                           .arg(skipped_)
                           .arg(average(openingNs_, pictures_));
        if (drawings_ > 0)
        {
            text +=
                QStringLiteral(", %1 ms to draw the window").arg(average(drawingNs_, drawings_));
        }
        return text;
    }

private:
    static QString average(qint64 ns, qint64 count)
    {
        return QString::number(double(ns) / 1e6 / double(count), 'f', 1);
    }

    qint64 last_ = -1;
    qint64 shownNs_ = 0;
    qint64 gaps_ = 0;
    qint64 pictures_ = 0;
    qint64 skipped_ = 0;
    qint64 openingNs_ = 0;
    qint64 drawingNs_ = 0;
    qint64 drawings_ = 0;
};

} // namespace fezbeky
