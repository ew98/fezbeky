// SPDX-License-Identifier: MIT
#include "player/PlayerProtocol.hpp"

#include <QCborArray>

#include <cstddef>
#include <utility>

namespace fezbeky
{

namespace
{

using Name = QLatin1StringView;

constexpr Name kType("type");
constexpr Name kGeneration("generation");
constexpr Name kReason{"reason"};
constexpr Name kBuffer("buffer");
constexpr Name kWidth("width");
constexpr Name kHeight("height");
constexpr Name kName("name");
constexpr Name kValue("value");

int number(const QCborMap& map, Name name)
{
    return static_cast<int>(map[name].toInteger());
}

void writeSize(QCborMap& map, QSize size)
{
    map[kWidth] = size.width();
    map[kHeight] = size.height();
}

QSize readSize(const QCborMap& map)
{
    return {number(map, kWidth), number(map, kHeight)};
}

// How one kind of message is written and read. A message without one doesn't compile.
template <typename Message> struct Format;

// For messages that say everything with their type.
template <typename Message> struct EmptyFormat
{
    static void write(QCborMap&, const Message&)
    {
    }
    static Message read(const QCborMap&)
    {
        return {};
    }
};

template <> struct Format<PlayerProtocol::Start>
{
    static constexpr Name kKind{"start"};
    static constexpr Name kRenderNode{"renderNode"};

    static void write(QCborMap& map, const PlayerProtocol::Start& message)
    {
        map[kRenderNode] = message.renderNode;
    }
    static PlayerProtocol::Start read(const QCborMap& map)
    {
        return {map[kRenderNode].toByteArray()};
    }
};

template <> struct Format<PlayerProtocol::Load>
{
    static constexpr Name kKind{"load"};
    static constexpr Name kPath{"path"};
    static constexpr Name kStart{"start"};

    static void write(QCborMap& map, const PlayerProtocol::Load& message)
    {
        map[kPath] = message.path;
        map[kStart] = message.startSeconds;
    }
    static PlayerProtocol::Load read(const QCborMap& map)
    {
        return {map[kPath].toByteArray(), map[kStart].toDouble()};
    }
};

template <> struct Format<PlayerProtocol::Resize>
{
    static constexpr Name kKind{"resize"};

    static void write(QCborMap& map, const PlayerProtocol::Resize& message)
    {
        writeSize(map, message.size);
    }
    static PlayerProtocol::Resize read(const QCborMap& map)
    {
        return {readSize(map)};
    }
};

template <> struct Format<PlayerProtocol::Command>
{
    static constexpr Name kKind{"command"};
    static constexpr Name kWords{"args"};

    static void write(QCborMap& map, const PlayerProtocol::Command& message)
    {
        map[kWords] = QCborArray::fromStringList(message.words);
    }
    static PlayerProtocol::Command read(const QCborMap& map)
    {
        PlayerProtocol::Command message;
        for (const QCborValue word : map[kWords].toArray())
        {
            message.words.append(word.toString());
        }
        return message;
    }
};

template <> struct Format<PlayerProtocol::SetProperty>
{
    static constexpr Name kKind{"set"};

    static void write(QCborMap& map, const PlayerProtocol::SetProperty& message)
    {
        map[kName] = message.name;
        map[kValue] = message.value;
    }
    static PlayerProtocol::SetProperty read(const QCborMap& map)
    {
        return {map[kName].toString(), map[kValue].toString()};
    }
};

template <> struct Format<PlayerProtocol::ReleaseBuffer>
{
    static constexpr Name kKind{"release"};

    static void write(QCborMap& map, const PlayerProtocol::ReleaseBuffer& message)
    {
        map[kGeneration] = message.generation;
        map[kBuffer] = message.index;
    }
    static PlayerProtocol::ReleaseBuffer read(const QCborMap& map)
    {
        return {number(map, kGeneration), number(map, kBuffer)};
    }
};

template <> struct Format<PlayerProtocol::BufferUnusable>
{
    static constexpr Name kKind{"unusable"};

    static void write(QCborMap& map, const PlayerProtocol::BufferUnusable& message)
    {
        map[kGeneration] = message.generation;
        map[kReason] = message.reason;
    }
    static PlayerProtocol::BufferUnusable read(const QCborMap& map)
    {
        return {number(map, kGeneration), map[kReason].toString()};
    }
};

template <> struct Format<PlayerProtocol::Ping> : EmptyFormat<PlayerProtocol::Ping>
{
    static constexpr Name kKind{"ping"};
};

template <> struct Format<PlayerProtocol::Hello>
{
    static constexpr Name kKind{"hello"};
    static constexpr Name kVersion{"version"};

    static void write(QCborMap& map, const PlayerProtocol::Hello& message)
    {
        map[kVersion] = message.version;
    }
    static PlayerProtocol::Hello read(const QCborMap& map)
    {
        return {number(map, kVersion)};
    }
};

template <> struct Format<PlayerProtocol::Pong> : EmptyFormat<PlayerProtocol::Pong>
{
    static constexpr Name kKind{"pong"};
};

template <> struct Format<PlayerProtocol::RendererChosen>
{
    static constexpr Name kKind{"renderer"};
    static constexpr Name kGpu{"gpu"};
    static constexpr Name kCardUnusable{"cardUnusable"};

    static void write(QCborMap& map, const PlayerProtocol::RendererChosen& message)
    {
        map[kGpu] = message.gpu;
        map[kCardUnusable] = message.cardUnusable;
        map[kReason] = message.reason;
    }
    static PlayerProtocol::RendererChosen read(const QCborMap& map)
    {
        return {map[kGpu].toBool(), map[kCardUnusable].toBool(), map[kReason].toString()};
    }
};

template <> struct Format<PlayerProtocol::BufferAdded>
{
    static constexpr Name kKind{"buffer"};
    static constexpr Name kMemory{"memory"};
    static constexpr Name kCard{"card"};
    static constexpr Name kShared{"shared"};
    static constexpr Name kStride{"stride"};
    static constexpr Name kFourcc{"fourcc"};
    static constexpr Name kModifier{"modifier"};
    static constexpr Name kPlanes{"planes"};

    static void write(QCborMap& map, const PlayerProtocol::BufferAdded& message)
    {
        map[kGeneration] = message.generation;
        map[kBuffer] = message.index;
        writeSize(map, message.size);
        if (const auto* card = std::get_if<CardMemoryLayout>(&message.layout))
        {
            QCborArray planes;
            for (const CardMemoryLayout::Plane& plane : card->planes)
            {
                planes.append(QCborArray{plane.offset, plane.stride});
            }
            map[kMemory] = kCard;
            map[kFourcc] = card->fourcc;
            map[kModifier] = static_cast<qint64>(card->modifier);
            map[kPlanes] = planes;
        }
        else
        {
            map[kMemory] = kShared;
            map[kStride] = std::get<SharedMemoryLayout>(message.layout).stride;
        }
    }
    static PlayerProtocol::BufferAdded read(const QCborMap& map)
    {
        return {number(map, kGeneration), number(map, kBuffer), readSize(map), readLayout(map)};
    }

private:
    static BufferLayout readLayout(const QCborMap& map)
    {
        if (map[kMemory].toString() != kCard)
        {
            return SharedMemoryLayout{map[kStride].toInteger()};
        }
        CardMemoryLayout card;
        card.fourcc = number(map, kFourcc);
        card.modifier = static_cast<quint64>(map[kModifier].toInteger());
        for (const QCborValue value : map[kPlanes].toArray())
        {
            const QCborArray plane = value.toArray();
            card.planes.push_back({static_cast<int>(plane.at(0).toInteger()),
                                   static_cast<int>(plane.at(1).toInteger())});
        }
        return card;
    }
};

template <> struct Format<PlayerProtocol::FrameReady>
{
    static constexpr Name kKind{"frame"};

    static void write(QCborMap& map, const PlayerProtocol::FrameReady& message)
    {
        map[kGeneration] = message.generation;
        map[kBuffer] = message.index;
    }
    static PlayerProtocol::FrameReady read(const QCborMap& map)
    {
        return {number(map, kGeneration), number(map, kBuffer)};
    }
};

template <> struct Format<PlayerProtocol::Loaded> : EmptyFormat<PlayerProtocol::Loaded>
{
    static constexpr Name kKind{"loaded"};
};

template <> struct Format<PlayerProtocol::Failed>
{
    static constexpr Name kKind{"ended"};
    static constexpr Name kError{"error"};

    static void write(QCborMap& map, const PlayerProtocol::Failed& message)
    {
        map[kError] = message.error;
    }
    static PlayerProtocol::Failed read(const QCborMap& map)
    {
        return {map[kError].toString()};
    }
};

template <> struct Format<PlayerProtocol::NoPictures>
{
    static constexpr Name kKind{"no-pictures"};

    static void write(QCborMap& map, const PlayerProtocol::NoPictures& message)
    {
        map[kReason] = message.reason;
    }
    static PlayerProtocol::NoPictures read(const QCborMap& map)
    {
        return {map[kReason].toString()};
    }
};

template <> struct Format<PlayerProtocol::PropertyChanged>
{
    static constexpr Name kKind{"property"};

    static void write(QCborMap& map, const PlayerProtocol::PropertyChanged& message)
    {
        map[kName] = message.name;
        map[kValue] = message.value;
    }
    static PlayerProtocol::PropertyChanged read(const QCborMap& map)
    {
        return {map[kName].toString(), map[kValue]};
    }
};

template <typename Messages> QCborMap encodeAny(const Messages& messages)
{
    return std::visit(
        []<typename Message>(const Message& message)
        {
            QCborMap map;
            map[kType] = Format<Message>::kKind;
            Format<Message>::write(map, message);
            return map;
        },
        messages);
}

template <typename Messages> std::optional<Messages> decodeAny(const QCborMap& map)
{
    const QString type = map[kType].toString();
    std::optional<Messages> result;
    const auto tryOne = [&]<std::size_t kIndex>()
    {
        using Message = std::variant_alternative_t<kIndex, Messages>;
        if (type == Format<Message>::kKind)
        {
            result = Format<Message>::read(map);
        }
    };
    [&]<std::size_t... kIndexes>(std::index_sequence<kIndexes...>)
    {
        (tryOne.template operator()<kIndexes>(), ...);
    }(std::make_index_sequence<std::variant_size_v<Messages>>());
    return result;
}

} // namespace

QCborMap PlayerProtocol::encode(const ToPlayer& message)
{
    return encodeAny(message);
}

QCborMap PlayerProtocol::encode(const ToWindow& message)
{
    return encodeAny(message);
}

std::optional<PlayerProtocol::ToPlayer> PlayerProtocol::decodeToPlayer(const QCborMap& map)
{
    return decodeAny<ToPlayer>(map);
}

std::optional<PlayerProtocol::ToWindow> PlayerProtocol::decodeToWindow(const QCborMap& map)
{
    return decodeAny<ToWindow>(map);
}

} // namespace fezbeky
