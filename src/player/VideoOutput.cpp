// SPDX-License-Identifier: MIT
#include "player/VideoOutput.hpp"

#include "player/MpvProperty.hpp"

#include <QDebug>
#include <QThread>

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>
#include <vector>

#include <mpv/render.h>

namespace fezbeky
{

VideoOutput::VideoOutput(mpv_handle* mpv, Send send) : mpv_(mpv), send_(std::move(send))
{
    clock_.start();
}

void VideoOutput::start(const std::string& renderNode)
{
    renderer_.reset();
    QString reason;
    if (!renderNode.empty())
    {
        try
        {
            renderer_ = FrameRenderer::createGpu(mpv_, renderNode);
        }
        catch (const std::exception& error)
        {
            reason = QString::fromLocal8Bit(error.what());
            qWarning("Using the slower shared-memory video path: %s", error.what());
        }
    }
    gpu_ = renderer_ != nullptr;
    if (!gpu_ && !useSharedMemory())
    {
        return;
    }
    watchRenderer();
    send_(PlayerProtocol::RendererChosen{gpu_, false, reason}, {});
    size_ = QSize();
    applySize();
}

bool VideoOutput::useSharedMemory()
{
    try
    {
        renderer_ = FrameRenderer::createShared(mpv_);
        return true;
    }
    catch (const std::exception& error)
    {
        send_(PlayerProtocol::NoPictures{QString::fromLocal8Bit(error.what())}, {});
        return false;
    }
}

void VideoOutput::watchRenderer()
{
    mpv_render_context_set_update_callback(
        renderer_->context(),
        [](void* self)
        {
            QMetaObject::invokeMethod(static_cast<VideoOutput*>(self), &VideoOutput::frameArrived,
                                      Qt::QueuedConnection);
        },
        this);
}

void VideoOutput::frameArrived()
{
    if (!renderer_ || !(mpv_render_context_update(renderer_->context()) & MPV_RENDER_UPDATE_FRAME))
    {
        return;
    }
    if (switching_)
    {
        switching_ = false;
        emit switchFinished();
    }
    frameWaiting_ = true;
    renderIfReady();
}

void VideoOutput::switchToProcessor(const QString& reason)
{
    if (!gpu_)
    {
        return;
    }
    qInfo().noquote() << "The processor prepares the pictures from now on:" << reason
                      << "- until now:" << stats_.text(videoRate_);
    // The video track has to be off while the renderer is replaced, or mpv ends a file without
    // sound. Not waiting for that here: mpv may need this thread for it, which freeing the
    // renderer allows for. The sound plays on meanwhile, and the window keeps the last picture
    // until there is a new one.
    const QByteArray video = MpvProperty::text(mpv_, "vid");
    const char* off[] = {"set", "vid", "no", nullptr};
    mpv_command_async(mpv_, 0, off);
    renderer_.reset();
    gpu_ = false;
    if (!useSharedMemory())
    {
        return;
    }
    switching_ = true;
    switched_ = true;
    stats_ = {};
    stats_.setPlaying(playing_, clock_.nsecsElapsed());
    watchRenderer();
    mpv_set_property_string(mpv_, "vid", video.constData());
    send_(PlayerProtocol::RendererChosen{false, true, reason}, {});
    size_ = QSize();
    applySize();
}

bool VideoOutput::isSwitching() const
{
    return switching_;
}

void VideoOutput::setWindowSize(QSize size)
{
    requested_ = size.boundedTo(QSize(7680, 4320));
    applySize();
}

void VideoOutput::setVideoSize(QSize size)
{
    video_ = size;
    applySize();
}

QSize VideoOutput::drawSize() const
{
    if (requested_.isEmpty() || video_.isEmpty())
    {
        return requested_;
    }
    // How much mpv would enlarge the video to fit the window. Enlarging is left to the UI.
    const double enlarge = std::min(double(requested_.width()) / video_.width(),
                                    double(requested_.height()) / video_.height());
    if (enlarge <= 1.0)
    {
        return requested_;
    }
    return QSize(std::max(1, int(std::lround(requested_.width() / enlarge))),
                 std::max(1, int(std::lround(requested_.height() / enlarge))));
}

void VideoOutput::applySize()
{
    const QSize size = drawSize();
    if (size.isEmpty() || size == size_ || !renderer_)
    {
        return;
    }
    std::vector<FrameRenderer::BufferInfo> buffers;
    try
    {
        if (gpu_ && ++bufferSets_ == failingBuffers_)
        {
            throw std::runtime_error("the graphics card fails for a test");
        }
        if (!gpu_ && noMemory_)
        {
            throw std::runtime_error("shared memory fails for a test");
        }
        buffers = renderer_->resize(size);
    }
    catch (const std::exception& error)
    {
        if (!gpu_)
        {
            // Nothing is left to try. The window stops this process then; quitting without a word
            // looked like a damaged video.
            send_(PlayerProtocol::NoPictures{QString::fromLocal8Bit(error.what())}, {});
            return;
        }
        switchToProcessor(QString::fromLocal8Bit(error.what())); // which comes back here
        return;
    }
    size_ = size;
    ++generation_;
    busy_.fill(false);
    blockedSince_ = -1;
    stats_.disturb(clock_.nsecsElapsed());
    for (size_t i = 0; i < buffers.size(); ++i)
    {
        send_(
            PlayerProtocol::BufferAdded{generation_, static_cast<int>(i), size, buffers[i].layout},
            std::move(buffers[i].fds));
    }
    frameWaiting_ = true;
    renderIfReady();
}

void VideoOutput::release(int generation, int index)
{
    const auto buffer = static_cast<size_t>(index);
    if (generation == generation_ && buffer < busy_.size())
    {
        busy_[buffer] = false;
        renderIfReady();
    }
}

void VideoOutput::reject(int generation, const QString& reason)
{
    if (generation != generation_)
    {
        return;
    }
    if (gpu_)
    {
        switchToProcessor(reason);
    }
    else
    {
        send_(PlayerProtocol::NoPictures{reason}, {});
    }
}

void VideoOutput::renderIfReady()
{
    const auto free = std::find(busy_.begin(), busy_.end(), false);
    if (!renderer_ || size_.isEmpty() || !frameWaiting_ || switching_)
    {
        return;
    }
    const qint64 now = clock_.nsecsElapsed();
    if (free == busy_.end())
    {
        if (blockedSince_ < 0)
        {
            blockedSince_ = now;
        }
        return;
    }
    const qint64 waited = blockedSince_ < 0 ? 0 : now - blockedSince_;
    blockedSince_ = -1;
    const auto index = static_cast<int>(free - busy_.begin());
    frameWaiting_ = false;
    PlaybackStats::Drawing drawing = renderer_->render(index);
    if (gpu_ && slowCardMs_ > 0)
    {
        QThread::msleep(static_cast<unsigned long>(slowCardMs_));
        drawing.finishNs += slowCardMs_ * qint64(1'000'000);
    }
    start_.addPicture(now, drawing.prepareNs + drawing.finishNs, waited);
    const qint64 drawingNs = drawing.prepareNs + drawing.finishNs;
    const bool hopeless = pace_.hopeless(drawingNs, videoRate_);
    bool tooSlow = false;
    if (stats_.addFrame(now, drawing, waited))
    {
        tooSlow = pace_.tooSlow(drawingNs, videoRate_);
    }
    else
    {
        pace_.reset();
    }
    if (gpu_ && (hopeless || tooSlow))
    {
        QMetaObject::invokeMethod(
            this,
            [this]
            {
                switchToProcessor(QStringLiteral("the graphics card is too slow"));
            },
            Qt::QueuedConnection);
    }
    drawn_ = true;
    *free = true;
    send_(PlayerProtocol::FrameReady{generation_, index}, {});
}

void VideoOutput::setVideoRate(double framesPerSecond)
{
    videoRate_ = framesPerSecond;
}

void VideoOutput::openFile()
{
    askedAt_ = clock_.nsecsElapsed();
}

void VideoOutput::startFile()
{
    openingNs_ = clock_.nsecsElapsed() - askedAt_;
    start_.begin(clock_.nsecsElapsed());
    stats_ = {};
    drawn_ = false;
    switched_ = false;
    stats_.setPlaying(playing_, clock_.nsecsElapsed());
}

void VideoOutput::setPlaying(bool steadily)
{
    playing_ = steadily;
    if (!steadily)
    {
        start_.end();
    }
    stats_.setPlaying(playing_, clock_.nsecsElapsed());
}

void VideoOutput::disturb()
{
    stats_.disturb(clock_.nsecsElapsed());
}

QString VideoOutput::statistics() const
{
    if (!drawn_)
    {
        return {};
    }
    std::int64_t dropped = 0;
    std::int64_t decoderDropped = 0;
    mpv_get_property(mpv_, "frame-drop-count", MPV_FORMAT_INT64, &dropped);
    mpv_get_property(mpv_, "decoder-frame-drop-count", MPV_FORMAT_INT64, &decoderDropped);
    QString text =
        QStringLiteral("%1; %2x%3 drawn at %4x%5; since %6, dropped %7 frames while "
                       "showing and %8 while decoding")
            .arg(stats_.text(videoRate_))
            .arg(video_.width())
            .arg(video_.height())
            .arg(size_.width())
            .arg(size_.height())
            .arg(switched_ ? QStringLiteral("the switch") : QStringLiteral("it was opened"))
            .arg(dropped)
            .arg(decoderDropped);
    if (const QString start = start_.text(); !start.isEmpty())
    {
        text +=
            QStringLiteral("; at the start: opened in %1 ms, ").arg(openingNs_ / 1'000'000) + start;
    }
    return text;
}

} // namespace fezbeky
