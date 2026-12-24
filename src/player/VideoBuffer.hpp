// SPDX-License-Identifier: MIT
#pragma once

#include "ipc/MessageChannel.hpp"
#include "player/BufferLayout.hpp"

#include <QSize>

namespace fezbeky
{

// One of the player process's frame buffers, as received by the UI.
struct VideoBuffer
{
    int generation = 0;
    int index = 0;
    QSize size;
    BufferLayout layout;
    MessageChannel::Fds fds;
};

} // namespace fezbeky
