// SPDX-License-Identifier: MIT
#include "catalog/LibraryWriter.hpp"

#include "core/NaturalOrder.hpp"
#include "db/DerivedStore.hpp"
#include "db/UserDataBackup.hpp"
#include "library/SourceFile.hpp"

#include <QDateTime>
#include <QElapsedTimer>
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
    notFound_.clear();
    ++generation_;
    bool ok = false;
    QString message;
    QElapsedTimer sinceStart;
    sinceStart.start();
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
            message +=
                QLatin1Char(' ') +
                tr("Not found on this computer: %1. If a folder is on a USB drive, connect "
                   "it. Otherwise use Change… in Settings to give the folder where the videos "
                   "are now: they get their tags back when they are found.")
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
    // Without the message, which names folders.
    qInfo("Restore: %s after %.1f s", ok ? "done" : "failed",
          static_cast<double>(sinceStart.elapsed()) / 1000.0);
    emit restored(ok, message);
    open();
}

void LibraryWriter::withStore(const std::function<void(LibraryStore&)>& work)
{
    if (!store_)
    {
        return;
    }
    try
    {
        work(*store_);
    }
    catch (const DatabaseError& error)
    {
        emit failed(QString::fromUtf8(error.what()));
    }
}

ScanPlan LibraryWriter::plan(std::int64_t volumeId, const std::filesystem::path& mount,
                             const std::filesystem::path& folder)
{
    return ScanPlan{store_->beginScan(), volumeId, mount, folder};
}

bool LibraryWriter::notFound(std::int64_t volumeId, const QByteArray& relPath) const
{
    return std::any_of(notFound_.begin(), notFound_.end(),
                       [&](const RootRecord& root)
                       {
                           return root.volumeId == volumeId &&
                                  (root.relPath.isEmpty() ||
                                   relPath.startsWith(root.relPath + '/'));
                       });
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
    present_ = presentOf(folders);
    if (!store_)
    {
        emit planned({}, {}, {}, {}, true); // whoever waits for the scans doesn't wait forever
        return;
    }
    try
    {
        resolver_->refresh();
        std::vector<ScanPlan> plans;
        QStringList unreachable;
        QStringList notFound;
        notFound_.clear();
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
                // The drive is here but the folder isn't: renamed or moved, most likely. Its
                // videos wait, like those of an unplugged drive, until the folder is back, changed
                // or removed.
                store_->markOffline(existing->volumeId, existing->relPath);
                notFound.append(Names::decode(bytes));
                notFound_.push_back(*existing);
            }
        }
        if (plans.empty())
        {
            store_->dropMissing(); // no scan follows that could find them elsewhere
        }
        reachable_ = plans;
        emit planned(plans, mounts(), unreachable, notFound, true);
        snapshot();
    }
    catch (const DatabaseError& error)
    {
        emit failed(QString::fromUtf8(error.what()));
        // Found on 2026-12-25: without an answer, a search for duplicates waited forever.
        emit syncFailed();
    }
}

QStringList LibraryWriter::presentOf(const QStringList& folders)
{
    QStringList present;
    for (const QString& folder : folders)
    {
        const auto stat = SourceFile::stat(Names::path(folder));
        if (stat && stat->directory)
        {
            present.append(folder);
        }
    }
    return present;
}

void LibraryWriter::checkPresence(const QStringList& folders)
{
    emit presenceChecked(presentOf(folders) != present_);
}

void LibraryWriter::changeRoot(const QString& from, const QString& to)
{
    if (!store_)
    {
        return;
    }
    try
    {
        const QByteArray oldPath = QFile::encodeName(from);
        const QByteArray newPath = QFile::encodeName(to);
        const std::vector<RootRecord> roots = store_->roots();
        const auto old = std::find_if(roots.begin(), roots.end(),
                                      [&oldPath](const RootRecord& root)
                                      {
                                          return root.path == oldPath;
                                      });
        if (old == roots.end())
        {
            return; // never scanned: the folder list alone changes
        }
        resolver_->refresh();
        const auto resolved = resolver_->resolve(Names::path(to));
        if (!resolved)
        {
            return; // the sync that follows reports it
        }
        const std::int64_t volume = store_->volumeId(resolved->volume.key, resolved->volume.label);
        store_->moveRoot(old->id, newPath, volume, resolved->relPath);
        reachable_.clear(); // until the sync that follows
        notFound_.clear();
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
            withStore(
                [&](LibraryStore&)
                {
                    emit planned({plan(root.volumeId, root.mountPoint, target)}, mounts(), {}, {},
                                 false);
                });
            return;
        }
    }
}

