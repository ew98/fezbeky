// SPDX-License-Identifier: MIT
#pragma once

#include "player/BufferLayout.hpp"

#include <QByteArray>
#include <QCborMap>
#include <QCborValue>
#include <QSize>
#include <QString>
#include <QStringList>

#include <optional>
#include <variant>

namespace fezbeky
{

// The messages between the window and the player process. Only this class knows how they are
// written.
class PlayerProtocol
{
public:
    // From the window to the player.

    // Always the first one.
    struct Start
    {
        QByteArray renderNode; // the graphics card to use, or empty to share ordinary memory
        bool operator==(const Start&) const = default;
    };
    struct Load
    {
        QByteArray path; // raw bytes, so names that are not valid UTF-8 survive
        double startSeconds = 0;
        bool operator==(const Load&) const = default;
    };
    // The video's area in the window, in pixels.
    struct Resize
    {
        QSize size;
        bool operator==(const Resize&) const = default;
    };
    // One of mpv's commands.
    struct Command
    {
        QStringList words;
        bool operator==(const Command&) const = default;
    };
    // One of mpv's properties.
    struct SetProperty
    {
        QString name;
        QString value;
        bool operator==(const SetProperty&) const = default;
    };
    // The window no longer shows this buffer.
    struct ReleaseBuffer
    {
        int generation = 0;
        int index = 0;
        bool operator==(const ReleaseBuffer&) const = default;
    };

    // The window can't open a buffer it was given, so it can't show anything.
    struct BufferUnusable
    {
        int generation = 0;
        QString reason; // for the log
        bool operator==(const BufferUnusable&) const = default;
    };
    // Answered with Pong.
    struct Ping
    {
        bool operator==(const Ping&) const = default;
    };

    // From the player to the window.

    struct Hello
    {
        int version = 0;
        bool operator==(const Hello&) const = default;
    };
    struct Pong
    {
        bool operator==(const Pong&) const = default;
    };
    struct RendererChosen
    {
        bool gpu = false;
        bool cardUnusable = false; // found out while using it, so don't try it again
        QString reason;            // for the log, if it isn't the card
        bool operator==(const RendererChosen&) const = default;
    };
    // Sent with the buffer's file descriptors. A new generation replaces all buffers.
    struct BufferAdded
    {
        int generation = 0;
        int index = 0;
        QSize size;
        BufferLayout layout;
        bool operator==(const BufferAdded&) const = default;
    };
    // There is a new picture in this buffer. The player leaves it alone until it is released.
    struct FrameReady
    {
        int generation = 0;
        int index = 0;
        bool operator==(const FrameReady&) const = default;
    };
    struct Loaded
    {
        bool operator==(const Loaded&) const = default;
    };
    // The video can't be played, or not any further.
    struct Failed
    {
        QString error;
        bool operator==(const Failed&) const = default;
    };
    // Neither the graphics card nor shared memory can bring pictures to the window. That says
    // nothing about the video. reason: for the log.
    struct NoPictures
    {
        QString reason;
        bool operator==(const NoPictures&) const = default;
    };
    struct PropertyChanged
    {
        QString name;
        QCborValue value;
        bool operator==(const PropertyChanged&) const = default;
    };

    using ToPlayer = std::variant<Start, Load, Resize, Command, SetProperty, ReleaseBuffer,
                                  BufferUnusable, Ping>;
    using ToWindow = std::variant<Hello, Pong, RendererChosen, BufferAdded, FrameReady, Loaded,
                                  Failed, NoPictures, PropertyChanged>;

    static QCborMap encode(const ToPlayer& message);
    static QCborMap encode(const ToWindow& message);
    // Empty if the message is unknown.
    static std::optional<ToPlayer> decodeToPlayer(const QCborMap& map);
    static std::optional<ToWindow> decodeToWindow(const QCborMap& map);
};

} // namespace fezbeky
