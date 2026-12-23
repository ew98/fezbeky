// SPDX-License-Identifier: MIT
#pragma once

#include <QString>

#include <cstdint>

namespace fezbeky
{

// The basic facts about a video file. The decoder reads them, DerivedStore keeps them, and the
// window shows them; none of these needs the others to know what they are.
struct VideoProperties
{
    std::int64_t durationMs = 0;
    int width = 0;
    int height = 0;
    QString videoCodec;
    QString audioCodec;
    QString container;
    std::int64_t bitRate = 0;
    QString title;
    QString creationTime;
};

} // namespace fezbeky
