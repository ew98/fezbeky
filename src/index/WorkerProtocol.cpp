// SPDX-License-Identifier: MIT
#include "index/WorkerProtocol.hpp"

#include "ipc/MessageFormat.hpp"

#include <QCborArray>

#include <concepts>
#include <tuple>

namespace fezbeky
{

namespace
{

using Name = QLatin1StringView;

// A part of a message: the name it is sent under, and where it is kept.
template <typename Owner, typename Value> struct Field
{
    Name name;
    Value Owner::*place;
};

// Writes and reads everything named in Fields::kAll. Each name is there once for both, so what is
// written under one name can't be read under another.
template <typename Owner, typename Fields> struct FieldFormat
{
    static void write(QCborMap& map, const Owner& owner);
    static Owner read(const QCborMap& map);
};

// How a single value is written and read. A type that isn't here doesn't compile.
template <typename Value> struct ValueFormat;

template <typename Value>
    requires std::integral<Value> && (!std::same_as<Value, bool>)
struct ValueFormat<Value>
{
    static QCborValue write(Value value)
    {
        return static_cast<qint64>(value);
    }
    static Value read(const QCborValue& value)
    {
        return static_cast<Value>(value.toInteger());
    }
};

template <> struct ValueFormat<bool>
{
    static QCborValue write(bool value)
    {
        return value;
    }
    static bool read(const QCborValue& value)
    {
        return value.toBool();
    }
};

template <> struct ValueFormat<QByteArray>
{
    static QCborValue write(const QByteArray& value)
    {
        return value;
    }
    static QByteArray read(const QCborValue& value)
    {
        return value.toByteArray();
    }
};

template <> struct ValueFormat<QString>
{
    static QCborValue write(const QString& value)
    {
        return value;
    }
    static QString read(const QCborValue& value)
    {
        return value.toString();
    }
};

template <> struct ValueFormat<std::filesystem::path>
{
    static QCborValue write(const std::filesystem::path& value)
    {
        return QByteArray::fromStdString(value.native());
    }
    static std::filesystem::path read(const QCborValue& value)
    {
        return value.toByteArray().toStdString();
    }
};

template <> struct ValueFormat<ScanEntry>
{
    struct Fields
    {
        static constexpr std::tuple kAll{
            Field{Name("rel"), &ScanEntry::relPath}, Field{Name("size"), &ScanEntry::size},
            Field{Name("mtime"), &ScanEntry::mtimeNs}, Field{Name("hash"), &ScanEntry::hash},
            Field{Name("settling"), &ScanEntry::settling}};
    };

    static QCborValue write(const ScanEntry& entry)
    {
        QCborMap map;
        FieldFormat<ScanEntry, Fields>::write(map, entry);
        return map;
    }
    static ScanEntry read(const QCborValue& value)
    {
        return FieldFormat<ScanEntry, Fields>::read(value.toMap());
    }
};

template <typename List> struct ListFormat
{
    using Item = typename List::value_type;

    static QCborValue write(const List& list)
    {
        QCborArray array;
        for (const Item& item : list)
        {
            array.append(ValueFormat<Item>::write(item));
        }
        return array;
    }
    static List read(const QCborValue& value)
    {
        const QCborArray array = value.toArray();
        List list;
        list.reserve(static_cast<typename List::size_type>(array.size()));
        for (const QCborValue item : array)
        {
            list.push_back(ValueFormat<Item>::read(item));
        }
        return list;
    }
};

template <typename Item> struct ValueFormat<std::vector<Item>> : ListFormat<std::vector<Item>>
{
};
template <typename Item> struct ValueFormat<QList<Item>> : ListFormat<QList<Item>>
{
};

template <> struct ValueFormat<QHash<std::int64_t, QByteArray>>
{
    using Hash = QHash<std::int64_t, QByteArray>;

    static QCborValue write(const Hash& hash)
    {
        QCborMap map;
        for (auto it = hash.cbegin(); it != hash.cend(); ++it)
        {
            map[static_cast<qint64>(it.key())] = it.value();
        }
        return map;
    }
    static Hash read(const QCborValue& value)
    {
        Hash hash;
        for (const auto& [key, item] : value.toMap())
        {
            hash.insert(key.toInteger(), item.toByteArray());
        }
        return hash;
    }
};

template <typename Owner, typename Fields>
void FieldFormat<Owner, Fields>::write(QCborMap& map, const Owner& owner)
{
    std::apply(
        [&]<typename... Values>(const Field<Owner, Values>&... fields)
        {
            ((map[fields.name] = ValueFormat<Values>::write(owner.*fields.place)), ...);
        },
        Fields::kAll);
}

template <typename Owner, typename Fields>
Owner FieldFormat<Owner, Fields>::read(const QCborMap& map)
{
    Owner owner;
    std::apply(
        [&]<typename... Values>(const Field<Owner, Values>&... fields)
        {
            ((owner.*fields.place = ValueFormat<Values>::read(map[fields.name])), ...);
        },
        Fields::kAll);
    return owner;
}

// For a message that is described by a list of its fields.
template <typename Message> struct FieldMessageFormat : FieldFormat<Message, MessageFormat<Message>>
{
};

} // namespace

template <>
struct MessageFormat<WorkerProtocol::Configure> : FieldMessageFormat<WorkerProtocol::Configure>
{
    static constexpr Name kKind{"configure"};
    static constexpr std::tuple kAll{
        Field{Name("library"), &WorkerProtocol::Configure::libraryDb},
        Field{Name("derived"), &WorkerProtocol::Configure::derivedDb},
        Field{Name("thumbnails"), &WorkerProtocol::Configure::thumbnails},
        Field{Name("previousCrashed"), &WorkerProtocol::Configure::previousCrashed}};
};

template <> struct MessageFormat<WorkerProtocol::Scan> : FieldMessageFormat<WorkerProtocol::Scan>
{
    static constexpr Name kKind{"scan"};
    static constexpr std::tuple kAll{Field{Name("job"), &WorkerProtocol::Scan::job},
                                     Field{Name("volume"), &WorkerProtocol::Scan::volumeId},
                                     Field{Name("mount"), &WorkerProtocol::Scan::mountPoint},
                                     Field{Name("folder"), &WorkerProtocol::Scan::folder}};
};

template <> struct MessageFormat<WorkerProtocol::Index> : FieldMessageFormat<WorkerProtocol::Index>
{
    static constexpr Name kKind{"index"};
    static constexpr std::tuple kAll{Field{Name("mounts"), &WorkerProtocol::Index::mounts}};
};

template <> struct MessageFormat<WorkerProtocol::Pause> : FieldMessageFormat<WorkerProtocol::Pause>
{
    static constexpr Name kKind{"pause"};
    static constexpr std::tuple kAll{Field{Name("on"), &WorkerProtocol::Pause::on}};
};

template <> struct MessageFormat<WorkerProtocol::Watch> : FieldMessageFormat<WorkerProtocol::Watch>
{
    static constexpr Name kKind{"watch"};
    static constexpr std::tuple kAll{Field{Name("folders"), &WorkerProtocol::Watch::folders}};
};

template <> struct MessageFormat<WorkerProtocol::Look> : FieldMessageFormat<WorkerProtocol::Look>
{
    static constexpr Name kKind{"look"};
    static constexpr std::tuple kAll{Field{Name("job"), &WorkerProtocol::Look::job},
                                     Field{Name("file"), &WorkerProtocol::Look::file},
                                     Field{Name("times"), &WorkerProtocol::Look::timesMs}};
};

template <> struct MessageFormat<WorkerProtocol::Ping> : EmptyMessageFormat<WorkerProtocol::Ping>
{
    static constexpr Name kKind{"ping"};
};

template <> struct MessageFormat<WorkerProtocol::Hello> : EmptyMessageFormat<WorkerProtocol::Hello>
{
    static constexpr Name kKind{"hello"};
};

template <> struct MessageFormat<WorkerProtocol::Pong> : EmptyMessageFormat<WorkerProtocol::Pong>
{
    static constexpr Name kKind{"pong"};
};

template <> struct MessageFormat<WorkerProtocol::Found> : FieldMessageFormat<WorkerProtocol::Found>
{
    static constexpr Name kKind{"found"};
    static constexpr std::tuple kAll{Field{Name("job"), &WorkerProtocol::Found::job},
                                     Field{Name("volume"), &WorkerProtocol::Found::volumeId},
                                     Field{Name("entries"), &WorkerProtocol::Found::entries}};
};

template <>
struct MessageFormat<WorkerProtocol::Scanned> : FieldMessageFormat<WorkerProtocol::Scanned>
{
    static constexpr Name kKind{"scanned"};
    static constexpr std::tuple kAll{
        Field{Name("job"), &WorkerProtocol::Scanned::job},
        Field{Name("volume"), &WorkerProtocol::Scanned::volumeId},
        Field{Name("prefix"), &WorkerProtocol::Scanned::prefix},
        Field{Name("unreadable"), &WorkerProtocol::Scanned::unreadable},
        Field{Name("unreadableCount"), &WorkerProtocol::Scanned::unreadableCount},
        Field{Name("rootMissing"), &WorkerProtocol::Scanned::rootMissing},
        Field{Name("cancelled"), &WorkerProtocol::Scanned::cancelled},
        Field{Name("settling"), &WorkerProtocol::Scanned::settling}};
};

template <>
struct MessageFormat<WorkerProtocol::Changed> : FieldMessageFormat<WorkerProtocol::Changed>
{
    static constexpr Name kKind{"changed"};
    static constexpr std::tuple kAll{Field{Name("folders"), &WorkerProtocol::Changed::folders}};
};

template <>
struct MessageFormat<WorkerProtocol::Indexing> : FieldMessageFormat<WorkerProtocol::Indexing>
{
    static constexpr Name kKind{"indexing"};
    static constexpr std::tuple kAll{Field{Name("video"), &WorkerProtocol::Indexing::videoId},
                                     Field{Name("file"), &WorkerProtocol::Indexing::file}};
};

template <>
struct MessageFormat<WorkerProtocol::Indexed> : FieldMessageFormat<WorkerProtocol::Indexed>
{
    static constexpr Name kKind{"indexed"};
    static constexpr std::tuple kAll{Field{Name("video"), &WorkerProtocol::Indexed::videoId},
                                     Field{Name("file"), &WorkerProtocol::Indexed::file},
                                     Field{Name("ok"), &WorkerProtocol::Indexed::ok},
                                     Field{Name("error"), &WorkerProtocol::Indexed::error}};
};

template <>
struct MessageFormat<WorkerProtocol::Stripping> : FieldMessageFormat<WorkerProtocol::Stripping>
{
    static constexpr Name kKind{"stripping"};
    static constexpr std::tuple kAll{Field{Name("video"), &WorkerProtocol::Stripping::videoId},
                                     Field{Name("file"), &WorkerProtocol::Stripping::file},
                                     Field{Name("left"), &WorkerProtocol::Stripping::left}};
};

template <>
struct MessageFormat<WorkerProtocol::Stripped> : FieldMessageFormat<WorkerProtocol::Stripped>
{
    static constexpr Name kKind{"stripped"};
    static constexpr std::tuple kAll{Field{Name("video"), &WorkerProtocol::Stripped::videoId},
                                     Field{Name("file"), &WorkerProtocol::Stripped::file},
                                     Field{Name("ok"), &WorkerProtocol::Stripped::ok},
                                     Field{Name("error"), &WorkerProtocol::Stripped::error}};
};

template <>
struct MessageFormat<WorkerProtocol::IndexIdle> : FieldMessageFormat<WorkerProtocol::IndexIdle>
{
    static constexpr Name kKind{"indexIdle"};
    static constexpr std::tuple kAll{
        Field{Name("recovered"), &WorkerProtocol::IndexIdle::recovered},
        Field{Name("done"), &WorkerProtocol::IndexIdle::done},
        Field{Name("unreachable"), &WorkerProtocol::IndexIdle::unreachable}};
};

template <>
struct MessageFormat<WorkerProtocol::Looked> : FieldMessageFormat<WorkerProtocol::Looked>
{
    static constexpr Name kKind{"looked"};
    static constexpr std::tuple kAll{Field{Name("job"), &WorkerProtocol::Looked::job},
                                     Field{Name("pictures"), &WorkerProtocol::Looked::pictures}};
};

QCborMap WorkerProtocol::encode(const ToWorker& message)
{
    return MessageCodec<ToWorker>::encode(message);
}

QCborMap WorkerProtocol::encode(const ToApp& message)
{
    return MessageCodec<ToApp>::encode(message);
}

std::optional<WorkerProtocol::ToWorker> WorkerProtocol::decodeToWorker(const QCborMap& map)
{
    return MessageCodec<ToWorker>::decode(map);
}

std::optional<WorkerProtocol::ToApp> WorkerProtocol::decodeToApp(const QCborMap& map)
{
    return MessageCodec<ToApp>::decode(map);
}

} // namespace fezbeky
