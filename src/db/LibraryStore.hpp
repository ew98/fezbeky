// SPDX-License-Identifier: MIT
#pragma once

#include "db/Database.hpp"

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QString>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <vector>

namespace fezbeky
{

// One file found by a scan. An empty hash means its size and modification time match what the
// library already knows, so it was not read again. A settling file changed seconds ago and may
// still be written; it keeps its old identity until a later scan.
struct ScanEntry
{
    QByteArray relPath;
    std::int64_t size = 0;
    std::int64_t mtimeNs = 0;
    QByteArray hash;
    bool settling = false;
};

enum class LocationState
{
    Present,
    Offline, // its drive is not mounted
    NotFound // its drive is here, but its video folder isn't: renamed or moved, or not yet
};

struct VideoRecord
{
    std::int64_t id = 0;
    std::int64_t size = 0;
    std::int64_t addedAt = 0;
    std::int64_t volumeId = 0;
    QByteArray relPath; // of the best location: present first
    LocationState state = LocationState::Present;
    int locationCount = 0;
    std::int64_t positionMs = 0; // where the user stopped, 0 if not started or finished
};

struct CopyRecord
{
    std::int64_t videoId = 0;
    std::int64_t volumeId = 0;
    QByteArray relPath;
};

struct LabelRecord
{
    enum class Kind
    {
        Tag,
        Category
    };

    std::int64_t id = 0;
    Kind kind = Kind::Tag;
    QString name;
    QString color;
    int count = 0;
};

struct VolumeRecord
{
    std::int64_t id = 0;
    QString key;
    QString label;
};

struct RootRecord
{
    std::int64_t id = 0;
    QByteArray path; // as the user chose it
    std::int64_t volumeId = 0;
    QByteArray relPath; // from the volume's mount point
};

// User data in library.db. Only the UI's library thread writes it.
class LibraryStore
{
public:
    static constexpr int kSchemaVersion = 1;

    // Creates or migrates the database. Throws DatabaseError, including for a database made by a
    // newer version of the app, which is never changed.
    explicit LibraryStore(const std::filesystem::path& file);

    Database& database();

    std::int64_t volumeId(const QString& key, const QString& label);
    QString volumeKey(std::int64_t volumeId);
    std::vector<VolumeRecord> volumes();
    RootRecord addRoot(const QByteArray& path, std::int64_t volumeId, const QByteArray& relPath);
    // Forgets the root's locations, unless another root covers them. Videos with user data are
    // kept without a location, so their tags return if the folder is added again.
    void removeRoot(std::int64_t rootId);
    std::vector<RootRecord> roots();
    // Points a root at another folder, as when it was renamed or moved, and its locations with
    // it, so that its videos keep their numbers and what was made for them. The next scan of
    // the new folder recognises a file by its name, size and time, or else by its content.
    // A location already known at the new place wins over the one moved there.
    void moveRoot(std::int64_t rootId, const QByteArray& path, std::int64_t volumeId,
                  const QByteArray& relPath);

    std::int64_t beginScan();
    void applyScan(std::int64_t volumeId, std::int64_t scanId,
                   const std::vector<ScanEntry>& entries);
    // Takes locations under relPrefix that the scan did not see out of the library. They are only
    // forgotten by dropMissing, because another scan may still find the file in its new place.
    void finishScan(std::int64_t volumeId, const QByteArray& relPrefix, std::int64_t scanId);
    void markOffline(std::int64_t volumeId, const QByteArray& relPrefix);
    // For when no scan is running any more: forgets files that are gone, and videos left without
    // one. What the user added to a video is kept, and returns if the same content is found again.
    void dropMissing();
    // The same without a scan, for videos whose files the user had removed: those that isGone
    // confirms.
    void forgetRemoved(
        const QList<std::int64_t>& videoIds,
        const std::function<bool(std::int64_t volumeId, const QByteArray& relPath)>& isGone);

    std::vector<VideoRecord> videos();
    // Every present location, grouped by video.
    std::vector<CopyRecord> copies();
    std::vector<LabelRecord> labels();
    // video id -> label ids, confirmed only
    QHash<std::int64_t, QList<std::int64_t>> videoLabels();

    // Returns the existing label if one of that kind already has this name, ignoring case.
    std::int64_t createLabel(LabelRecord::Kind kind, const QString& name);
    void renameLabel(std::int64_t labelId, const QString& name);
    void deleteLabel(std::int64_t labelId);
    void setLabel(const QList<std::int64_t>& videoIds, std::int64_t labelId, bool on);
    // Gives one video the tags and categories of another as well.
    void addLabelsOf(std::int64_t fromVideo, std::int64_t toVideo);
    void savePosition(std::int64_t videoId, std::int64_t positionMs);

private:
    void migrate();
    void removeOrphans();
    // to: the new folder from the mount point, ending in '/', or empty for the drive itself.
    void moveLocations(const RootRecord& old, std::int64_t volumeId, const QByteArray& to);
    // For a root changed to a folder inside it: forgets what is outside, unless another root
    // holds it.
    void forgetOutside(const RootRecord& old, const QByteArray& to);

    Database db_;
    std::int64_t lastScan_ = 0;
    // Numbers of removed videos aren't given out again while the app runs: the window may still
    // have their thumbnails.
    std::int64_t lastVideo_ = 0;
};

} // namespace fezbeky
