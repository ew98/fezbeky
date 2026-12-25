// SPDX-License-Identifier: MIT
#include "index/WorkerSupervisor.hpp"

#include <QCoreApplication>

#include <fcntl.h>

namespace fezbeky
{

WorkerSupervisor::WorkerSupervisor(QString program, QObject* parent)
    : QObject(parent), program_(std::move(program))
{
    watchdog_.setInterval(1000);
    connect(&watchdog_, &QTimer::timeout, this, &WorkerSupervisor::checkAlive);
    restartTimer_.setSingleShot(true);
    connect(&restartTimer_, &QTimer::timeout, this, &WorkerSupervisor::launch);
}

WorkerSupervisor::~WorkerSupervisor()
{
    stop();
}

void WorkerSupervisor::setConfiguration(const WorkerProtocol::Configure& configure)
{
    configure_ = configure;
}

void WorkerSupervisor::setHangTimeout(int pingMs, int fileMs)
{
    pingTimeout_ = pingMs;
    fileTimeout_ = fileMs;
}

void WorkerSupervisor::setRestartDelay(int firstMs, int maxMs)
{
    firstDelay_ = firstMs;
    maxDelay_ = maxMs;
    delay_ = firstMs;
}

void WorkerSupervisor::start()
{
    wanted_ = true;
    if (!channel_ && !restartTimer_.isActive())
    {
        launch();
    }
}

bool WorkerSupervisor::isRunning() const
{
    return channel_ != nullptr;
}

qint64 WorkerSupervisor::processId() const
{
    return process_ ? process_->processId() : 0;
}

void WorkerSupervisor::send(const WorkerProtocol::ToWorker& message)
{
    if (channel_)
    {
        channel_->send(WorkerProtocol::encode(message));
    }
}

void WorkerSupervisor::setPaused(bool paused)
{
    if (paused == paused_)
    {
        return;
    }
    paused_ = paused;
    sinceFileStarted_.start(); // the pause isn't the file's fault
    send(WorkerProtocol::Pause{paused});
}

void WorkerSupervisor::launch()
{
    if (!wanted_ || channel_)
    {
        return;
    }
    auto [ours, theirs] = MessageChannel::createPair();
    process_ = std::make_unique<QProcess>();
    process_->setProcessChannelMode(QProcess::ForwardedChannels);
    const int fd = theirs.get();
    process_->setChildProcessModifier(
        [fd]
        {
            ::fcntl(fd, F_SETFD, 0);
        });
    connect(process_.get(), &QProcess::errorOccurred, this,
            [this](QProcess::ProcessError error)
            {
                if (error == QProcess::FailedToStart)
                {
                    died(QStringLiteral("cannot start: ") + process_->errorString());
                }
            });
    connect(process_.get(), &QProcess::finished, this,
            [this](int code, QProcess::ExitStatus status)
            {
                died(status == QProcess::CrashExit
                         ? QStringLiteral("crashed (signal %1)").arg(code)
                         : QStringLiteral("exited with code %1").arg(code));
            });
    channel_ = std::make_unique<MessageChannel>(std::move(ours));
    connect(channel_.get(), &MessageChannel::received, this,
            [this](const QCborMap& map)
            {
                receive(map);
            });
    process_->start(program_, {QString::number(fd)});
    if (!channel_)
    {
        return;
    }
    busyWithFile_ = false;
    unansweredChecks_ = 0;
    watchdog_.start();
    // A file left running counts against it only if the last worker died on its own, not when
    // the app stopped it.
    WorkerProtocol::Configure configure = configure_;
    configure.previousCrashed = everStarted_;
    send(configure);
    if (paused_)
    {
        send(WorkerProtocol::Pause{true});
    }
    if (everStarted_)
    {
        emit restarted(lastReason_);
    }
    everStarted_ = true;
}

void WorkerSupervisor::receive(const QCborMap& map)
{
    unansweredChecks_ = 0;
    const std::optional<WorkerProtocol::ToApp> message = WorkerProtocol::decodeToApp(map);
    if (!message)
    {
        qWarning("The indexer sent an unknown message");
        return;
    }
    if (std::holds_alternative<WorkerProtocol::Pong>(*message))
    {
        return;
    }
    if (std::holds_alternative<WorkerProtocol::Hello>(*message))
    {
        delay_ = firstDelay_; // it started fine, so the next failure starts the backoff over
    }
    else if (const auto* indexing = std::get_if<WorkerProtocol::Indexing>(&*message))
    {
        beganFile(indexing->file);
    }
    else if (const auto* stripping = std::get_if<WorkerProtocol::Stripping>(&*message))
    {
        beganFile(stripping->file);
    }
    else if (std::holds_alternative<WorkerProtocol::Indexed>(*message) ||
             std::holds_alternative<WorkerProtocol::Stripped>(*message) ||
             std::holds_alternative<WorkerProtocol::IndexIdle>(*message))
    {
        busyWithFile_ = false;
    }
    emit received(*message);
}

void WorkerSupervisor::beganFile(const QByteArray& file)
{
    busyWithFile_ = true;
    currentFile_ = file;
    sinceFileStarted_.start();
}

void WorkerSupervisor::checkAlive()
{
    // Counted rather than timed, so that the worker isn't blamed while the window itself is stuck
    // and answers wait unread. See PlayerSupervisor.
    if (unansweredChecks_ * watchdog_.interval() >= pingTimeout_)
    {
        died(QStringLiteral("stopped answering"));
    }
    else if (busyWithFile_ && !paused_ && sinceFileStarted_.elapsed() > fileTimeout_)
    {
        // The file is blamed when the new worker finds it still marked as running.
        died(QStringLiteral("stuck on one file"));
    }
    else if (channel_)
    {
        ++unansweredChecks_;
        send(WorkerProtocol::Ping{});
    }
}

void WorkerSupervisor::died(const QString& reason)
{
    const bool wasWanted = wanted_;
    lastReason_ = reason;
    stop();
    wanted_ = wasWanted;
    if (wanted_)
    {
        qWarning("The indexer %s%s; restarting it in %d s", qPrintable(reason),
                 busyWithFile_ ? (" while reading " + currentFile_).constData() : "",
                 delay_ / 1000);
        restartTimer_.start(delay_);
        delay_ = std::min(delay_ * 2, maxDelay_);
    }
}

void WorkerSupervisor::stop()
{
    wanted_ = false;
    watchdog_.stop();
    restartTimer_.stop();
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
            process->kill(); // every result it reported is already committed
        }
    }
}

} // namespace fezbeky
