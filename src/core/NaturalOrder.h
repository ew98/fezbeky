// SPDX-License-Identifier: MIT
#pragma once

#include <QString>

namespace fezbeky
{

// Compares names the way people expect: case is ignored and runs of digits compare as numbers,
// so "Lesson 2" comes before "Lesson 10". Used instead of QCollator, which needs ICU for this.
class NaturalOrder
{
public:
    // Negative, zero or positive, like strcmp.
    static int compare(const QString& a, const QString& b);
    static bool less(const QString& a, const QString& b)
    {
        return compare(a, b) < 0;
    }
};

} // namespace fezbeky
