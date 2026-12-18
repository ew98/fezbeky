// SPDX-License-Identifier: MIT
#pragma once

#include <QObject>
#include <QSocketNotifier>

#include <memory>

namespace fezbeky
{

// Turns SIGINT (Ctrl+C in a terminal), SIGTERM and SIGHUP into a normal, clean quit.
class QuitSignals : public QObject
{
    Q_OBJECT

public:
    // Only one may exist. Signal handlers are reset in programs this process starts.
    explicit QuitSignals(QObject* parent = nullptr);
    ~QuitSignals() override;

signals:
    void quitRequested(int signal);

private:
    std::unique_ptr<QSocketNotifier> notifier_;
};

} // namespace fezbeky
