// SPDX-License-Identifier: MIT
#include "player/PlayerSupervisor.hpp"

#include <QCborArray>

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
    if (channel_ && !size.isEmpty())
    {
        channel_->send({{QStringLiteral("type"), QStringLiteral("resize")},
                        {QStringLiteral("width"), size.width()},
                        {QStringLiteral("height"), size.height()}});
    }
}

void PlayerSupervisor::load(const std::filesystem::path& file, double startSeconds)
{
    if (ensureRunning())
    {
        channel_->send({{QStringLiteral("type"), QStringLiteral("load")},
                        {QStringLiteral("path"), QByteArray::fromStdString(file.native())},
                        {QStringLiteral("start"), startSeconds}});
    }
}

void PlayerSupervisor::command(const QStringList& args)
{
    if (channel_)
    {
        channel_->send({{QStringLiteral("type"), QStringLiteral("command")},
                        {QStringLiteral("args"), QCborArray::fromStringList(args)}});
    }
}

void PlayerSupervisor::setProperty(const QString& name, const QString& value)
{
    if (channel_)
    {
        channel_->send({{QStringLiteral("type"), QStringLiteral("set")},
                        {QStringLiteral("name"), name},
                        {QStringLiteral("value"), value}});
    }
}

void PlayerSupervisor::releaseBuffer(int generation, int index)
{
    if (channel_)
    {
        channel_->send({{QStringLiteral("type"), QStringLiteral("release")},
                        {QStringLiteral("generation"), generation},
                        {QStringLiteral("buffer"), index}});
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
    connect(channel_.get(), &MessageChannel::received, this, &PlayerSupervisor::handle);
    process_->start(program_, {QString::number(fd)});
    if (!channel_)
    {
        return false; // start() failed and was reported already
    }
    unansweredChecks_ = 0;
    watchdog_.start();
    channel_->send({{QStringLiteral("type"), QStringLiteral("start")},
                    {QStringLiteral("renderNode"), cardUnusable_ ? QByteArray() : renderNode_}});
    setVideoSize(videoSize_);
    return true;
}

void PlayerSupervisor::handle(const QCborMap& message,
                              const std::shared_ptr<MessageChannel::Fds>& fds)
{
    unansweredChecks_ = 0;
    const QString type = message[QStringLiteral("type")].toString();
    if (type == QLatin1String("frame"))
    {
        emit frameReady(static_cast<int>(message[QStringLiteral("generation")].toInteger()),
                        static_cast<int>(message[QStringLiteral("buffer")].toInteger()));
    }
    else if (type == QLatin1String("property"))
    {
        emit propertyChanged(message[QStringLiteral("name")].toString(),
                             message[QStringLiteral("value")].toVariant());
    }
    else if (type == QLatin1String("buffer"))
    {
        auto buffer = std::make_shared<VideoBuffer>();
        buffer->generation = static_cast<int>(message[QStringLiteral("generation")].toInteger());
        buffer->index = static_cast<int>(message[QStringLiteral("buffer")].toInteger());
        buffer->size = {static_cast<int>(message[QStringLiteral("width")].toInteger()),
                        static_cast<int>(message[QStringLiteral("height")].toInteger())};
        buffer->description = message;
        buffer->fds = std::move(*fds);
        emit bufferAdded(buffer);
    }
    else if (type == QLatin1String("renderer"))
    {
        cardUnusable_ = cardUnusable_ || message[QStringLiteral("cardUnusable")].toBool();
        emit rendererChosen(message[QStringLiteral("gpu")].toBool(),
                            message[QStringLiteral("reason")].toString());
    }
    else if (type == QLatin1String("loaded"))
    {
        emit loaded();
    }
    else if (type == QLatin1String("ended"))
    {
        emit failed(Failure::Unplayable, message[QStringLiteral("error")].toString());
    }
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
        channel_->send({{QStringLiteral("type"), QStringLiteral("ping")}});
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
    }
}

} // namespace fezbeky
