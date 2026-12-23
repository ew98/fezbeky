// SPDX-License-Identifier: MIT
#include "library/DriveMonitor.hpp"

#include <fcntl.h>
#include <unistd.h>

namespace fezbeky
{

DriveMonitor::DriveMonitor(QObject* parent) : QObject(parent)
{
    settle_.setSingleShot(true);
    settle_.setInterval(1000);
    connect(&settle_, &QTimer::timeout, this, &DriveMonitor::mountsChanged);
    fd_.reset(::open("/proc/self/mountinfo", O_RDONLY | O_CLOEXEC));
    if (!fd_.isValid())
    {
        return;
    }
    notifier_ = std::make_unique<QSocketNotifier>(fd_.get(), QSocketNotifier::Exception);
    connect(notifier_.get(), &QSocketNotifier::activated, this,
            [this]
            {
                // The file has to be read again for the next change to be signalled.
                char buffer[4096];
                ::lseek(fd_.get(), 0, SEEK_SET);
                while (::read(fd_.get(), buffer, sizeof buffer) > 0)
                {
                }
                settle_.start();
            });
}

} // namespace fezbeky
