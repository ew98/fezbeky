// SPDX-License-Identifier: MIT
#pragma once

#include "ipc/MessageChannel.hpp"
#include "player/PlaybackStats.hpp"

#include <QCborArray>
#include <QCborMap>
#include <QSize>

#include <memory>
#include <string>
#include <vector>

#include <mpv/render.h>

namespace fezbeky
{

struct MpvRenderContextDeleter
{
    void operator()(mpv_render_context* context) const
    {
        mpv_render_context_free(context);
    }
};
using MpvRenderContext = std::unique_ptr<mpv_render_context, MpvRenderContextDeleter>;

// Draws mpv's video into a small set of buffers that the UI process can also see.
// Used in the player process only.
class FrameRenderer
{
public:
    static constexpr int kBufferCount = 3;

    struct BufferInfo
    {
        QCborMap description;
        MessageChannel::Fds fds;
    };

    virtual ~FrameRenderer() = default;

    // Both throw std::runtime_error with a reason on failure.
    static std::unique_ptr<FrameRenderer> createGpu(mpv_handle* mpv, const std::string& renderNode);
    static std::unique_ptr<FrameRenderer> createShared(mpv_handle* mpv);

    virtual mpv_render_context* context() const = 0;
    // Replaces all buffers and returns what the UI needs to open them.
    virtual std::vector<BufferInfo> resize(QSize size) = 0;
    // Draws the current frame. It is finished when this returns.
    virtual PlaybackStats::Drawing render(int buffer) = 0;
};

} // namespace fezbeky
