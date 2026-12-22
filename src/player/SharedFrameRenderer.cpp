// SPDX-License-Identifier: MIT
#include "player/FrameRenderer.hpp"

#include <QElapsedTimer>

#include <array>
#include <stdexcept>

#include <fcntl.h>
#include <mpv/render.h>
#include <sys/mman.h>

namespace fezbeky
{

// Fallback without GPU sharing: mpv draws on the CPU into shared memory, in the RGBX byte order
// that the UI can upload to the graphics card without converting it.
class SharedFrameRenderer : public FrameRenderer
{
public:
    explicit SharedFrameRenderer(mpv_handle* mpv)
    {
        mpv_render_param params[] = {
            {MPV_RENDER_PARAM_API_TYPE, const_cast<char*>(MPV_RENDER_API_TYPE_SW)},
            {MPV_RENDER_PARAM_INVALID, nullptr},
        };
        if (const int error = mpv_render_context_create(&context_, mpv, params); error < 0)
        {
            throw std::runtime_error(std::string("software renderer: ") + mpv_error_string(error));
        }
    }

    ~SharedFrameRenderer() override
    {
        mpv_render_context_free(context_);
        unmap();
    }

    mpv_render_context* context() const override
    {
        return context_;
    }

    std::vector<BufferInfo> resize(QSize size) override
    {
        unmap();
        size_ = size;
        stride_ = (static_cast<size_t>(size.width()) * 4 + 63) / 64 * 64;
        bytes_ = stride_ * static_cast<size_t>(size.height());
        std::vector<BufferInfo> result;
        for (void*& memory : memory_)
        {
            UniqueFd fd(::memfd_create("video-frame", MFD_CLOEXEC | MFD_ALLOW_SEALING));
            if (!fd.isValid() || ::ftruncate(fd.get(), static_cast<off_t>(bytes_)) != 0)
            {
                throw std::runtime_error("cannot allocate shared memory for video");
            }
            // The UI maps this memory, and shrinking it later would crash the UI.
            ::fcntl(fd.get(), F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL);
            void* mapped = ::mmap(nullptr, bytes_, PROT_READ | PROT_WRITE, MAP_SHARED, fd.get(), 0);
            if (mapped == MAP_FAILED)
            {
                throw std::runtime_error("cannot map shared memory for video");
            }
            memory = mapped;
            BufferInfo info;
            info.description = {{QStringLiteral("kind"), QStringLiteral("shm")},
                                {QStringLiteral("stride"), static_cast<qint64>(stride_)}};
            info.fds.push_back(std::move(fd));
            result.push_back(std::move(info));
        }
        return result;
    }

    PlaybackStats::Drawing render(int buffer) override
    {
        int size[2] = {size_.width(), size_.height()};
        int dontWait = 0;
        mpv_render_param params[] = {
            {MPV_RENDER_PARAM_SW_SIZE, size},
            {MPV_RENDER_PARAM_SW_FORMAT, const_cast<char*>("rgb0")},
            {MPV_RENDER_PARAM_SW_STRIDE, &stride_},
            {MPV_RENDER_PARAM_SW_POINTER, memory_.at(static_cast<size_t>(buffer))},
            {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &dontWait},
            {MPV_RENDER_PARAM_INVALID, nullptr},
        };
        QElapsedTimer timer;
        timer.start();
        mpv_render_context_render(context_, params);
        makeBarsOpaque(static_cast<uchar*>(memory_.at(static_cast<size_t>(buffer))));
        return {timer.nsecsElapsed(), 0, -1};
    }

private:
    // mpv leaves the fourth byte of the black bars around the video at 0, which the window would
    // take for transparent: the desktop then shows whatever is behind it, and that flickers.
    void makeBarsOpaque(uchar* picture) const
    {
        const auto width = static_cast<size_t>(size_.width());
        for (size_t y = 0; y < static_cast<size_t>(size_.height()); ++y)
        {
            uchar* alpha = picture + y * stride_ + 3;
            size_t left = 0;
            for (; left < width && alpha[left * 4] == 0; ++left)
            {
                alpha[left * 4] = 255;
            }
            for (size_t right = width; right > left && alpha[(right - 1) * 4] == 0; --right)
            {
                alpha[(right - 1) * 4] = 255;
            }
        }
    }

    void unmap()
    {
        for (void*& memory : memory_)
        {
            if (memory)
            {
                ::munmap(memory, bytes_);
                memory = nullptr;
            }
        }
    }

    mpv_render_context* context_ = nullptr;
    std::array<void*, kBufferCount> memory_{};
    QSize size_;
    size_t stride_ = 0;
    size_t bytes_ = 0;
};

std::unique_ptr<FrameRenderer> FrameRenderer::createShared(mpv_handle* mpv)
{
    return std::make_unique<SharedFrameRenderer>(mpv);
}

} // namespace fezbeky
