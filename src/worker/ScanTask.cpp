// SPDX-License-Identifier: MIT
#include "worker/ScanTask.hpp"

#include "db/Database.hpp"
#include "index/WorkerProtocol.hpp"
#include "library/FileIdentifier.hpp"
#include "library/FolderScanner.hpp"
#include "library/SourceFile.hpp"

#include <QHash>

#include <chrono>
#include <utility>

namespace fezbeky
{

namespace
{

class Known
{
public:
    struct File
    {
        std::int64_t size = 0;
        std::int64_t mtimeNs = 0;
    };

    // What the library already records for files under the folder.
    static QHash<QByteArray, File> load(const std::filesystem::path& libraryDb,
                                        std::int64_t volumeId, const QByteArray& prefix)
    {
        QHash<QByteArray, File> known;
        std::error_code error;
        if (!std::filesystem::exists(libraryDb, error))
        {
            return known;
        }
        Database db(libraryDb, Database::Mode::ReadOnly);
        const QByteArray withSlash = prefix.isEmpty() ? QByteArray() : prefix + '/';
        Statement query = db.prepare("SELECT rel_path, size, mtime_ns FROM location WHERE "
                                     "volume_id = ?1 AND (?2 = 0 OR substr(rel_path, 1, ?2) = ?3)");
        query.bind(1, volumeId).bind(2, static_cast<std::int64_t>(withSlash.size()));
        query.bindBlob(3, withSlash);
        while (query.step())
        {
            known.insert(query.blob(0), File{query.integer(1), query.integer(2)});
        }
        return known;
    }
};

class Relative
{
public:
    static QByteArray to(const std::filesystem::path& base, const std::filesystem::path& path)
    {
        const std::filesystem::path relative = path.lexically_relative(base);
        if (relative.empty() || relative == ".")
        {
            return {};
        }
        return QByteArray::fromStdString(relative.native());
    }
};

} // namespace

ScanTask::ScanTask(std::filesystem::path libraryDb, PauseGate& gate)
    : libraryDb_(std::move(libraryDb)), gate_(gate)
{
}

void ScanTask::cancel()
{
    cancel_ = true;
}

void ScanTask::scan(const ScanRequest& request)
{
    cancel_ = false;
    gate_.waitWhilePaused();
    const QByteArray prefix = Relative::to(request.mountPoint, request.folder);
    QHash<QByteArray, Known::File> known;
    try
    {
        known = Known::load(libraryDb_, request.volumeId, prefix);
    }
    catch (const DatabaseError&)
    {
        // Without it every file is hashed, which is slower but still right.
    }
    const std::int64_t now = std::chrono::duration_cast<std::chrono::nanoseconds>(
                                 std::chrono::system_clock::now().time_since_epoch())
                                 .count();
    std::vector<ScanEntry> batch;
    qsizetype batchBytes = 0;
    QList<QByteArray> unreadable;
    const FolderScanner::Result result = FolderScanner::scan(
        request.folder, now,
        [&](const FolderScanner::Found& file)
        {
            gate_.waitWhilePaused();
            ScanEntry entry;
            entry.relPath = Relative::to(request.mountPoint, file.path);
            entry.size = file.size;
            entry.mtimeNs = file.mtimeNs;
            entry.settling = file.settling;
            const auto match = known.constFind(entry.relPath);
            const bool unchanged =
                match != known.cend() && match->size == file.size && match->mtimeNs == file.mtimeNs;
            if (!entry.settling && !unchanged)
            {
                const UniqueFd fd = SourceFile::openForReading(file.path);
                entry.hash =
                    fd.isValid() ? FileIdentifier::hash(fd.get(), file.size) : QByteArray();
                if (entry.hash.isEmpty())
                {
                    unreadable.append(QByteArray::fromStdString(file.path.native()));
                    return;
                }
            }
            batchBytes += WorkerProtocol::sizeOf(entry);
            batch.push_back(std::move(entry));
            // Found on 2026-12-24: only the number was limited. With long paths the message was
            // too large and was dropped, and the app took its files for deleted.
            if (batch.size() >= kBatch || batchBytes >= WorkerProtocol::kMostListBytes)
            {
                emit found(request.job, request.volumeId, batch);
                batch.clear();
                batchBytes = 0;
            }
        },
        &cancel_);
    if (!batch.empty())
    {
        emit found(request.job, request.volumeId, batch);
    }
    for (const auto& path : result.unreadable)
    {
        unreadable.append(QByteArray::fromStdString(path.native()));
    }
    emit finished(request.job, request.volumeId, prefix, unreadable, result.rootMissing,
                  result.cancelled, result.settling);
}

} // namespace fezbeky
