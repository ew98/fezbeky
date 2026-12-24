// SPDX-License-Identifier: MIT
#pragma once

#include <QString>

#include <algorithm>
#include <cstdint>

namespace fezbeky
{

// Writes times the way people read them on a player: 4:05 or 1:02:03.
class Duration
{
public:
    // How long a video is; empty if unknown.
    static QString text(std::int64_t ms)
    {
        return ms > 0 ? position(static_cast<double>(ms) / 1000.0) : QString();
    }

    // A moment in a video, where 0:00 is the start.
    static QString position(double seconds)
    {
        const auto total = static_cast<std::int64_t>(std::max(0.0, seconds));
        const std::int64_t h = total / 3600;
        const std::int64_t m = total / 60 % 60;
        const std::int64_t s = total % 60;
        return h > 0 ? QStringLiteral("%1:%2:%3")
                           .arg(h)
                           .arg(m, 2, 10, QChar(u'0'))
                           .arg(s, 2, 10, QChar(u'0'))
                     : QStringLiteral("%1:%2").arg(m).arg(s, 2, 10, QChar(u'0'));
    }
};

} // namespace fezbeky
