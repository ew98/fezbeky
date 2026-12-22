// SPDX-License-Identifier: MIT
#include "ipc/MessageChannel.hpp"

#include <QCborValue>
#include <QDebug>
#include <QPointer>

#include <array>
#include <cerrno>
#include <cstring>
#include <system_error>

#include <sys/socket.h>

namespace fezbeky
{

MessageChannel::MessageChannel(UniqueFd socket, QObject* parent)
    : QObject(parent), socket_(std::move(socket)),
      reader_(std::make_unique<QSocketNotifier>(socket_.get(), QSocketNotifier::Read)),
      writer_(std::make_unique<QSocketNotifier>(socket_.get(), QSocketNotifier::Write))
{
    writer_->setEnabled(false);
    connect(reader_.get(), &QSocketNotifier::activated, this, &MessageChannel::readPending);
    connect(writer_.get(), &QSocketNotifier::activated, this, &MessageChannel::writePending);
}

std::pair<UniqueFd, UniqueFd> MessageChannel::createPair()
{
    std::array<int, 2> ends{};
    if (::socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0, ends.data()) != 0)
    {
        throw std::system_error(errno, std::generic_category(), "socketpair");
    }
    return {UniqueFd(ends[0]), UniqueFd(ends[1])};
}

bool MessageChannel::isOpen() const
{
    return socket_.isValid();
}

void MessageChannel::send(const QCborMap& message, Fds fds)
{
    if (!isOpen())
    {
        return;
    }
    QByteArray bytes = message.toCborValue().toCbor();
    if (bytes.size() > kMaxMessageBytes || fds.size() > kMaxFds)
    {
        qCritical("Dropped an oversized message (%lld bytes)",
                  static_cast<long long>(bytes.size()));
        return;
    }
    queue_.push_back({std::move(bytes), std::move(fds)});
    writePending();
}

void MessageChannel::writePending()
{
    while (isOpen() && !queue_.empty())
    {
        const Outgoing& next = queue_.front();
        iovec data{const_cast<char*>(next.bytes.constData()),
                   static_cast<size_t>(next.bytes.size())};
        alignas(cmsghdr) std::array<char, CMSG_SPACE(sizeof(int) * kMaxFds)> control{};
        msghdr header{};
        header.msg_iov = &data;
        header.msg_iovlen = 1;
        if (!next.fds.empty())
        {
            std::array<int, kMaxFds> raw{};
            for (size_t i = 0; i < next.fds.size(); ++i)
            {
                raw[i] = next.fds[i].get();
            }
            const size_t size = sizeof(int) * next.fds.size();
            header.msg_control = control.data();
            header.msg_controllen = CMSG_SPACE(size);
            cmsghdr* part = CMSG_FIRSTHDR(&header);
            part->cmsg_level = SOL_SOCKET;
            part->cmsg_type = SCM_RIGHTS;
            part->cmsg_len = CMSG_LEN(size);
            std::memcpy(CMSG_DATA(part), raw.data(), size);
        }
        if (::sendmsg(socket_.get(), &header, MSG_NOSIGNAL) >= 0)
        {
            queue_.pop_front();
            continue;
        }
        if (errno == EINTR)
        {
            continue;
        }
        if (errno == EAGAIN)
        {
            writer_->setEnabled(true);
            return;
        }
        close();
        return;
    }
    if (isOpen())
    {
        writer_->setEnabled(false);
    }
}

void MessageChannel::readPending()
{
    const QPointer<MessageChannel> self(this);
    while (self && isOpen())
    {
        QByteArray buffer(kMaxMessageBytes, Qt::Uninitialized);
        iovec data{buffer.data(), static_cast<size_t>(buffer.size())};
        alignas(cmsghdr) std::array<char, CMSG_SPACE(sizeof(int) * kMaxFds)> control{};
        msghdr header{};
        header.msg_iov = &data;
        header.msg_iovlen = 1;
        header.msg_control = control.data();
        header.msg_controllen = control.size();
        const ssize_t size = ::recvmsg(socket_.get(), &header, MSG_CMSG_CLOEXEC);
        if (size < 0 && errno == EINTR)
        {
            continue;
        }
        if (size < 0 && errno == EAGAIN)
        {
            return;
        }
        if (size <= 0)
        {
            close();
            return;
        }

        auto fds = std::make_shared<Fds>();
        for (cmsghdr* part = CMSG_FIRSTHDR(&header); part; part = CMSG_NXTHDR(&header, part))
        {
            if (part->cmsg_level == SOL_SOCKET && part->cmsg_type == SCM_RIGHTS)
            {
                std::array<int, kMaxFds> raw{};
                const size_t bytes = part->cmsg_len - CMSG_LEN(0);
                std::memcpy(raw.data(), CMSG_DATA(part), bytes);
                for (size_t i = 0; i < bytes / sizeof(int); ++i)
                {
                    fds->emplace_back(raw[i]);
                }
            }
        }
        buffer.truncate(size);
        QCborParserError error;
        const QCborValue value = QCborValue::fromCbor(buffer, &error);
        if (error.error != QCborError::NoError || !value.isMap() ||
            (header.msg_flags & (MSG_TRUNC | MSG_CTRUNC)))
        {
            qWarning("Ignored a malformed message");
            continue;
        }
        emit received(value.toMap(), fds);
    }
}

void MessageChannel::close()
{
    reader_->setEnabled(false);
    writer_->setEnabled(false);
    queue_.clear();
    socket_.reset();
    emit closed();
}

} // namespace fezbeky
