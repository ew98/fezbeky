// SPDX-License-Identifier: MIT
#include "player/FrameRenderer.hpp"

#include <QElapsedTimer>

#include <array>
#include <optional>
#include <stdexcept>

#include <fcntl.h>
#include <mpv/render.h>
#include <sys/mman.h>

namespace fezbeky
{

namespace
{

// Memory of a file, readable and writable by this process.
class MappedMemory
{
public:
    MappedMemory(const UniqueFd& file, size_t bytes)
        : memory_(::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, file.get(), 0)),
          bytes_(bytes)
    {
        if (memory_ == MAP_FAILED)
        {
            throw std::runtime_error("cannot map shared memory for video");
        }
    }
    ~MappedMemory()
    {
        ::munmap(memory_, bytes_);
    }
    MappedMemory(const MappedMemory&) = delete;
    MappedMemory& operator=(const MappedMemory&) = delete;

    uchar* data() const
    {
        return static_cast<uchar*>(memory_);
    }

private:
    void* memory_;
    size_t bytes_;
};

} // namespace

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
        mpv_render_context* context = nullptr;
        if (const int error = mpv_render_context_create(&context, mpv, params); error < 0)
        {
            throw std::runtime_error(std::string("software renderer: ") + mpv_error_string(error));
        }
        context_.reset(context);
    }

    mpv_render_context* context() const override
    {
        return context_.get();
    }

    std::vector<BufferInfo> resize(QSize size) override
    {
        for (std::optional<MappedMemory>& memory : memory_)
        {
            memory.reset(); // all of them first, to need less memory at once
        }
        size_ = size;
        stride_ = (static_cast<size_t>(size.width()) * 4 + 63) / 64 * 64;
        const size_t bytes = stride_ * static_cast<size_t>(size.height());
        std::vector<BufferInfo> result;
        for (std::optional<MappedMemory>& memory : memory_)
        {
            UniqueFd fd(::memfd_create("video-frame", MFD_CLOEXEC | MFD_ALLOW_SEALING));
            if (!fd.isValid() || ::ftruncate(fd.get(), static_cast<off_t>(bytes)) != 0)
            {
                throw std::runtime_error("cannot allocate shared memory for video");
            }
            // The UI maps this memory, and shrinking it later would crash the UI.
            ::fcntl(fd.get(), F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL);
            memory.emplace(fd, bytes);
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
        uchar* picture = memory_.at(static_cast<size_t>(buffer)).value().data();
        int size[2] = {size_.width(), size_.height()};
        int dontWait = 0;
        mpv_render_param params[] = {
            {MPV_RENDER_PARAM_SW_SIZE, size},
            {MPV_RENDER_PARAM_SW_FORMAT, const_cast<char*>("rgb0")},
            {MPV_RENDER_PARAM_SW_STRIDE, &stride_},
            {MPV_RENDER_PARAM_SW_POINTER, picture},
            {MPV_RENDER_PARAM_BLOCK_FOR_TARGET_TIME, &dontWait},
            {MPV_RENDER_PARAM_INVALID, nullptr},
        };
        QElapsedTimer timer;
        timer.start();
        mpv_render_context_render(context_.get(), params);
        makeBarsOpaque(picture);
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

    std::array<std::optional<MappedMemory>, kBufferCount> memory_;
    MpvRenderContext context_; // freed before memory_, which it draws into
    QSize size_;
    size_t stride_ = 0;
};

std::unique_ptr<FrameRenderer> FrameRenderer::createShared(mpv_handle* mpv)
{
    return std::make_unique<SharedFrameRenderer>(mpv);
}

} // namespace fezbeky
