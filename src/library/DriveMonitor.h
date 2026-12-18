// SPDX-License-Identifier: MIT
#pragma once

#include <QObject>
#include <QSocketNotifier>
#include <QTimer>

#include <memory>

namespace fezbeky
{

// Notices drives and shares being mounted and unmounted, through the kernel's change signal on
// /proc/self/mountinfo.
class DriveMonitor : public QObject
{
    Q_OBJECT

public:
    explicit DriveMonitor(QObject* parent = nullptr);
    ~DriveMonitor() override;

signals:
    // Sent once things have been quiet for a second.
    void mountsChanged();

private:
    int fd_ = -1;
    std::unique_ptr<QSocketNotifier> notifier_;
    QTimer settle_;
};

} // namespace fezbeky
