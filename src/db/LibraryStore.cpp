// SPDX-License-Identifier: MIT
#include "db/LibraryStore.hpp"

#include <QDateTime>

#include <string>

namespace fezbeky
{

namespace
{

const char* const kSchemaV1 = R"sql(
CREATE TABLE volume (
    id INTEGER PRIMARY KEY,
    key TEXT NOT NULL UNIQUE,
    label TEXT NOT NULL DEFAULT '',
    last_seen INTEGER
);
CREATE TABLE root_folder (
    id INTEGER PRIMARY KEY,
    path BLOB NOT NULL UNIQUE,
    volume_id INTEGER NOT NULL REFERENCES volume(id),
    rel_path BLOB NOT NULL
);
CREATE TABLE video (
    id INTEGER PRIMARY KEY,
    size INTEGER NOT NULL,
    hash BLOB NOT NULL,
    added_at INTEGER NOT NULL,
    UNIQUE (size, hash)
);
CREATE TABLE location (
    id INTEGER PRIMARY KEY,
    video_id INTEGER NOT NULL REFERENCES video(id) ON DELETE CASCADE,
    volume_id INTEGER NOT NULL REFERENCES volume(id),
    rel_path BLOB NOT NULL,
    size INTEGER NOT NULL,
    mtime_ns INTEGER NOT NULL,
    state TEXT NOT NULL DEFAULT 'present' CHECK (state IN ('present', 'offline', 'missing')),
    seen_scan INTEGER NOT NULL DEFAULT 0,
    UNIQUE (volume_id, rel_path)
);
CREATE INDEX location_video ON location(video_id);
CREATE TABLE label (
    id INTEGER PRIMARY KEY,
    kind TEXT NOT NULL CHECK (kind IN ('tag', 'category')),
    name TEXT NOT NULL,
    name_folded TEXT NOT NULL,
    description TEXT NOT NULL DEFAULT '',
    color TEXT NOT NULL DEFAULT '',
    position INTEGER NOT NULL DEFAULT 0,
    pinned INTEGER NOT NULL DEFAULT 0,
    UNIQUE (kind, name_folded)
);
CREATE TABLE video_label (
    video_id INTEGER NOT NULL REFERENCES video(id) ON DELETE CASCADE,
    label_id INTEGER NOT NULL REFERENCES label(id) ON DELETE CASCADE,
    decision TEXT NOT NULL DEFAULT 'confirmed' CHECK (decision IN ('confirmed', 'rejected')),
    PRIMARY KEY (video_id, label_id)
);
CREATE INDEX video_label_label ON video_label(label_id);
CREATE TABLE playback (
    video_id INTEGER PRIMARY KEY REFERENCES video(id) ON DELETE CASCADE,
    position_ms INTEGER NOT NULL,
    last_played INTEGER NOT NULL
);
CREATE TABLE poster_choice (
    video_id INTEGER PRIMARY KEY REFERENCES video(id) ON DELETE CASCADE,
    time_ms INTEGER NOT NULL
);
CREATE TABLE smart_collection (
    id INTEGER PRIMARY KEY,
    name TEXT NOT NULL,
    query TEXT NOT NULL
);
)sql";

// Locations under a folder: rel_path starts with "prefix/", or any path for the volume root.
const char* const kUnderPrefix = "(?2 = 0 OR substr(rel_path, 1, ?2) = ?3)";

class Prefix
{
public:
    explicit Prefix(const QByteArray& relPrefix)
        : withSlash_(relPrefix.isEmpty() ? QByteArray() : relPrefix + '/')
    {
    }

    void bind(Statement& statement) const
    {
        statement.bind(2, static_cast<std::int64_t>(withSlash_.size()));
        statement.bindBlob(3, withSlash_);
    }

private:
    QByteArray withSlash_;
};

class Now
{
public:
    static std::int64_t seconds()
    {
        return QDateTime::currentSecsSinceEpoch();
    }
};

} // namespace

LibraryStore::LibraryStore(const std::filesystem::path& file) : db_(file, Database::Mode::ReadWrite)
{
    migrate();
    Statement last = db_.prepare("SELECT (SELECT coalesce(max(seen_scan), 0) FROM location), "
                                 "(SELECT coalesce(max(id), 0) FROM video)");
    last.step();
    lastScan_ = last.integer(0);
    lastVideo_ = last.integer(1);
    last.reset();
    // Left by a scan that was cut short, or by versions before 0.2.1, which kept and listed them.
    dropMissing();
}

