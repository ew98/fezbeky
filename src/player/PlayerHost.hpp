// SPDX-License-Identifier: MIT
#pragma once

#include "ipc/MessageChannel.hpp"
#include "player/PlayerProtocol.hpp"
#include "player/VideoOutput.hpp"

#include <QObject>
#include <QSize>
#include <QTimer>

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

    using Mpv = std::unique_ptr<mpv_handle, MpvDeleter>;

    // What mpv is asked for. Its answer comes back with the same number.
    enum class Question : std::uint64_t
    {
        End,
        Duration,
        Tracks,
        FrameRate
    };

    static Mpv createMpv();
    // Doesn't wait for the answer: mpv may need this thread to draw a picture first.
    void ask(Question question);
    void answered(const mpv_event& reply);
    void receive(const QCborMap& map);
    // One for every message in PlayerProtocol::ToPlayer, or it doesn't compile.
    void handle(const PlayerProtocol::Start& message);
    void handle(const PlayerProtocol::Load& message);
    void handle(const PlayerProtocol::Resize& message);
    void handle(const PlayerProtocol::Command& message);
    void handle(const PlayerProtocol::SetProperty& message);
    void handle(const PlayerProtocol::ReleaseBuffer& message);
    void handle(const PlayerProtocol::BufferUnusable& message);
    void handle(const PlayerProtocol::Ping& message);
    // Asks mpv whether the video has ended; endAnswered gets the answer.
    void askWhetherEnded();
    void endAnswered(bool ended);
    void sendStatistics();
    // Notes a change that decides whether playback is steady.
    void updatePlaying();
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
    void tracksChanged(const mpv_node& tracks);
    void numberChanged(QLatin1StringView name, double value);
    void flagChanged(QLatin1StringView name, bool on);
    // The video's width or height.
    void videoSizeChanged(QLatin1StringView name, std::int64_t value);
    void send(const PlayerProtocol::ToWindow& message, MessageChannel::Fds fds = {});

    MessageChannel channel_;
    Mpv mpv_;
    VideoOutput output_; // after mpv_, which it uses until it is freed
    QSize videoSize_;
    bool paused_ = false;
    bool ended_ = false;
    bool askingEnd_ = false; // an answer from mpv is still to come, and still matters
    bool seeking_ = false;
    double speed_ = 1;
    QTimer decodingTimer_;
    bool decodingExplained_ = false;
    QTimer statsTimer_;
};

} // namespace fezbeky
