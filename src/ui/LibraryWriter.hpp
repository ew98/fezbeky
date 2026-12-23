// SPDX-License-Identifier: MIT
#pragma once

#include "db/LibraryStore.hpp"
#include "library/DuplicateChecker.hpp"
#include "library/VolumeResolver.hpp"

#include <QHash>
#include <QObject>
#include <QStringList>

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace fezbeky
{

struct ScanPlan
{
    std::int64_t job = 0; // also the scan id in library.db
    std::int64_t volumeId = 0;
    std::filesystem::path mountPoint;
    std::filesystem::path folder;
};

struct TileData
{
    std::int64_t id = 0;
    QString title;
    QString folder;             // for display and grouping
    std::filesystem::path path; // empty unless state is Present
    LocationState state = LocationState::Present;
    std::int64_t durationMs = 0;
    int width = 0;
    int height = 0;
    bool hasPoster = false;
    std::int64_t addedAt = 0;
    std::int64_t positionMs = 0;
    QList<std::int64_t> labelIds;
};

struct LabelData
{
    std::int64_t id = 0;
    LabelRecord::Kind kind = LabelRecord::Kind::Tag;
    QString name;
    int count = 0;
};

struct LibrarySnapshot
{
    // Changes when the library is replaced by a restore, after which a video number can mean
    // another video, so the window mustn't reuse posters it loaded before.
    int generation = 0;
    std::vector<TileData> videos;
    std::vector<LabelData> labels;
};

// Owns library.db and runs on the UI process's library thread, so the window never waits for
// the disk. Every method is called through a queued connection and answers with a signal.
class LibraryWriter : public QObject
{
    Q_OBJECT

public:
    struct Paths
    {
        std::filesystem::path libraryDb;
        std::filesystem::path derivedDb;
        std::filesystem::path thumbnails;
    };

    LibraryWriter(Paths paths, std::shared_ptr<BlockIdentity> identity);
    ~LibraryWriter() override;

    void open();
    // Brings the roots in line with the user's folder list and plans a scan of each reachable one.
    void sync(const QStringList& folders);
    // Points the root at from at another folder, keeping its videos as they are; the sync that
    // follows the change of the folder list scans it. to must be an existing folder.
    void changeRoot(const QString& from, const QString& to);
    // Whether any of the folders came or went since the last sync: the watcher doesn't see a
    // watched folder itself being renamed. Only stats them. Answers with presenceChecked.
    void checkPresence(const QStringList& folders);
    // Plans a scan of one changed folder inside a root.
    void planFolder(const QByteArray& folder);
    void apply(std::int64_t job, std::int64_t volumeId,
               const std::vector<fezbeky::ScanEntry>& entries);
    void finish(std::int64_t job, std::int64_t volumeId, const QByteArray& prefix, bool rootMissing,
                bool cancelled);
    void dropMissing();
    void forgetRemoved(const QList<std::int64_t>& videoIds);
    void setLabel(const QList<std::int64_t>& videoIds, std::int64_t labelId, bool on);
    void createLabel(int kind, const QString& name, const QList<std::int64_t>& videoIds);
    void addLabelsOf(std::int64_t fromVideo, std::int64_t toVideo);
    void renameLabel(std::int64_t labelId, const QString& name);
    void deleteLabel(std::int64_t labelId);
    void savePosition(std::int64_t videoId, std::int64_t positionMs);
    void snapshot();
    // Every video's files that can be reached now, for finding duplicates. Answers with
    // copiesFound, also when there are none.
    void findCopies();
    // Replaces the library with a backup, then opens it again. The indexer must be stopped first.
    void restore(const QString& backup, const QString& settingsFile);

signals:
    void restored(bool ok, const QString& message);
    void opened(bool ok, const QString& error);
    void planned(const std::vector<fezbeky::ScanPlan>& plans,
                 const QHash<std::int64_t, QByteArray>& mounts, const QStringList& unreachable,
                 const QStringList& notFound, bool fullSync);
    void scanSaved(std::int64_t job, const QHash<std::int64_t, QByteArray>& mounts);
    void snapshotReady(const std::shared_ptr<const fezbeky::LibrarySnapshot>& snapshot);
    void copiesFound(const std::vector<fezbeky::DuplicateChecker::Group>& groups);
    void presenceChecked(bool changed);
    void failed(const QString& error);

private:
    // Does work on the library, if it is open; a database error is reported with failed.
    void withStore(const std::function<void(LibraryStore&)>& work);
    ScanPlan plan(std::int64_t volumeId, const std::filesystem::path& mount,
                  const std::filesystem::path& folder);
    QHash<std::int64_t, QByteArray> mounts();
    static QStringList presentOf(const QStringList& folders);
    // Whether a location is in a folder the last sync found missing from a connected drive.
    bool notFound(std::int64_t volumeId, const QByteArray& relPath) const;

    Paths paths_;
    std::shared_ptr<BlockIdentity> identity_;
    std::unique_ptr<LibraryStore> store_;
    std::unique_ptr<VolumeResolver> resolver_;
    // Where each root is reachable now: folder -> (volume, mount point)
    std::vector<ScanPlan> reachable_;
    std::vector<RootRecord> notFound_; // folders missing from a connected drive
    QStringList present_;              // the folders that were there at the last sync
    int generation_ = 0;               // counts restores
};

} // namespace fezbeky