Database& LibraryStore::database()
{
    return db_;
}

void LibraryStore::migrate()
{
    const int version = db_.userVersion();
    if (version > kSchemaVersion)
    {
        throw DatabaseError("The library was made by a newer version of the app (schema " +
                            std::to_string(version) + ")");
    }
    if (version == kSchemaVersion)
    {
        return;
    }
    // Future steps will back up library.db with VACUUM INTO before changing an existing schema.
    Transaction transaction(db_);
    if (version < 1)
    {
        db_.exec(kSchemaV1);
    }
    db_.setUserVersion(kSchemaVersion);
    transaction.commit();
}

std::int64_t LibraryStore::volumeId(const QString& key, const QString& label)
{
    Statement upsert = db_.prepare(
        "INSERT INTO volume (key, label, last_seen) VALUES (?1, ?2, ?3) "
        "ON CONFLICT (key) DO UPDATE SET label = excluded.label, last_seen = excluded.last_seen "
        "RETURNING id");
    upsert.bind(1, key).bind(2, label).bind(3, Now::seconds());
    upsert.step();
    return upsert.integer(0);
}

QString LibraryStore::volumeKey(std::int64_t volumeId)
{
    Statement query = db_.prepare("SELECT key FROM volume WHERE id = ?1");
    query.bind(1, volumeId);
    return query.step() ? query.text(0) : QString();
}

std::vector<VolumeRecord> LibraryStore::volumes()
{
    std::vector<VolumeRecord> result;
    Statement query = db_.prepare("SELECT id, key, label FROM volume ORDER BY id");
    while (query.step())
    {
        result.push_back(VolumeRecord{query.integer(0), query.text(1), query.text(2)});
    }
    return result;
}

RootRecord LibraryStore::addRoot(const QByteArray& path, std::int64_t volumeId,
                                 const QByteArray& relPath)
{
    // The same folder path on another disk, as after a restore on a new machine or a different
    // drive mounted in the same place: what was recorded for the old disk is forgotten. Videos
    // with tags or watch positions stay and are found again by their content.
    for (const RootRecord& root : roots())
    {
        if (root.path == path && (root.volumeId != volumeId || root.relPath != relPath))
        {
            removeRoot(root.id);
        }
    }
    Statement upsert =
        db_.prepare("INSERT INTO root_folder (path, volume_id, rel_path) VALUES (?1, ?2, ?3) "
                    "ON CONFLICT (path) DO UPDATE SET volume_id = excluded.volume_id, "
                    "rel_path = excluded.rel_path RETURNING id");
    upsert.bindBlob(1, path).bind(2, volumeId).bindBlob(3, relPath);
    upsert.step();
    return RootRecord{upsert.integer(0), path, volumeId, relPath};
}

std::vector<RootRecord> LibraryStore::roots()
{
    std::vector<RootRecord> result;
    Statement query =
        db_.prepare("SELECT id, path, volume_id, rel_path FROM root_folder ORDER BY id");
    while (query.step())
    {
        result.push_back(
            RootRecord{query.integer(0), query.blob(1), query.integer(2), query.blob(3)});
    }
    return result;
}

void LibraryStore::moveRoot(std::int64_t rootId, const QByteArray& path, std::int64_t volumeId,
                            const QByteArray& relPath)
{
    Transaction transaction(db_);
    RootRecord old;
    for (const RootRecord& root : roots())
    {
        if (root.id == rootId)
        {
            old = root;
        }
    }
    if (old.id == 0)
    {
        return;
    }
    const QByteArray from = old.relPath.isEmpty() ? QByteArray() : old.relPath + '/';
    const QByteArray to = relPath.isEmpty() ? QByteArray() : relPath + '/';
    // Paths are kept from the drive's mount point, so when one folder is inside the other on
    // the same drive, the files both hold are already where they belong.
    const bool overlap = old.volumeId == volumeId && (from.startsWith(to) || to.startsWith(from));
    if (!overlap)
    {
        moveLocations(old, volumeId, to);
    }
    else if (to.size() > from.size())
    {
        forgetOutside(old, to);
    }
    Statement update = db_.prepare(
        "UPDATE root_folder SET path = ?2, volume_id = ?3, rel_path = ?4 WHERE id = ?1");
    update.bind(1, rootId).bindBlob(2, path).bind(3, volumeId).bindBlob(4, relPath).run();
    removeOrphans();
    transaction.commit();
}