void LibraryWriter::apply(std::int64_t job, std::int64_t volumeId,
                          const std::vector<ScanEntry>& entries)
{
    withStore(
        [&](LibraryStore& store)
        {
            store.applyScan(volumeId, job, entries);
        });
}

void LibraryWriter::finish(std::int64_t job, std::int64_t volumeId, const QByteArray& prefix,
                           bool rootMissing, bool cancelled)
{
    // Sent in every case, after everything the scan found is saved, so the indexer is only asked
    // to look once the new videos are in the library.
    if (!rootMissing && !cancelled)
    {
        withStore(
            [&](LibraryStore& store)
            {
                store.finishScan(volumeId, prefix, job);
            });
    }
    QHash<std::int64_t, QByteArray> mounted;
    withStore(
        [&](LibraryStore&)
        {
            mounted = mounts();
        });
    emit scanSaved(job, mounted);
}

void LibraryWriter::dropMissing()
{
    withStore(
        [&](LibraryStore& store)
        {
            store.dropMissing();
        });
}

void LibraryWriter::forgetRemoved(const QList<std::int64_t>& videoIds)
{
    withStore(
        [&](LibraryStore& store)
        {
            const QHash<std::int64_t, QByteArray> mountOf = mounts();
            store.forgetRemoved(
                videoIds,
                [&mountOf](std::int64_t volumeId, const QByteArray& relPath)
                {
                    return mountOf.contains(volumeId) &&
                           SourceFile::isGone(
                               std::filesystem::path(mountOf.value(volumeId).toStdString()) /
                               relPath.toStdString());
                });
            snapshot();
        });
}

void LibraryWriter::setLabel(const QList<std::int64_t>& videoIds, std::int64_t labelId, bool on)
{
    withStore(
        [&](LibraryStore& store)
        {
            store.setLabel(videoIds, labelId, on);
            snapshot();
        });
}

void LibraryWriter::createLabel(int kind, const QString& name, const QList<std::int64_t>& videoIds)
{
    withStore(
        [&](LibraryStore& store)
        {
            const std::int64_t id = store.createLabel(static_cast<LabelKind>(kind), name);
            if (!videoIds.isEmpty())
            {
                store.setLabel(videoIds, id, true);
            }
            snapshot();
        });
}

void LibraryWriter::addLabelsOf(std::int64_t fromVideo, std::int64_t toVideo)
{
    withStore(
        [&](LibraryStore& store)
        {
            store.addLabelsOf(fromVideo, toVideo);
            snapshot();
        });
}

void LibraryWriter::renameLabel(std::int64_t labelId, const QString& name)
{
    withStore(
        [&](LibraryStore& store)
        {
            store.renameLabel(labelId, name);
            snapshot();
        });
}

void LibraryWriter::deleteLabel(std::int64_t labelId)
{
    withStore(
        [&](LibraryStore& store)
        {
            store.deleteLabel(labelId);
            snapshot();
        });
}

void LibraryWriter::savePosition(std::int64_t videoId, std::int64_t positionMs)
{
    withStore(
        [&](LibraryStore& store)
        {
            store.savePosition(videoId, positionMs);
            snapshot();
        });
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
        QHash<std::int64_t, VideoProperties> info;
        try
        {
            info = DerivedStore(paths_.derivedDb, DerivedStore::Mode::Reader).videoProperties();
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
            if (video.state == LocationState::Offline && mountOf.contains(video.volumeId))
            {
                // Until its folder is scanned, after the drive came back.
                if (notFound(video.volumeId, video.relPath))
                {
                    tile.state = LocationState::NotFound;
                }
            }
            else if (mountOf.contains(video.volumeId))
            {
                tile.path = mountOf.value(video.volumeId) / rel;
            }
            else if (video.state == LocationState::Present)
            {
                tile.state = LocationState::Offline;
            }
            const VideoProperties properties = info.value(video.id);
            tile.durationMs = properties.durationMs;
            tile.width = properties.width;
            tile.height = properties.height;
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
