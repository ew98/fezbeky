// SPDX-License-Identifier: MIT
#include "core/QuitSignals.hpp"

#include <array>
#include <csignal>
#include <stdexcept>

#include <fcntl.h>
#include <unistd.h>

namespace fezbeky
{

namespace
{

class SelfPipe
{
public:
    static inline std::array<int, 2> ends{-1, -1};

    static void onSignal(int number)
    {
        const auto byte = static_cast<unsigned char>(number);
        [[maybe_unused]] const ssize_t written = ::write(ends[1], &byte, 1); // signal-safe
    }
};

constexpr std::array kSignals{SIGINT, SIGTERM, SIGHUP};

} // namespace

QuitSignals::QuitSignals(QObject* parent) : QObject(parent)
{
    if (SelfPipe::ends[0] >= 0 || ::pipe2(SelfPipe::ends.data(), O_CLOEXEC | O_NONBLOCK) != 0)
    {
        throw std::runtime_error("cannot watch for quit signals");
    }
    notifier_ = std::make_unique<QSocketNotifier>(SelfPipe::ends[0], QSocketNotifier::Read);
    connect(notifier_.get(), &QSocketNotifier::activated, this,
            [this]
            {
                unsigned char byte = 0;
                while (::read(SelfPipe::ends[0], &byte, 1) == 1)
                {
                    emit quitRequested(byte);
                }
            });
    struct sigaction action
    {
    };
    action.sa_handler = &SelfPipe::onSignal;
    sigemptyset(&action.sa_mask);
    action.sa_flags = SA_RESTART;
    for (const int number : kSignals)
    {
        ::sigaction(number, &action, nullptr);
    }
}

QuitSignals::~QuitSignals()
{
    for (const int number : kSignals)
    {
        std::signal(number, SIG_DFL);
    }
    notifier_.reset();
    ::close(SelfPipe::ends[0]);
    ::close(SelfPipe::ends[1]);
    SelfPipe::ends = {-1, -1};
}

} // namespace fezbeky