void LibraryStore::moveLocations(const RootRecord& old, std::int64_t volumeId, const QByteArray& to)
{
    Statement move =
        db_.prepare((std::string("UPDATE OR IGNORE location SET volume_id = ?4, "
                                 "rel_path = CAST(?5 || substr(rel_path, ?2 + 1) AS BLOB) "
                                 "WHERE volume_id = ?1 AND ") +
                     kUnderPrefix)
                        .c_str());
    move.bind(1, old.volumeId);
    Prefix(old.relPath).bind(move);
    move.bind(4, volumeId).bindBlob(5, to);
    move.run();
    // Those left would have taken the place of one already known there.
    Statement left = db_.prepare(
        (std::string("DELETE FROM location WHERE volume_id = ?1 AND ") + kUnderPrefix).c_str());
    left.bind(1, old.volumeId);
    Prefix(old.relPath).bind(left);
    left.run();
}

void LibraryStore::forgetOutside(const RootRecord& old, const QByteArray& to)
{
    Statement mark = db_.prepare((std::string("UPDATE location SET seen_scan = -1 WHERE "
                                              "volume_id = ?1 AND substr(rel_path, 1, ?4) != ?5 "
                                              "AND ") +
                                  kUnderPrefix)
                                     .c_str());
    mark.bind(1, old.volumeId);
    Prefix(old.relPath).bind(mark);
    mark.bind(4, static_cast<std::int64_t>(to.size())).bindBlob(5, to);
    mark.run();
    for (const RootRecord& other : roots())
    {
        if (other.id != old.id && other.volumeId == old.volumeId)
        {
            Statement keep = db_.prepare((std::string("UPDATE location SET seen_scan = 0 WHERE "
                                                      "seen_scan = -1 AND volume_id = ?1 AND ") +
                                          kUnderPrefix)
                                             .c_str());
            keep.bind(1, other.volumeId);
            Prefix(other.relPath).bind(keep);
            keep.run();
        }
    }
    db_.exec("DELETE FROM location WHERE seen_scan = -1");
}

void LibraryStore::removeRoot(std::int64_t rootId)
{
    Transaction transaction(db_);
    RootRecord removed;
    std::vector<RootRecord> others;
    for (const RootRecord& root : roots())
    {
        if (root.id == rootId)
        {
            removed = root;
        }
        else
        {
            others.push_back(root);
        }
    }
    if (removed.id == 0)
    {
        return;
    }
    Statement mark = db_.prepare(
        (std::string("UPDATE location SET seen_scan = -1 WHERE volume_id = ?1 AND ") + kUnderPrefix)
            .c_str());
    mark.bind(1, removed.volumeId);
    Prefix(removed.relPath).bind(mark);
    mark.run();
    for (const RootRecord& other : others)
    {
        if (other.volumeId == removed.volumeId)
        {
            Statement keep = db_.prepare((std::string("UPDATE location SET seen_scan = 0 WHERE "
                                                      "seen_scan = -1 AND volume_id = ?1 AND ") +
                                          kUnderPrefix)
                                             .c_str());
            keep.bind(1, other.volumeId);
            Prefix(other.relPath).bind(keep);
            keep.run();
        }
    }
    db_.exec("DELETE FROM location WHERE seen_scan = -1");
    Statement drop = db_.prepare("DELETE FROM root_folder WHERE id = ?1");
    drop.bind(1, rootId).run();
    removeOrphans();
    transaction.commit();
}

std::int64_t LibraryStore::beginScan()
{
    return ++lastScan_;
}

