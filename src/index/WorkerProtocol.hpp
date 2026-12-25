// SPDX-License-Identifier: MIT
#pragma once

#include "core/ScanEntry.hpp"
#include "ipc/MessageChannel.hpp"

#include <QByteArray>
#include <QCborArray>
#include <QCborMap>
#include <QHash>
#include <QList>
#include <QString>

#include <climits>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <utility>
#include <variant>
#include <vector>

namespace fezbeky
{

// The messages between the app and the worker process, which reads the video folders. Only this
// class knows how they are written. Paths are raw bytes, so names that are not valid UTF-8 survive.
class WorkerProtocol
{
public:
    // From the app to the worker.

    // Always the first one.
    struct Configure
    {
        std::filesystem::path libraryDb;
        std::filesystem::path derivedDb;
        std::filesystem::path thumbnails;
        bool previousCrashed = false; // the worker before this one
        bool operator==(const Configure&) const = default;
    };
    // Look for videos in a folder. Answered with any number of Found, then Scanned.
    struct Scan
    {
        std::int64_t job = 0; // comes back in the answers
        std::int64_t volumeId = 0;
        std::filesystem::path mountPoint;
        std::filesystem::path folder;
        bool operator==(const Scan&) const = default;
    };
    // Read the videos in the library that weren't read yet. Answered with IndexIdle in the end.
    struct Index
    {
        QHash<std::int64_t, QByteArray> mounts; // volume id -> mount point
        bool operator==(const Index&) const = default;
    };
    // Stop working for now, or go on.
    struct Pause
    {
        bool on = false;
        bool operator==(const Pause&) const = default;
    };
    // Tell with Changed when something changes in these folders, instead of the ones before.
    struct Watch
    {
        QList<QByteArray> folders;
        bool operator==(const Watch&) const = default;
    };
    // Take pictures from a video. Answered with Looked.
    struct Look
    {
        std::int64_t job = 0;
        std::filesystem::path file;
        std::vector<std::int64_t> timesMs;
        bool operator==(const Look&) const = default;
    };
    // Answered with Pong.
    struct Ping
    {
        bool operator==(const Ping&) const = default;
    };

    // From the worker to the app.

    struct Hello
    {
        bool operator==(const Hello&) const = default;
    };
    struct Pong
    {
        bool operator==(const Pong&) const = default;
    };
    // Some of the files of a scan.
    struct Found
    {
        std::int64_t job = 0;
        std::int64_t volumeId = 0;
        std::vector<ScanEntry> entries;
        bool operator==(const Found&) const = default;
    };
    // The end of a scan.
    struct Scanned
    {
        std::int64_t job = 0;
        std::int64_t volumeId = 0;
        QByteArray prefix;            // the folder, from the mount point
        QList<QByteArray> unreadable; // only the first ones, to show
        qint64 unreadableCount = 0;   // all of them
        bool rootMissing = false;     // the folder itself wasn't there
        bool cancelled = false;
        int settling = 0; // files that may still be written, to look at again
        bool operator==(const Scanned&) const = default;
    };
    struct Changed
    {
        QList<QByteArray> folders;
        bool operator==(const Changed&) const = default;
    };
    // It begins to read a video, for its details and poster.
    struct Indexing
    {
        std::int64_t videoId = 0;
        QByteArray file;
        bool operator==(const Indexing&) const = default;
    };
    struct Indexed
    {
        std::int64_t videoId = 0;
        QByteArray file;
        bool ok = false;
        QString error;
        bool operator==(const Indexed&) const = default;
    };
    // It begins to make a video's picture strip.
    struct Stripping
    {
        std::int64_t videoId = 0;
        QByteArray file;
        int left = 0; // strips still to make
        bool operator==(const Stripping&) const = default;
    };
    struct Stripped
    {
        std::int64_t videoId = 0;
        QByteArray file;
        bool ok = false;
        QString error;
        bool operator==(const Stripped&) const = default;
    };
    // Nothing is left to read.
    struct IndexIdle
    {
        int recovered = 0;   // files left unfinished by the worker before
        int done = 0;        // videos read
        int unreachable = 0; // videos whose drive isn't connected
        bool operator==(const IndexIdle&) const = default;
    };
    struct Looked
    {
        std::int64_t job = 0;
        std::vector<QByteArray> pictures; // one for each time asked; empty if there is none
        bool operator==(const Looked&) const = default;
    };

    using ToWorker = std::variant<Configure, Scan, Index, Pause, Watch, Look, Ping>;
    using ToApp = std::variant<Hello, Pong, Found, Scanned, Changed, Indexing, Indexed, Stripping,
                               Stripped, IndexIdle, Looked>;

    static QCborMap encode(const ToWorker& message);
    static QCborMap encode(const ToApp& message);
    // Empty if the message is unknown.
    static std::optional<ToWorker> decodeToWorker(const QCborMap& map);
    static std::optional<ToApp> decodeToApp(const QCborMap& map);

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
