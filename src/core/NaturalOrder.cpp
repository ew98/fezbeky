// SPDX-License-Identifier: MIT
#include "core/NaturalOrder.hpp"

namespace fezbeky
{

int NaturalOrder::compare(const QString& a, const QString& b)
{
    qsizetype i = 0;
    qsizetype j = 0;
    while (i < a.size() && j < b.size())
    {
        if (a[i].isDigit() && b[j].isDigit())
        {
            // Skip leading zeros, then the longer number is bigger, then compare digit by digit.
            qsizetype startA = i;
            qsizetype startB = j;
            while (startA < a.size() && a[startA] == u'0')
            {
                ++startA;
            }
            while (startB < b.size() && b[startB] == u'0')
            {
                ++startB;
            }
            qsizetype endA = startA;
            qsizetype endB = startB;
            while (endA < a.size() && a[endA].isDigit())
            {
                ++endA;
            }
            while (endB < b.size() && b[endB].isDigit())
            {
                ++endB;
            }
            const qsizetype lengthA = endA - startA;
            const qsizetype lengthB = endB - startB;
            if (lengthA != lengthB)
            {
                return lengthA < lengthB ? -1 : 1;
            }
            const int digits =
                QStringView(a).mid(startA, lengthA).compare(QStringView(b).mid(startB, lengthB));
            if (digits != 0)
            {
                return digits;
            }
            i = endA;
            j = endB;
            continue;
        }
        const QChar ca = a[i].toCaseFolded();
        const QChar cb = b[j].toCaseFolded();
        if (ca != cb)
        {
            const int byLocale = QString::localeAwareCompare(QString(ca), QString(cb));
            return byLocale != 0 ? byLocale : (ca < cb ? -1 : 1);
        }
        ++i;
        ++j;
    }
    if (i < a.size() || j < b.size())
    {
        return i < a.size() ? 1 : -1;
    }
    // Equal apart from case or leading zeros: fall back to a stable order.
    return a.compare(b);
}

} // namespace fezbeky