void LibraryStore::applyScan(std::int64_t volumeId, std::int64_t scanId,
                             const std::vector<ScanEntry>& entries)
{
    Transaction transaction(db_);
    Statement touch =
        db_.prepare("UPDATE location SET state = 'present', seen_scan = ?3 "
                    "WHERE volume_id = ?1 AND rel_path = ?2 AND size = ?4 AND mtime_ns = ?5");
    Statement findVideo = db_.prepare("SELECT id FROM video WHERE size = ?1 AND hash = ?2");
    Statement addVideo =
        db_.prepare("INSERT INTO video (size, hash, added_at, id) VALUES (?1, ?2, ?3, ?4)");
    Statement findLocation =
        db_.prepare("SELECT id, video_id FROM location WHERE volume_id = ?1 AND rel_path = ?2");
    Statement updateLocation = db_.prepare(
        "UPDATE location SET video_id = ?2, size = ?3, mtime_ns = ?4, state = 'present', "
        "seen_scan = ?5 WHERE id = ?1");
    Statement addLocation = db_.prepare(
        "INSERT INTO location (video_id, volume_id, rel_path, size, mtime_ns, seen_scan) "
        "VALUES (?1, ?2, ?3, ?4, ?5, ?6)");
    Statement otherLocations =
        db_.prepare("SELECT count(*) FROM location WHERE video_id = ?1 AND id != ?2");
    Statement moveLabels =
        db_.prepare("UPDATE OR IGNORE video_label SET video_id = ?2 WHERE video_id = ?1");
    Statement copyLabels = db_.prepare("INSERT OR IGNORE INTO video_label (video_id, label_id, "
                                       "decision) SELECT ?2, label_id, decision FROM video_label "
                                       "WHERE video_id = ?1");
    Statement movePlayback =
        db_.prepare("UPDATE OR IGNORE playback SET video_id = ?2 WHERE video_id = ?1");

    Statement keep =
        db_.prepare("UPDATE location SET seen_scan = ?3 WHERE volume_id = ?1 AND rel_path = ?2");
    for (const ScanEntry& entry : entries)
    {
        if (entry.settling)
        {
            keep.bind(1, volumeId).bindBlob(2, entry.relPath).bind(3, scanId).run();
            continue;
        }
        if (entry.hash.isEmpty())
        {
            touch.bind(1, volumeId).bindBlob(2, entry.relPath).bind(3, scanId);
            touch.bind(4, entry.size).bind(5, entry.mtimeNs);
            // If nothing matches, the library changed since the scanner looked. The file is then
            // forgotten, and the next scan finds and hashes it.
            touch.run();
            continue;
        }
        std::int64_t videoId = 0;
        findVideo.bind(1, entry.size).bindBlob(2, entry.hash);
        if (findVideo.step())
        {
            videoId = findVideo.integer(0);
        }
        findVideo.reset();
        if (videoId == 0)
        {
            videoId = ++lastVideo_;
            addVideo.bind(1, entry.size).bindBlob(2, entry.hash).bind(3, Now::seconds());
            addVideo.bind(4, videoId).run();
        }

        findLocation.bind(1, volumeId).bindBlob(2, entry.relPath);
        if (findLocation.step())
        {
            const std::int64_t locationId = findLocation.integer(0);
            const std::int64_t oldVideo = findLocation.integer(1);
            findLocation.reset();
            if (oldVideo != videoId)
            {
                // Edited in place: the user's tags and position follow the file.
                otherLocations.bind(1, oldVideo).bind(2, locationId);
                otherLocations.step();
                const bool shared = otherLocations.integer(0) > 0;
                otherLocations.reset();
                (shared ? copyLabels : moveLabels).bind(1, oldVideo).bind(2, videoId).run();
                if (!shared)
                {
                    movePlayback.bind(1, oldVideo).bind(2, videoId).run();
                }
            }
            updateLocation.bind(1, locationId).bind(2, videoId).bind(3, entry.size);
            updateLocation.bind(4, entry.mtimeNs).bind(5, scanId);
            updateLocation.run();
        }
        else
        {
            findLocation.reset();
            addLocation.bind(1, videoId).bind(2, volumeId).bindBlob(3, entry.relPath);
            addLocation.bind(4, entry.size).bind(5, entry.mtimeNs).bind(6, scanId);
            addLocation.run();
        }
    }
    transaction.commit();
}

void LibraryStore::finishScan(std::int64_t volumeId, const QByteArray& relPrefix,
                              std::int64_t scanId)
{
    Transaction transaction(db_);
    Statement mark = db_.prepare((std::string("UPDATE location SET state = 'missing' "
                                              "WHERE volume_id = ?1 AND seen_scan != ?4 AND ") +
                                  kUnderPrefix)
                                     .c_str());
    mark.bind(1, volumeId).bind(4, scanId);
    Prefix(relPrefix).bind(mark);
    mark.run();
    // A missing copy of a video that is present elsewhere was moved or deleted on purpose.
    db_.exec("DELETE FROM location WHERE state = 'missing' AND video_id IN "
             "(SELECT video_id FROM location WHERE state = 'present')");
    removeOrphans();
    transaction.commit();
}

