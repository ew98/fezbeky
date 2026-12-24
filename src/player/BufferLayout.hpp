// SPDX-License-Identifier: MIT
#pragma once

#include <QtTypes>

#include <variant>
#include <vector>

namespace fezbeky
{

// How a picture lies in ordinary memory, 4 bytes per pixel in the order RGBX.
struct SharedMemoryLayout
{
    qint64 stride = 0; // bytes from one row to the next
    bool operator==(const SharedMemoryLayout&) const = default;
};

// How a picture lies in the graphics card's memory, in the terms of Linux's dma-bufs.
struct CardMemoryLayout
{
    struct Plane
    {
        int offset = 0;
        int stride = 0;
        bool operator==(const Plane&) const = default;
    };

    int fourcc = 0;            // the colour format
    quint64 modifier = 0;      // how the card arranges the pixels
    std::vector<Plane> planes; // one for each of the buffer's file descriptors
    bool operator==(const CardMemoryLayout&) const = default;
};

using BufferLayout = std::variant<SharedMemoryLayout, CardMemoryLayout>;

} // namespace fezbeky
