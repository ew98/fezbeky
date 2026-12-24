// SPDX-License-Identifier: MIT
#pragma once

#include "ipc/MessageChannel.hpp"
#include "player/PlayerProtocol.hpp"
#include "player/VideoBuffer.hpp"

#include <QObject>
#include <QProcess>
#include <QSize>
#include <QTimer>
#include <QVariant>

#include <filesystem>
#include <memory>

namespace fezbeky
{

// UI side of the player process. Starts it on demand, notices when it dies or hangs, and reports
// that as a playback failure instead of letting it affect the app.
class PlayerSupervisor : public QObject
{
    Q_OBJECT

public:
    enum class Failure
    {
        Unplayable, // mpv reported an error
        Crashed,
        Hung,
        CannotStart,
        NoPictures // the video may be fine, but its pictures can't reach the window
    };
    Q_ENUM(Failure)

    explicit PlayerSupervisor(QString program, QObject* parent = nullptr);
    ~PlayerSupervisor() override;

    // An empty node selects the shared-memory video path.
    void setRenderNode(const QByteArray& node);
    void setVideoSize(QSize size);
    void load(const std::filesystem::path& file, double startSeconds = 0);
    void command(const QStringList& args);
    void setProperty(const QString& name, const QString& value);
    void releaseBuffer(int generation, int index);
    // The window can't open this set of buffers. If they are on the graphics card, new ones in
    // shared memory follow; otherwise nothing is left to try. reason: for the log.
    void rejectBuffers(int generation, const QString& reason);
    void stop();

    qint64 processId() const;
    void setHangTimeout(int milliseconds);

signals:
    void rendererChosen(bool gpu, const QString& reason);
    // The player tried the graphics card and gave it up.
    void cardFailed();
    void bufferAdded(const std::shared_ptr<fezbeky::VideoBuffer>& buffer);
    void frameReady(int generation, int index);
    void loaded();
    void propertyChanged(const QString& name, const QVariant& value);
    void failed(fezbeky::PlayerSupervisor::Failure failure, const QString& detail);
    // The player process has ended, for whatever reason. Its buffers mean nothing to the next one.
    void stopped();

private:
    bool ensureRunning();
    void send(const PlayerProtocol::ToPlayer& message);
    void receive(const QCborMap& map, const std::shared_ptr<MessageChannel::Fds>& fds);
    // One for every message in PlayerProtocol::ToWindow, or it doesn't compile.
    void handle(const PlayerProtocol::Hello& message);
    void handle(const PlayerProtocol::Pong& message);
    void handle(const PlayerProtocol::RendererChosen& message);
    void handle(const PlayerProtocol::BufferAdded& message, MessageChannel::Fds& fds);
    void handle(const PlayerProtocol::FrameReady& message);
    void handle(const PlayerProtocol::Loaded& message);
    void handle(const PlayerProtocol::Failed& message);
    void handle(const PlayerProtocol::NoPictures& message);
    void handle(const PlayerProtocol::PropertyChanged& message);
    void fail(Failure failure, const QString& detail);
    void checkAlive();

    QString program_;
    std::unique_ptr<QProcess> process_;
    std::unique_ptr<MessageChannel> channel_;
    QTimer watchdog_;
    int unansweredChecks_ = 0; // since the player's last message
    int hangTimeout_ = 8000;
    QByteArray renderNode_;
    bool cardUnusable_ = false; // found out by an earlier video
    QSize videoSize_;
};

} // namespace fezbeky