void LibraryStore::markOffline(std::int64_t volumeId, const QByteArray& relPrefix)
{
    Statement mark = db_.prepare((std::string("UPDATE location SET state = 'offline' "
                                              "WHERE volume_id = ?1 AND state = 'present' AND ") +
                                  kUnderPrefix)
                                     .c_str());
    mark.bind(1, volumeId);
    Prefix(relPrefix).bind(mark);
    mark.run();
}

void LibraryStore::dropMissing()
{
    Transaction transaction(db_);
    db_.exec("DELETE FROM location WHERE state = 'missing'");
    removeOrphans();
    transaction.commit();
}

void LibraryStore::forgetRemoved(
    const QList<std::int64_t>& videoIds,
    const std::function<bool(std::int64_t volumeId, const QByteArray& relPath)>& isGone)
{
    Transaction transaction(db_);
    for (const std::int64_t video : videoIds)
    {
        std::vector<std::int64_t> gone;
        {
            Statement present = db_.prepare("SELECT id, volume_id, rel_path FROM location "
                                            "WHERE video_id = ?1 AND state = 'present'");
            present.bind(1, video);
            while (present.step())
            {
                if (isGone(present.integer(1), present.blob(2)))
                {
                    gone.push_back(present.integer(0));
                }
            }
        }
        for (const std::int64_t location : gone)
        {
            Statement drop = db_.prepare("DELETE FROM location WHERE id = ?1");
            drop.bind(1, location).run();
        }
    }
    removeOrphans();
    transaction.commit();
}

void LibraryStore::removeOrphans()
{
    // A video with no location and nothing the user chose is forgotten. Hashes of half-copied
    // files end up here too.
    db_.exec("DELETE FROM video WHERE id NOT IN (SELECT video_id FROM location) "
             "AND id NOT IN (SELECT video_id FROM video_label) "
             "AND id NOT IN (SELECT video_id FROM playback) "
             "AND id NOT IN (SELECT video_id FROM poster_choice)");
}

std::vector<VideoRecord> LibraryStore::videos()
{
    std::vector<VideoRecord> result;
    Statement query = db_.prepare(R"sql(
        SELECT v.id, v.size, v.added_at, l.volume_id, l.rel_path, l.state,
               (SELECT count(*) FROM location WHERE video_id = v.id AND state != 'missing'),
               coalesce((SELECT position_ms FROM playback WHERE video_id = v.id), 0)
        FROM video v
        JOIN location l ON l.id = (
            SELECT id FROM location WHERE video_id = v.id AND state != 'missing'
            ORDER BY CASE state WHEN 'present' THEN 0 ELSE 1 END, id
            LIMIT 1)
        ORDER BY v.id)sql");
    while (query.step())
    {
        VideoRecord video;
        video.id = query.integer(0);
        video.size = query.integer(1);
        video.addedAt = query.integer(2);
        video.volumeId = query.integer(3);
        video.relPath = query.blob(4);
        const QString state = query.text(5);
        video.state = state == u"present" ? LocationState::Present : LocationState::Offline;
        video.locationCount = static_cast<int>(query.integer(6));
        video.positionMs = query.integer(7);
        result.push_back(std::move(video));
    }
    return result;
}

std::vector<CopyRecord> LibraryStore::copies()
{
    std::vector<CopyRecord> result;
    Statement query = db_.prepare(R"sql(
        SELECT video_id, volume_id, rel_path FROM location
        WHERE state = 'present'
        ORDER BY video_id, id)sql");
    while (query.step())
    {
        result.push_back(CopyRecord{query.integer(0), query.integer(1), query.blob(2)});
    }
    return result;
}

