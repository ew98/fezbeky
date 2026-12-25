// SPDX-License-Identifier: MIT
#pragma once

#include "index/WorkerProtocol.hpp"
#include "ipc/MessageChannel.hpp"

#include <QElapsedTimer>
#include <QObject>
#include <QProcess>
#include <QTimer>

#include <memory>

namespace fezbeky
{

// The UI's side of the worker process. Starts it, restarts it with a growing delay if it dies or
// stops answering, and replays the configure message to each new process.
class WorkerSupervisor : public QObject
{
    Q_OBJECT

public:
    explicit WorkerSupervisor(QString program, QObject* parent = nullptr);
    ~WorkerSupervisor() override;

    // Sent first to every worker process this supervisor starts.
    void setConfiguration(const WorkerProtocol::Configure& configure);
    void start();
    void stop();
    // Dropped if the worker is not running; callers resend after restarted().
    void send(const WorkerProtocol::ToWorker& message);
    // While paused, the worker neither scans nor reads videos. It stops within moments and goes on
    // where it was. Remembered for the next worker process.
    void setPaused(bool paused);
    bool isRunning() const;
    qint64 processId() const;

    void setHangTimeout(int pingMs, int fileMs);
    void setRestartDelay(int firstMs, int maxMs);

signals:
    // Everything but Pong.
    void received(const fezbeky::WorkerProtocol::ToApp& message);
    // A new worker process is ready after the previous one died.
    void restarted(const QString& reason);

private:
    void launch();
    void receive(const QCborMap& map);
    void beganFile(const QByteArray& file);
    void died(const QString& reason);
    void checkAlive();

    QString program_;
    WorkerProtocol::Configure configure_;
    std::unique_ptr<QProcess> process_;
    std::unique_ptr<MessageChannel> channel_;
    QTimer watchdog_;
    QTimer restartTimer_;
    int unansweredChecks_ = 0; // since the worker's last message
    QElapsedTimer sinceFileStarted_;
    bool busyWithFile_ = false;
    QByteArray currentFile_;
    bool paused_ = false;
    bool wanted_ = false;
    bool everStarted_ = false;
    int pingTimeout_ = 10000;
    int fileTimeout_ = 120000;
    int firstDelay_ = 1000;
    int maxDelay_ = 60000;
    int delay_ = 1000;
    QString lastReason_;
};

} // namespace fezbeky
