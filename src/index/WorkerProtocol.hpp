// SPDX-License-Identifier: MIT
#pragma once

#include "core/ScanEntry.hpp"
#include "ipc/MessageChannel.hpp"

#include <QCborArray>
#include <QCborMap>

#include <climits>
#include <filesystem>
#include <utility>
#include <vector>

namespace fezbeky
{

// Messages between the app and the worker. Paths are raw bytes, so names that are not valid
// UTF-8 survive.
class WorkerProtocol
{
public:
    // A longer list goes in several messages, because a message has a size limit. Far enough below
    // it for one more path of the greatest length, and for the rest of the message.
    static constexpr qsizetype kMostListBytes = 64 * 1024;
    static_assert(kMostListBytes + 2 * PATH_MAX < MessageChannel::kMaxMessageBytes);

    // How much of a list this file takes, at most.
    static qsizetype sizeOf(const ScanEntry& entry)
    {
        constexpr qsizetype kNamesAndNumbers = 64;
        return entry.relPath.size() + entry.hash.size() + kNamesAndNumbers;
    }

    // Parts of a list of paths that each fit in a message. At least one, which may be empty.
    static std::vector<QCborArray> parts(const QList<QByteArray>& paths)
    {
        constexpr qsizetype kLength = 9; // what is written before each path, at most
        std::vector<QCborArray> result(1);
        qsizetype size = 0;
        for (const QByteArray& path : paths)
        {
            if (size >= kMostListBytes)
            {
                result.emplace_back();
                size = 0;
            }
            result.back().append(path);
            size += path.size() + kLength;
        }
        return result;
    }

    static QCborMap configure(const std::filesystem::path& libraryDb,
                              const std::filesystem::path& derivedDb,
                              const std::filesystem::path& thumbnails)
    {
        return {{QStringLiteral("type"), QStringLiteral("configure")},
                {QStringLiteral("library"), bytes(libraryDb)},
                {QStringLiteral("derived"), bytes(derivedDb)},
                {QStringLiteral("thumbnails"), bytes(thumbnails)}};
    }

    static QCborMap scan(std::int64_t job, std::int64_t volumeId,
                         const std::filesystem::path& mountPoint,
                         const std::filesystem::path& folder)
    {
        return {{QStringLiteral("type"), QStringLiteral("scan")},
                {QStringLiteral("job"), static_cast<qint64>(job)},
                {QStringLiteral("volume"), static_cast<qint64>(volumeId)},
                {QStringLiteral("mount"), bytes(mountPoint)},
                {QStringLiteral("folder"), bytes(folder)}};
    }

    // volume id -> mount point
    static QCborMap index(const QHash<std::int64_t, QByteArray>& mounts)
    {
        QCborArray list;
        for (auto it = mounts.cbegin(); it != mounts.cend(); ++it)
        {
            list.append(QCborMap{{QStringLiteral("volume"), static_cast<qint64>(it.key())},
                                 {QStringLiteral("path"), it.value()}});
        }
        return {{QStringLiteral("type"), QStringLiteral("index")},
                {QStringLiteral("mounts"), list}};
    }

    static QCborMap pause(bool on)
    {
        return {{QStringLiteral("type"), QStringLiteral("pause")}, {QStringLiteral("on"), on}};
    }

    static QCborMap watch(const QList<QByteArray>& folders)
    {
        QCborArray list;
        for (const QByteArray& folder : folders)
        {
            list.append(folder);
        }
        return {{QStringLiteral("type"), QStringLiteral("watch")},
                {QStringLiteral("folders"), list}};
    }

    static QCborMap look(std::int64_t job, const std::filesystem::path& file,
                         const std::vector<std::int64_t>& timesMs)
    {
        QCborArray times;
        for (const std::int64_t time : timesMs)
        {
            times.append(static_cast<qint64>(time));
        }
        return {{QStringLiteral("type"), QStringLiteral("look")},
                {QStringLiteral("job"), static_cast<qint64>(job)},
                {QStringLiteral("file"), bytes(file)},
                {QStringLiteral("times"), times}};
    }

    static QCborArray encode(const std::vector<ScanEntry>& entries)
    {
        QCborArray out;
        for (const ScanEntry& entry : entries)
        {
            QCborMap item{{QStringLiteral("rel"), entry.relPath},
                          {QStringLiteral("size"), static_cast<qint64>(entry.size)},
                          {QStringLiteral("mtime"), static_cast<qint64>(entry.mtimeNs)}};
            if (!entry.hash.isEmpty())
            {
                item.insert(QStringLiteral("hash"), entry.hash);
            }
            if (entry.settling)
            {
                item.insert(QStringLiteral("settling"), true);
            }
            out.append(item);
        }
        return out;
    }

    static std::vector<ScanEntry> decode(const QCborArray& entries)
    {
        std::vector<ScanEntry> out;
        out.reserve(static_cast<std::size_t>(entries.size()));
        for (const QCborValue& value : entries)
        {
            const QCborMap item = value.toMap();
            ScanEntry entry;
            entry.relPath = item[QStringLiteral("rel")].toByteArray();
            entry.size = item[QStringLiteral("size")].toInteger();
            entry.mtimeNs = item[QStringLiteral("mtime")].toInteger();
            entry.hash = item[QStringLiteral("hash")].toByteArray();
            entry.settling = item[QStringLiteral("settling")].toBool();
            out.push_back(std::move(entry));
        }
        return out;
    }

    static QByteArray bytes(const std::filesystem::path& path)
    {
        return QByteArray::fromStdString(path.native());
    }

    static std::filesystem::path path(const QCborValue& value)
    {
        return std::filesystem::path(value.toByteArray().toStdString());
    }
};

} // namespace fezbeky