std::vector<LabelRecord> LibraryStore::labels()
{
    std::vector<LabelRecord> result;
    Statement query = db_.prepare(R"sql(
        SELECT l.id, l.kind, l.name, l.color,
               (SELECT count(*) FROM video_label vl
                WHERE vl.label_id = l.id AND vl.decision = 'confirmed'
                  AND vl.video_id IN
                      (SELECT video_id FROM location WHERE state != 'missing'))
        FROM label l ORDER BY l.kind, l.name_folded)sql");
    while (query.step())
    {
        LabelRecord label;
        label.id = query.integer(0);
        label.kind = query.text(1) == u"category" ? LabelKind::Category : LabelKind::Tag;
        label.name = query.text(2);
        label.color = query.text(3);
        label.count = static_cast<int>(query.integer(4));
        result.push_back(std::move(label));
    }
    return result;
}

QHash<std::int64_t, QList<std::int64_t>> LibraryStore::videoLabels()
{
    QHash<std::int64_t, QList<std::int64_t>> result;
    Statement query = db_.prepare(
        "SELECT video_id, label_id FROM video_label WHERE decision = 'confirmed' ORDER BY rowid");
    while (query.step())
    {
        result[query.integer(0)].append(query.integer(1));
    }
    return result;
}

QString LibraryStore::labelNameKey(const QString& name)
{
    return name.simplified().toCaseFolded();
}

std::int64_t LibraryStore::createLabel(LabelKind kind, const QString& name)
{
    const QString trimmed = name.simplified();
    if (trimmed.isEmpty())
    {
        throw DatabaseError("A label needs a name");
    }
    const QString kindText =
        kind == LabelKind::Category ? QStringLiteral("category") : QStringLiteral("tag");
    Statement find = db_.prepare("SELECT id FROM label WHERE kind = ?1 AND name_folded = ?2");
    find.bind(1, kindText).bind(2, labelNameKey(name));
    if (find.step())
    {
        return find.integer(0);
    }
    Statement add =
        db_.prepare("INSERT INTO label (kind, name, name_folded) VALUES (?1, ?2, ?3) RETURNING id");
    add.bind(1, kindText).bind(2, trimmed).bind(3, labelNameKey(name));
    add.step();
    return add.integer(0);
}

void LibraryStore::renameLabel(std::int64_t labelId, const QString& name)
{
    const QString trimmed = name.simplified();
    if (trimmed.isEmpty())
    {
        throw DatabaseError("A label needs a name");
    }
    Statement rename = db_.prepare("UPDATE label SET name = ?2, name_folded = ?3 WHERE id = ?1");
    rename.bind(1, labelId).bind(2, trimmed).bind(3, labelNameKey(name));
    rename.run();
}

void LibraryStore::deleteLabel(std::int64_t labelId)
{
    Statement drop = db_.prepare("DELETE FROM label WHERE id = ?1");
    drop.bind(1, labelId).run();
    removeOrphans();
}

void LibraryStore::setLabel(const QList<std::int64_t>& videoIds, std::int64_t labelId, bool on)
{
    Transaction transaction(db_);
    Statement change = db_.prepare(
        on ? "INSERT INTO video_label (video_id, label_id) SELECT id, ?2 FROM video WHERE id = ?1 "
             "ON CONFLICT DO UPDATE SET decision = 'confirmed'"
           : "DELETE FROM video_label WHERE video_id = ?1 AND label_id = ?2");
    for (const std::int64_t videoId : videoIds)
    {
        change.bind(1, videoId).bind(2, labelId).run();
    }
    if (!on)
    {
        removeOrphans();
    }
    transaction.commit();
}

void LibraryStore::addLabelsOf(std::int64_t fromVideo, std::int64_t toVideo)
{
    Statement copy = db_.prepare("INSERT OR IGNORE INTO video_label (video_id, label_id, decision) "
                                 "SELECT ?2, label_id, decision FROM video_label "
                                 "WHERE video_id = ?1 AND decision = 'confirmed'");
    copy.bind(1, fromVideo).bind(2, toVideo).run();
}

void LibraryStore::savePosition(std::int64_t videoId, std::int64_t positionMs)
{
    Statement save =
        db_.prepare("INSERT INTO playback (video_id, position_ms, last_played) SELECT id, ?2, ?3 "
                    "FROM video WHERE id = ?1 "
                    "ON CONFLICT (video_id) DO UPDATE SET position_ms = excluded.position_ms, "
                    "last_played = excluded.last_played");
    save.bind(1, videoId).bind(2, positionMs).bind(3, Now::seconds()).run();
}

} // namespace fezbeky
