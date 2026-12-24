// SPDX-License-Identifier: MIT
#pragma once

#include "ipc/MessageChannel.hpp"
#include "player/DrawingPace.hpp"
#include "player/FrameRenderer.hpp"
#include "player/PlaybackStats.hpp"
#include "player/PlayerProtocol.hpp"
#include "player/StartPace.hpp"

#include <QElapsedTimer>
#include <QObject>
#include <QSize>

#include <array>
#include <functional>
#include <memory>
#include <string>

#include <mpv/client.h>

namespace fezbeky
{

// Draws mpv's pictures into buffers that the window can see, on the graphics card if it can. If
// the card fails or is too slow, the processor takes over. Also measures how well that goes.
class VideoOutput : public QObject
{
    Q_OBJECT

public:
    using Send = std::function<void(const PlayerProtocol::ToWindow&, MessageChannel::Fds)>;

    // mpv has to outlive this. send: how the window is told about buffers and frames.
    VideoOutput(mpv_handle* mpv, Send send);

    // renderNode: the graphics card, or empty to use the processor. Nothing is drawn before this.
    void start(const std::string& renderNode);
    // The video's area in the window, in pixels.
    void setWindowSize(QSize size);
    // The size the video is meant to be shown at.
    void setVideoSize(QSize size);
    // 0 if it isn't known.
    void setVideoRate(double framesPerSecond);
    // The window no longer shows this buffer.
    void release(int generation, int index);
    // The window can't open these buffers. If they are in shared memory, nothing is left to try.
    // reason: for the log.
    void reject(int generation, const QString& reason);

    // A file will be opened now.
    void openFile();
    // It is open. The measurements begin again.
    void startFile();
    // Whether the video plays steadily at normal speed. Only then the measurements say something.
    void setPlaying(bool steadily);
    // After a jump the first pictures say little.
    void disturb();

    // The processor is taking over, and the video track is off until it has.
    bool isSwitching() const;
    // How well this file plays, for the log. Empty before its first picture.
    QString statistics() const;

signals:
    void switchFinished();

private:
    // Lets mpv tell when renderer_ has a frame to draw.
    void watchRenderer();
    void frameArrived();
    // The graphics card can't do it, so the processor prepares the pictures from now on. reason:
    // for the log.
    void switchToProcessor(const QString& reason);
    // Makes renderer_ one that draws into shared memory. False if that fails too.
    bool useSharedMemory();
    // The size frames are drawn at: the video's own size, or the window's if that is smaller.
    // The UI stretches the frame to the window on the graphics card, so fullscreen costs no more
    // than a small window.
    QSize drawSize() const;
    void applySize();
    void renderIfReady();

    mpv_handle* mpv_;
    Send send_;
    std::unique_ptr<FrameRenderer> renderer_;
    bool gpu_ = false; // renderer_ draws on the graphics card

    std::array<bool, FrameRenderer::kBufferCount> busy_{};
    int generation_ = 0;
    QSize size_;      // what frames are drawn at now
    QSize requested_; // the video's area in the window
    QSize video_;
    bool frameWaiting_ = false;
    qint64 blockedSince_ = -1; // when a frame had to wait because the window has all buffers

    bool switching_ = false; // until the new renderer has its first frame
    bool switched_ = false;  // during this file

    QElapsedTimer clock_;
    PlaybackStats stats_;
    StartPace start_;
    DrawingPace pace_;
    double videoRate_ = 0;
    bool playing_ = false;
    bool drawn_ = false; // any frame of this file
    qint64 askedAt_ = 0; // when the file was to be opened
    qint64 openingNs_ = 0;

    // For tests: makes the graphics card seem to need this much longer for every frame.
    const int slowCardMs_ = qEnvironmentVariableIntValue("FEZBEKY_SLOW_CARD_MS");
    // For tests: which set of buffers the graphics card seems unable to share, counted from 1.
    const int failingBuffers_ = qEnvironmentVariableIntValue("FEZBEKY_CARD_FAILS_AT");
    // For tests: there seems to be no shared memory.
    const bool noMemory_ = qEnvironmentVariableIsSet("FEZBEKY_MEMORY_FAILS");
    int bufferSets_ = 0;
};

} // namespace fezbeky
