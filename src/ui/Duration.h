// SPDX-License-Identifier: MIT
#pragma once

#include <QString>

#include <cstdint>

namespace fezbeky
{

class Duration
{
public:
    // Such as 4:05 or 1:02:03; empty if unknown.
    static QString text(std::int64_t ms)
    {
        if (ms <= 0)
        {
            return {};
        }
        const std::int64_t seconds = ms / 1000;
        const std::int64_t h = seconds / 3600;
        const std::int64_t m = seconds / 60 % 60;
        const std::int64_t s = seconds % 60;
        return h > 0 ? QStringLiteral("%1:%2:%3")
                           .arg(h)
                           .arg(m, 2, 10, QChar(u'0'))
                           .arg(s, 2, 10, QChar(u'0'))
                     : QStringLiteral("%1:%2").arg(m).arg(s, 2, 10, QChar(u'0'));
    }
};

} // namespace fezbeky
