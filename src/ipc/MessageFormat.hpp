// SPDX-License-Identifier: MIT
#pragma once

#include <QCborMap>
#include <QCborValue>
#include <QLatin1StringView>
#include <QString>

#include <cstddef>
#include <optional>
#include <utility>
#include <variant>

namespace fezbeky
{

// How one kind of message is written and read: its name in kKind, write() and read(). Each protocol
// has one of these for each of its messages. A message without one doesn't compile.
template <typename Message> struct MessageFormat;

// For messages that say everything with their name.
template <typename Message> struct EmptyMessageFormat
{
    static void write(QCborMap&, const Message&)
    {
    }
    static Message read(const QCborMap&)
    {
        return {};
    }
};

// Writes and reads any message of a protocol. Messages is a std::variant of its kinds.
template <typename Messages> class MessageCodec
{
public:
    static QCborMap encode(const Messages& messages)
    {
        return std::visit(
            []<typename Message>(const Message& message)
            {
                QCborMap map;
                map[kType] = MessageFormat<Message>::kKind;
                MessageFormat<Message>::write(map, message);
                return map;
            },
            messages);
    }

    // Empty if the message is unknown.
    static std::optional<Messages> decode(const QCborMap& map)
    {
        const QString type = map[kType].toString();
        std::optional<Messages> result;
        const auto tryOne = [&]<std::size_t kIndex>()
        {
            using Message = std::variant_alternative_t<kIndex, Messages>;
            if (type == MessageFormat<Message>::kKind)
            {
                result = MessageFormat<Message>::read(map);
            }
        };
        [&]<std::size_t... kIndexes>(std::index_sequence<kIndexes...>)
        {
            (tryOne.template operator()<kIndexes>(), ...);
        }(std::make_index_sequence<std::variant_size_v<Messages>>());
        return result;
    }

private:
    static constexpr QLatin1StringView kType{"type"};
};

} // namespace fezbeky
