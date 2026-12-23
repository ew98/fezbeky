// SPDX-License-Identifier: MIT
#pragma once

#include "core/UniqueFd.hpp"

#include <QCborMap>
#include <QObject>
#include <QSocketNotifier>

#include <deque>
#include <memory>
#include <utility>
#include <vector>

namespace fezbeky
{

// Exchanges messages with a child or parent process over an unnamed Unix socket pair.
// One packet is one message, and a message can carry open file descriptors.
class MessageChannel : public QObject
{
    Q_OBJECT

public:
    static constexpr int kVersion = 1;
    static constexpr int kMaxMessageBytes = 128 * 1024;
    static constexpr int kMaxFds = 4;

    using Fds = std::vector<UniqueFd>;

    explicit MessageChannel(UniqueFd socket, QObject* parent = nullptr);

    // Throws std::system_error if the sockets cannot be created.
    static std::pair<UniqueFd, UniqueFd> createPair();

    // Never blocks: messages wait in memory while the other side is busy.
    void send(const QCborMap& message, Fds fds = {});
    bool isOpen() const;

signals:
    void received(const QCborMap& message,
                  const std::shared_ptr<fezbeky::MessageChannel::Fds>& fds);
    void closed();

private:
    struct Outgoing
    {
        QByteArray bytes;
        Fds fds;
    };

    void readPending();
    void writePending();
    void close();

    UniqueFd socket_;
    std::unique_ptr<QSocketNotifier> reader_;
    std::unique_ptr<QSocketNotifier> writer_;
    std::deque<Outgoing> queue_;
};

} // namespace fezbeky
