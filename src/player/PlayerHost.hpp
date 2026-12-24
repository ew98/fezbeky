// SPDX-License-Identifier: MIT
#pragma once

#include "ipc/MessageChannel.hpp"
#include "player/DrawingPace.hpp"
#include "player/FrameRenderer.hpp"
#include "player/PlayerProtocol.hpp"

#include <QElapsedTimer>
#include <QObject>
#include <QSize>
#include <QTimer>

#include <array>
#include <memory>
#include <vector>

#include <mpv/client.h>

namespace fezbeky
{

// The player process: runs libmpv, sends frames and state to the UI, and obeys its commands.
// If a damaged file crashes this process, the UI survives and reports it.
class PlayerHost : public QObject
{
    Q_OBJECT

public:
    explicit PlayerHost(UniqueFd socket, QObject* parent = nullptr);

private:
    struct MpvDeleter
    {
        void operator()(mpv_handle* handle) const
        {
            mpv_terminate_destroy(handle);
        }
    };

    void createMpv();
    void receive(const QCborMap& map);
    // One for every message in PlayerProtocol::ToPlayer, or it doesn't compile.
    void handle(const PlayerProtocol::Start& message);
    void handle(const PlayerProtocol::Load& message);
    void handle(const PlayerProtocol::Resize& message);
    void handle(const PlayerProtocol::Command& message);
    void handle(const PlayerProtocol::SetProperty& message);
    void handle(const PlayerProtocol::ReleaseBuffer& message);
    void handle(const PlayerProtocol::Ping& message);
    // Lets mpv tell when renderer_ has a frame to draw.
    void watchRenderer();
    // The graphics card can't do it, so the processor prepares the pictures from now on. reason:
    // for the log.
    void switchToProcessor(const QString& reason);
    // The new renderer has its first frame.
    void finishSwitch();
    bool reachedEnd() const;
    // Empty if it has no value now.
    QByteArray propertyText(const char* name) const;
    // The size frames are drawn at: the video's own size, or the window's if that is smaller.
    // The UI stretches the frame to the window on the graphics card, so fullscreen costs no more
    // than a small window.
    QSize drawSize() const;
    void applySize();
    void sendStats();
    // Notes a change that decides whether playback is steady.
    void updateStats();
    void explainDecoding();
    // The graphics card began to decode this file and then failed.
    void decodeOnProcessor();
    static bool allowed(const std::vector<QByteArray>& words);
    // Handles everything mpv has to tell.
    void drainEvents();
    void fileLoaded();
    void seekingChanged(bool seeking);
    void fileEnded(const mpv_event_end_file& end);
    void logged(const mpv_event_log_message& message);
    void propertyChanged(const mpv_event_property& property);
    void numberChanged(QLatin1StringView name, double value);
    void flagChanged(QLatin1StringView name, bool on);
    // The video's width or height.
    void videoSizeChanged(QLatin1StringView name, std::int64_t value);
    void renderIfReady();
    void send(const PlayerProtocol::ToWindow& message, MessageChannel::Fds fds = {});

    MessageChannel channel_;
    std::unique_ptr<mpv_handle, MpvDeleter> mpv_;
    std::unique_ptr<FrameRenderer> renderer_; // freed before mpv_
    std::array<bool, FrameRenderer::kBufferCount> busy_{};
    QSize size_;      // what frames are drawn at now
    QSize requested_; // the video's area in the window, in pixels
    QSize video_;     // the video's display size
    int generation_ = 0;
    // For the log: how well the file that is open plays.
    PlaybackStats stats_;
    QElapsedTimer clock_;
    double videoRate_ = 0;
    bool paused_ = false;
    bool ended_ = false;
    bool seeking_ = false;
    double speed_ = 1;
    bool drawn_ = false;       // any frame of this file
    qint64 blockedSince_ = -1; // when a frame had to wait because the window has all buffers
    bool frameWaiting_ = false;
    bool gpu_ = false;       // renderer_ draws on the graphics card
    bool switching_ = false; // until the new renderer has its first frame
    bool switched_ = false;  // during this file
    DrawingPace pace_;
    // For tests: makes the graphics card seem to need this much longer for every frame.
    const int slowCardMs_ = qEnvironmentVariableIntValue("FEZBEKY_SLOW_CARD_MS");
    // For tests: which set of buffers the graphics card seems unable to share, counted from 1.
    const int failingBuffers_ = qEnvironmentVariableIntValue("FEZBEKY_CARD_FAILS_AT");
    int bufferSets_ = 0;
    QTimer decodingTimer_;
    bool decodingExplained_ = false;
    QTimer statsTimer_;
};

} // namespace fezbeky
