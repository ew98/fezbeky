// SPDX-License-Identifier: MIT
#include "player/PlayerSupervisor.hpp"

#include <type_traits>
#include <utility>

#include <fcntl.h>

namespace fezbeky
{

PlayerSupervisor::PlayerSupervisor(QString program, QObject* parent)
    : QObject(parent), program_(std::move(program))
{
    watchdog_.setInterval(500);
    connect(&watchdog_, &QTimer::timeout, this, &PlayerSupervisor::checkAlive);
}

PlayerSupervisor::~PlayerSupervisor()
{
    stop();
}

void PlayerSupervisor::setRenderNode(const QByteArray& node)
{
    if (renderNode_ != node)
    {
        renderNode_ = node;
        cardUnusable_ = false;
        stop();
    }
}

void PlayerSupervisor::setVideoSize(QSize size)
{
    videoSize_ = size;
    if (!size.isEmpty())
    {
        send(PlayerProtocol::Resize{size});
    }
}

void PlayerSupervisor::load(const std::filesystem::path& file, double startSeconds)
{
    if (ensureRunning())
    {
        send(PlayerProtocol::Load{QByteArray::fromStdString(file.native()), startSeconds});
    }
}

void PlayerSupervisor::command(const QStringList& args)
{
    send(PlayerProtocol::Command{args});
}

void PlayerSupervisor::setProperty(const QString& name, const QString& value)
{
    send(PlayerProtocol::SetProperty{name, value});
}

void PlayerSupervisor::releaseBuffer(int generation, int index)
{
    send(PlayerProtocol::ReleaseBuffer{generation, index});
}

void PlayerSupervisor::rejectBuffers(int generation, const QString& reason)
{
    send(PlayerProtocol::BufferUnusable{generation, reason});
}

void PlayerSupervisor::send(const PlayerProtocol::ToPlayer& message)
{
    if (channel_)
    {
        channel_->send(PlayerProtocol::encode(message));
    }
}

qint64 PlayerSupervisor::processId() const
{
    return process_ ? process_->processId() : 0;
}

void PlayerSupervisor::setHangTimeout(int milliseconds)
{
    hangTimeout_ = milliseconds;
}

bool PlayerSupervisor::ensureRunning()
{
    if (channel_)
    {
        return true;
    }
    auto [ours, theirs] = MessageChannel::createPair();
    process_ = std::make_unique<QProcess>();
    process_->setProcessChannelMode(QProcess::ForwardedChannels);
    const int fd = theirs.get();
    process_->setChildProcessModifier(
        [fd]
        {
            // Clears close-on-exec in the child only, so the player inherits its end.
            ::fcntl(fd, F_SETFD, 0);
        });
    connect(process_.get(), &QProcess::errorOccurred, this,
            [this](QProcess::ProcessError error)
            {
                if (error == QProcess::FailedToStart)
                {
                    fail(Failure::CannotStart, process_->errorString());
                }
            });
    connect(process_.get(), &QProcess::finished, this,
            [this](int code, QProcess::ExitStatus status)
            {
                fail(Failure::Crashed, status == QProcess::CrashExit
                                           ? QStringLiteral("signal %1").arg(code)
                                           : QStringLiteral("exit code %1").arg(code));
            });
    channel_ = std::make_unique<MessageChannel>(std::move(ours));
    connect(channel_.get(), &MessageChannel::received, this, &PlayerSupervisor::receive);
    process_->start(program_, {QString::number(fd)});
    if (!channel_)
    {
        return false; // start() failed and was reported already
    }
    unansweredChecks_ = 0;
    watchdog_.start();
    send(PlayerProtocol::Start{cardUnusable_ ? QByteArray() : renderNode_});
    setVideoSize(videoSize_);
    return true;
}

void PlayerSupervisor::receive(const QCborMap& map, const std::shared_ptr<MessageChannel::Fds>& fds)
{
    unansweredChecks_ = 0;
    const std::optional<PlayerProtocol::ToWindow> received = PlayerProtocol::decodeToWindow(map);
    if (!received)
    {
        qWarning("The player sent an unknown message");
        return;
    }
    std::visit(
        [this, &fds](const auto& message)
        {
            if constexpr (std::is_same_v<decltype(message), const PlayerProtocol::BufferAdded&>)
            {
                handle(message, *fds);
            }
            else
            {
                handle(message);
            }
        },
        *received);
}

void PlayerSupervisor::handle(const PlayerProtocol::Hello&)
{
    // Like every message, it shows that the player is alive.
}

void PlayerSupervisor::handle(const PlayerProtocol::Pong&)
{
}

void PlayerSupervisor::handle(const PlayerProtocol::BufferAdded& message, MessageChannel::Fds& fds)
{
    emit bufferAdded(std::make_shared<VideoBuffer>(VideoBuffer{
        message.generation, message.index, message.size, message.layout, std::move(fds)}));
}

void PlayerSupervisor::handle(const PlayerProtocol::RendererChosen& message)
{
    cardUnusable_ = cardUnusable_ || message.cardUnusable;
    emit rendererChosen(message.gpu, message.reason);
    if (message.cardUnusable)
    {
        emit cardFailed();
    }
}

void PlayerSupervisor::handle(const PlayerProtocol::FrameReady& message)
{
    emit frameReady(message.generation, message.index);
}

void PlayerSupervisor::handle(const PlayerProtocol::Loaded&)
{
    emit loaded();
}

void PlayerSupervisor::handle(const PlayerProtocol::Failed& message)
{
    emit failed(Failure::Unplayable, message.error);
}

void PlayerSupervisor::handle(const PlayerProtocol::NoPictures& message)
{
    fail(Failure::NoPictures, message.reason); // or the sound would play on without a picture
}

void PlayerSupervisor::handle(const PlayerProtocol::PropertyChanged& message)
{
    emit propertyChanged(message.name, message.value.toVariant());
}

void PlayerSupervisor::checkAlive()
{
    // Not measured with a clock: while the window itself is stuck, answers wait unread, and the
    // player would be blamed for it. A stuck window makes no checks either.
    if (unansweredChecks_ * watchdog_.interval() >= hangTimeout_)
    {
        fail(Failure::Hung, QStringLiteral("no answer for %1 s").arg(hangTimeout_ / 1000));
    }
    else if (channel_)
    {
        ++unansweredChecks_;
        send(PlayerProtocol::Ping{});
    }
}

void PlayerSupervisor::fail(Failure failure, const QString& detail)
{
    stop();
    emit failed(failure, detail);
}

void PlayerSupervisor::stop()
{
    watchdog_.stop();
    // Called from signals of these two objects, so they are deleted later.
    if (channel_)
    {
        channel_->disconnect(this);
        channel_.release()->deleteLater();
    }
    if (process_)
    {
        QProcess* process = process_.release();
        process->disconnect(this);
        if (process->state() == QProcess::NotRunning)
        {
            process->deleteLater();
        }
        else
        {
            connect(process, &QProcess::finished, process, &QObject::deleteLater);
            process->kill(); // it holds nothing that needs saving
        }
        emit stopped();
    }
}

} // namespace fezbeky
