// SPDX-License-Identifier: MIT
#include "ui/LibraryWriter.h"

#include "core/NaturalOrder.h"
#include "db/DerivedStore.h"
#include "db/UserDataBackup.h"
#include "library/SourceFile.h"

#include <QDateTime>
#include <QFile>

#include <algorithm>

namespace fezbeky
{

namespace
{

class Names
{
public:
    static QString decode(const QByteArray& bytes)
    {
        return QFile::decodeName(bytes);
    }

    static std::filesystem::path path(const QString& text)
    {
        return std::filesystem::path(QFile::encodeName(text).toStdString());
    }

    static bool inside(const std::filesystem::path& folder, const std::filesystem::path& path)
    {
        const auto relative = path.lexically_relative(folder);
        return !relative.empty() && *relative.begin() != "..";
    }
};

} // namespace

LibraryWriter::LibraryWriter(Paths paths, std::shared_ptr<BlockIdentity> identity)
    : paths_(std::move(paths)), identity_(std::move(identity))
{
}

LibraryWriter::~LibraryWriter() = default;

void LibraryWriter::open()
{
    try
    {
        store_ = std::make_unique<LibraryStore>(paths_.libraryDb);
        resolver_ = std::make_unique<VolumeResolver>(identity_);
        emit opened(true, {});
    }
    catch (const DatabaseError& error)
    {
        emit opened(false, QString::fromUtf8(error.what()));
    }
}

void LibraryWriter::restore(const QString& backup, const QString& settingsFile)
{
    store_.reset(); // closes library.db, so it can be replaced
    reachable_.clear();
    ++generation_;
    bool ok = false;
    QString message;
    try
    {
        const UserDataBackup::RestoreResult result =
            UserDataBackup({paths_.libraryDb, paths_.derivedDb, paths_.thumbnails,
                            QFile::encodeName(settingsFile).toStdString()})
                .restore(QFile::encodeName(backup).toStdString(), {});
        ok = true;
        const QString count =
            result.summary.videos == 1 ? tr("1 video") : tr("%1 videos").arg(result.summary.videos);
        message = tr("Restored %1 from the backup made %2.")
                      .arg(count)
                      .arg(QDateTime::fromString(result.summary.created, Qt::ISODate)
                               .toString(QStringLiteral("d MMM yyyy, HH:mm")));
        if (!result.missingFolders.isEmpty())
        {
            message += QLatin1Char(' ') +
                       tr("Not found on this computer: %1. If a folder is on a USB drive, connect "
                          "it. Otherwise remove it and add the folder where the videos are now: "
                          "they get their tags back when they are found.")
                           .arg(result.missingFolders.join(QStringLiteral(", ")));
        }
    }
    catch (const BackupError& error)
    {
        message = tr("Nothing was changed. %1").arg(QString::fromUtf8(error.what()));
    }
    catch (const std::exception& error)
    {
        message = tr("The restore failed: %1").arg(QString::fromLocal8Bit(error.what()));
    }
    emit restored(ok, message);
    open();
}

ScanPlan LibraryWriter::plan(std::int64_t volumeId, const std::filesystem::path& mount,
                             const std::filesystem::path& folder)
{
    return ScanPlan{store_->beginScan(), volumeId, mount, folder};
}

QHash<std::int64_t, QByteArray> LibraryWriter::mounts()
{
    QHash<std::int64_t, QByteArray> result;
    for (const VolumeRecord& volume : store_->volumes())
    {
        if (const auto mount = resolver_->mountPointOf(volume.key))
        {
            result.insert(volume.id, QByteArray::fromStdString(mount->native()));
        }
    }
    return result;
}

void LibraryWriter::sync(const QStringList& folders)
{
    if (!store_)
    {
        return;
    }
    try
    {
        resolver_->refresh();
        std::vector<ScanPlan> plans;
        QStringList unreachable;
        std::vector<QByteArray> wanted;
        for (const QString& text : folders)
        {
            wanted.push_back(QFile::encodeName(text));
        }
        for (const RootRecord& root : store_->roots())
        {
            if (std::find(wanted.begin(), wanted.end(), root.path) == wanted.end())
            {
                store_->removeRoot(root.id);
            }
        }
        const std::vector<RootRecord> known = store_->roots();
        for (const QByteArray& bytes : wanted)
        {
            const std::filesystem::path folder(bytes.toStdString());
            const auto existing = std::find_if(known.begin(), known.end(),
                                               [&bytes](const RootRecord& root)
                                               {
                                                   return root.path == bytes;
                                               });
            const auto stat = SourceFile::stat(folder);
            if (stat && stat->directory)
            {
                const auto resolved = resolver_->resolve(folder);
                if (!resolved)
                {
                    unreachable.append(Names::decode(bytes));
                    continue;
                }
                const std::int64_t volume =
                    store_->volumeId(resolved->volume.key, resolved->volume.label);
                store_->addRoot(bytes, volume, resolved->relPath);
                plans.push_back(plan(volume, resolved->volume.mountPoint, folder));
                continue;
            }
            // Not there: a drive that is unplugged, or mounted somewhere else this time.
            if (existing == known.end())
            {
                unreachable.append(Names::decode(bytes));
                continue;
            }
            const auto mount = resolver_->mountPointOf(store_->volumeKey(existing->volumeId));
            if (!mount)
            {
                store_->markOffline(existing->volumeId, existing->relPath);
                unreachable.append(Names::decode(bytes));
                continue;
            }
            const std::filesystem::path moved = *mount / existing->relPath.toStdString();
            const auto movedStat = SourceFile::stat(moved);
            if (movedStat && movedStat->directory)
            {
                plans.push_back(plan(existing->volumeId, *mount, moved));
            }
            else
            {
                // The drive is here but the folder is gone, so its videos are too.
                store_->finishScan(existing->volumeId, existing->relPath, store_->beginScan());
                unreachable.append(Names::decode(bytes));
            }
        }
        if (plans.empty())
        {
            store_->dropMissing(); // no scan follows that could find them elsewhere
        }
        reachable_ = plans;
        emit planned(plans, mounts(), unreachable, true);
        snapshot();
    }
    catch (const DatabaseError& error)
    {
        emit failed(QString::fromUtf8(error.what()));
    }
}

void LibraryWriter::planFolder(const QByteArray& bytes)
{
    if (!store_)
    {
        return;
    }
    const std::filesystem::path folder(bytes.toStdString());
    for (const ScanPlan& root : reachable_)
    {
        if (folder == root.folder || Names::inside(root.folder, folder))
        {
            // A deleted folder is scanned from its nearest existing parent.
            std::filesystem::path target = folder;
            while (target != root.folder && target.has_relative_path() && !SourceFile::stat(target))
            {
                target = target.parent_path();
            }
            emit planned({plan(root.volumeId, root.mountPoint, target)}, mounts(), {}, false);
            return;
        }
    }
}

void LibraryWriter::apply(std::int64_t job, std::int64_t volumeId,
                          const std::vector<ScanEntry>& entries)
{
    try
    {
        store_->applyScan(volumeId, job, entries);
    }
    catch (const DatabaseError& error)
    {
        emit failed(QString::fromUtf8(error.what()));
    }
}

void LibraryWriter::finish(std::int64_t job, std::int64_t volumeId, const QByteArray& prefix,
                           bool rootMissing, bool cancelled)
{
    // Sent in every case, after everything the scan found is saved, so the indexer is only asked
    // to look once the new videos are in the library.
    if (!rootMissing && !cancelled)
    {
        try
        {
            store_->finishScan(volumeId, prefix, job);
        }
        catch (const DatabaseError& error)
        {
            emit failed(QString::fromUtf8(error.what()));
        }
    }
    emit scanSaved(job, mounts());
}

void LibraryWriter::dropMissing()
{
    if (!store_)
    {
        return;
    }
    try
    {
        store_->dropMissing();
    }
    catch (const DatabaseError& error)
    {
        emit failed(QString::fromUtf8(error.what()));
    }
}

void LibraryWriter::forgetRemoved(const QList<std::int64_t>& videoIds)
{
    if (!store_)
    {
        return;
    }
    try
    {
        const QHash<std::int64_t, QByteArray> mountOf = mounts();
        store_->forgetRemoved(
            videoIds,
            [&mountOf](std::int64_t volumeId, const QByteArray& relPath)
            {
                return mountOf.contains(volumeId) &&
                       SourceFile::isGone(
                           std::filesystem::path(mountOf.value(volumeId).toStdString()) /
                           relPath.toStdString());
            });
        snapshot();
    }
    catch (const DatabaseError& error)
    {
        emit failed(QString::fromUtf8(error.what()));
    }
}

void LibraryWriter::setLabel(const QList<std::int64_t>& videoIds, std::int64_t labelId, bool on)
{
    try
    {
        store_->setLabel(videoIds, labelId, on);
        snapshot();
    }
    catch (const DatabaseError& error)
    {
        emit failed(QString::fromUtf8(error.what()));
    }
}

void LibraryWriter::createLabel(int kind, const QString& name, const QList<std::int64_t>& videoIds)
{
    try
    {
        const std::int64_t id = store_->createLabel(static_cast<LabelRecord::Kind>(kind), name);
        if (!videoIds.isEmpty())
        {
            store_->setLabel(videoIds, id, true);
        }
        snapshot();
    }
    catch (const DatabaseError& error)
    {
        emit failed(QString::fromUtf8(error.what()));
    }
}

void LibraryWriter::addLabelsOf(std::int64_t fromVideo, std::int64_t toVideo)
{
    try
    {
        store_->addLabelsOf(fromVideo, toVideo);
        snapshot();
    }
    catch (const DatabaseError& error)
    {
        emit failed(QString::fromUtf8(error.what()));
    }
}

void LibraryWriter::renameLabel(std::int64_t labelId, const QString& name)
{
    try
    {
        store_->renameLabel(labelId, name);
        snapshot();
    }
    catch (const DatabaseError& error)
    {
        emit failed(QString::fromUtf8(error.what()));
    }
}

void LibraryWriter::deleteLabel(std::int64_t labelId)
{
    try
    {
        store_->deleteLabel(labelId);
        snapshot();
    }
    catch (const DatabaseError& error)
    {
        emit failed(QString::fromUtf8(error.what()));
    }
}

void LibraryWriter::savePosition(std::int64_t videoId, std::int64_t positionMs)
{
    try
    {
        store_->savePosition(videoId, positionMs);
        snapshot();
    }
    catch (const DatabaseError& error)
    {
        emit failed(QString::fromUtf8(error.what()));
    }
}

void LibraryWriter::snapshot()
{
    if (!store_)
    {
        return;
    }
    try
    {
        auto result = std::make_shared<LibrarySnapshot>();
        result->generation = generation_;
        QHash<std::int64_t, std::filesystem::path> mountOf;
        QHash<std::int64_t, QString> volumeLabel;
        for (const VolumeRecord& volume : store_->volumes())
        {
            volumeLabel.insert(volume.id, volume.label);
            if (const auto mount = resolver_->mountPointOf(volume.key))
            {
                mountOf.insert(volume.id, *mount);
            }
        }
        QHash<std::int64_t, MediaInfo> info;
        try
        {
            info = DerivedStore(paths_.derivedDb, DerivedStore::Mode::Reader).mediaInfo();
        }
        catch (const DatabaseError&)
        {
            // Being rebuilt; durations come back on the next refresh.
        }
        const auto labels = store_->videoLabels();
        for (const VideoRecord& video : store_->videos())
        {
            TileData tile;
            tile.id = video.id;
            const std::filesystem::path rel(video.relPath.toStdString());
            tile.title = Names::decode(QByteArray::fromStdString(rel.stem().native()));
            const QString parent =
                Names::decode(QByteArray::fromStdString(rel.parent_path().native()));
            tile.folder =
                volumeLabel.value(video.volumeId) + (parent.isEmpty() ? QString() : u'/' + parent);
            tile.state = video.state;
            if (mountOf.contains(video.volumeId))
            {
                tile.path = mountOf.value(video.volumeId) / rel;
            }
            else if (video.state == LocationState::Present)
            {
                tile.state = LocationState::Offline;
            }
            const MediaInfo media = info.value(video.id);
            tile.durationMs = media.durationMs;
            tile.width = media.width;
            tile.height = media.height;
            tile.hasPoster =
                SourceFile::stat(paths_.thumbnails / (std::to_string(video.id) + ".webp"))
                    .has_value();
            tile.addedAt = video.addedAt;
            tile.positionMs = video.positionMs;
            tile.labelIds = labels.value(video.id);
            result->videos.push_back(std::move(tile));
        }
        for (const LabelRecord& label : store_->labels())
        {
            result->labels.push_back(LabelData{label.id, label.kind, label.name, label.count});
        }
        std::stable_sort(result->labels.begin(), result->labels.end(),
                         [](const LabelData& a, const LabelData& b)
                         {
                             return a.kind != b.kind ? a.kind < b.kind
                                                     : NaturalOrder::less(a.name, b.name);
                         });
        emit snapshotReady(result);
    }
    catch (const DatabaseError& error)
    {
        emit failed(QString::fromUtf8(error.what()));
    }
}

void LibraryWriter::findCopies()
{
    std::vector<DuplicateChecker::Group> groups;
    if (store_)
    {
        try
        {
            const QHash<std::int64_t, QByteArray> mountOf = mounts();
            for (const CopyRecord& copy : store_->copies())
            {
                if (!mountOf.contains(copy.volumeId))
                {
                    continue;
                }
                if (groups.empty() || groups.back().videoId != copy.videoId)
                {
                    groups.push_back(DuplicateChecker::Group{copy.videoId, {}});
                }
                DuplicateChecker::Copy file;
                file.path = std::filesystem::path(mountOf.value(copy.volumeId).toStdString()) /
                            copy.relPath.toStdString();
                groups.back().copies.push_back(std::move(file));
            }
        }
        catch (const DatabaseError& error)
        {
            emit failed(QString::fromUtf8(error.what()));
        }
    }
    emit copiesFound(groups);
}

} // namespace fezbeky
