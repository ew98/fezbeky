// SPDX-License-Identifier: MIT
#include "db/UserDataBackup.hpp"

#include "core/AppInfo.hpp"
#include "core/PictureStrip.hpp"
#include "db/Database.hpp"
#include "db/DerivedStore.hpp"
#include "db/LibraryStore.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSettings>

#include <functional>
#include <set>
#include <string>
#include <vector>

namespace fezbeky
{

namespace
{

// Tables that only exist in a backup file, never in library.db. Their names are part of the backup
// format: backup_media_info holds what derived.db calls video_properties.
const char* const kExtraTables[] = {"backup_info", "backup_media_info", "backup_stage_run",
                                    "backup_thumbnail", "backup_strip"};

class Files
{
public:
    static QString name(const std::filesystem::path& path)
    {
        return QFile::decodeName(path.c_str());
    }

    static QByteArray read(const std::filesystem::path& path)
    {
        QFile file(name(path));
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    static void write(const std::filesystem::path& path, const QByteArray& bytes)
    {
        QSaveFile file(name(path));
        if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit())
        {
            throw BackupError("Cannot write " + path.string() + ": " +
                              file.errorString().toStdString());
        }
    }

    // Deletes everything in a folder except these files.
    static void removeOthers(const std::filesystem::path& folder,
                             const std::set<std::filesystem::path>& keep)
    {
        std::error_code error;
        std::vector<std::filesystem::path> others;
        for (const auto& entry : std::filesystem::directory_iterator(folder, error))
        {
            if (!keep.contains(entry.path()))
            {
                others.push_back(entry.path());
            }
        }
        for (const std::filesystem::path& other : others)
        {
            std::filesystem::remove(other, error);
        }
    }

    // A database and the journal files SQLite keeps beside it.
    static void removeDatabase(const std::filesystem::path& path)
    {
        for (const char* suffix : {"", "-wal", "-shm", "-journal"})
        {
            std::error_code error;
            std::filesystem::remove(path.string() + suffix, error);
        }
    }

    // Byte for byte, so it works for a damaged database too. The -shm file is left out: SQLite
    // makes it again from the others.
    static void copyDatabase(const std::filesystem::path& from, const std::filesystem::path& to)
    {
        for (const char* suffix : {"", "-wal", "-journal"})
        {
            const std::filesystem::path file = from.string() + suffix;
            if (std::filesystem::exists(file))
            {
                std::filesystem::copy_file(file, to.string() + suffix,
                                           std::filesystem::copy_options::overwrite_existing);
            }
        }
    }

    static std::string quoted(const std::filesystem::path& path)
    {
        std::string text = "'";
        for (const char c : path.native())
        {
            text += c == '\'' ? std::string("''") : std::string(1, c);
        }
        return text + "'";
    }
};

class Info
{
public:
    static void set(Database& db, const char* key, const QString& value)
    {
        Statement insert =
            db.prepare("INSERT OR REPLACE INTO backup_info (key, value) VALUES (?1, ?2)");
        insert.bind(1, QString::fromLatin1(key)).bind(2, value).run();
    }

    static QString get(Database& db, const char* key)
    {
        Statement query = db.prepare("SELECT value FROM backup_info WHERE key = ?1");
        query.bind(1, QString::fromLatin1(key));
        return query.step() ? query.text(0) : QString();
    }

    static int count(Database& db, const char* sql)
    {
        Statement query = db.prepare(sql);
        return query.step() ? static_cast<int>(query.integer(0)) : 0;
    }

    static bool hasTable(Database& db, const char* table)
    {
        Statement query =
            db.prepare("SELECT 1 FROM sqlite_master WHERE type = 'table' AND name = ?1");
        query.bind(1, QString::fromLatin1(table));
        return query.step();
    }
};

} // namespace

UserDataBackup::UserDataBackup(Paths paths) : paths_(std::move(paths))
{
}

UserDataBackup::Summary UserDataBackup::create(const std::filesystem::path& out,
                                               bool withThumbnails) const
{
    std::error_code error;
    if (!std::filesystem::exists(paths_.libraryDb, error))
    {
        throw BackupError("There is no library to back up yet.");
    }
    Files::removeDatabase(out);
    try
    {
        {
            // VACUUM INTO copies a consistent snapshot, including changes still in the log.
            Database library(paths_.libraryDb, Database::Mode::ReadOnly);
            library.exec(("VACUUM INTO " + Files::quoted(out)).c_str());
        }
        Database backup(out, Database::Mode::ReadWrite);
        backup.exec("PRAGMA journal_mode = DELETE");
        Transaction transaction(backup);
        backup.exec("CREATE TABLE backup_info (key TEXT PRIMARY KEY, value TEXT NOT NULL)");
        Info::set(backup, "format", QString::number(kFormat));
        Info::set(backup, "app", QString::fromLatin1(AppInfo::kName));
        Info::set(backup, "app_version", QString::fromLatin1(AppInfo::kVersion));
        Info::set(backup, "created", QDateTime::currentDateTime().toString(Qt::ISODate));
        Info::set(backup, "settings", QString::fromUtf8(Files::read(paths_.settings)));

        if (withThumbnails && std::filesystem::exists(paths_.derivedDb, error))
        {
            backup.exec(
                ("ATTACH DATABASE " + Files::quoted(paths_.derivedDb) + " AS derived").c_str());
            // The worker may not have opened the file since the app was updated.
            const bool before2 = Info::count(backup, "PRAGMA derived.user_version") < 2;
            backup.exec(before2
                            ? "CREATE TABLE backup_media_info AS SELECT * FROM derived.media_info"
                            : "CREATE TABLE backup_media_info AS "
                              "SELECT * FROM derived.video_properties");
            backup.exec("CREATE TABLE backup_stage_run AS SELECT * FROM derived.stage_run");
            backup.exec(
                "CREATE TABLE backup_thumbnail (video_id INTEGER PRIMARY KEY, data BLOB NOT NULL);"
                "CREATE TABLE backup_strip (video_id INTEGER PRIMARY KEY, data BLOB NOT NULL)");
            Statement videos = backup.prepare("SELECT id FROM video");
            Statement insert =
                backup.prepare("INSERT INTO backup_thumbnail (video_id, data) VALUES (?1, ?2)");
            Statement insertStrip =
                backup.prepare("INSERT INTO backup_strip (video_id, data) VALUES (?1, ?2)");
            while (videos.step())
            {
                const std::int64_t id = videos.integer(0);
                const QByteArray image =
                    Files::read(paths_.thumbnails / (std::to_string(id) + ".webp"));
                if (!image.isEmpty())
                {
                    insert.bind(1, id).bindBlob(2, image).run();
                }
                const QByteArray strip = Files::read(PictureStrip::file(paths_.thumbnails, id));
                if (!strip.isEmpty())
                {
                    insertStrip.bind(1, id).bindBlob(2, strip).run();
                }
            }
        }
        transaction.commit();
        if (Info::hasTable(backup, "backup_media_info"))
        {
            backup.exec("DETACH DATABASE derived");
        }
    }
    catch (const DatabaseError& failure)
    {
        Files::removeDatabase(out);
        throw BackupError(std::string("The backup could not be made: ") + failure.what());
    }
    return inspect(out);
}

UserDataBackup::Summary UserDataBackup::inspect(const std::filesystem::path& backup)
{
    try
    {
        Database db(backup, Database::Mode::ReadOnly);
        Statement check = db.prepare("PRAGMA integrity_check");
        if (!check.step() || check.text(0) != u"ok")
        {
            throw BackupError("The backup file is damaged.");
        }
        if (!Info::hasTable(db, "backup_info") ||
            Info::get(db, "app") != QLatin1String(AppInfo::kName))
        {
            throw BackupError("This is not a Fezbeky backup.");
        }
        if (Info::get(db, "format").toInt() > kFormat)
        {
            throw BackupError("This backup was made by a newer version of Fezbeky.");
        }
        Summary summary;
        summary.created = Info::get(db, "created");
        summary.appVersion = Info::get(db, "app_version");
        summary.schema = db.userVersion();
        if (summary.schema > LibraryStore::kSchemaVersion)
        {
            throw BackupError("This backup was made by a newer version of Fezbeky.");
        }
        summary.videos = Info::count(
            db, "SELECT count(DISTINCT video_id) FROM location WHERE state != 'missing'");
        summary.taggedVideos = Info::count(
            db, "SELECT count(DISTINCT video_id) FROM video_label WHERE decision = 'confirmed'");
        summary.tags = Info::count(db, "SELECT count(*) FROM label WHERE kind = 'tag'");
        summary.categories = Info::count(db, "SELECT count(*) FROM label WHERE kind = 'category'");
        if (Info::hasTable(db, "backup_thumbnail"))
        {
            summary.thumbnails = Info::count(db, "SELECT count(*) FROM backup_thumbnail");
        }
        Statement roots = db.prepare("SELECT path FROM root_folder ORDER BY id");
        while (roots.step())
        {
            summary.folders.append(QFile::decodeName(roots.blob(0)));
        }
        return summary;
    }
    catch (const DatabaseError&)
    {
        throw BackupError("This is not a Fezbeky backup, or it is damaged.");
    }
}

void UserDataBackup::copyInto(const QString& from, const QString& to)
{
    QFile source(from);
    QFile target(to);
    if (!source.open(QIODevice::ReadOnly))
    {
        throw BackupError("Cannot read " + from.toStdString() + ": " +
                          source.errorString().toStdString());
    }
    if (!target.open(QIODevice::WriteOnly | QIODevice::Truncate))
    {
        throw BackupError("Cannot write " + to.toStdString() + ": " +
                          target.errorString().toStdString());
    }
    // Not with atEnd(): that can also be true when nothing could be read.
    QByteArray chunk(1 << 20, Qt::Uninitialized);
    for (;;)
    {
        const qint64 got = source.read(chunk.data(), chunk.size());
        if (got == 0)
        {
            break;
        }
        if (got < 0) // such as a USB drive that was pulled out
        {
            throw BackupError("Cannot read " + from.toStdString() + ": " +
                              source.errorString().toStdString());
        }
        if (target.write(chunk.constData(), got) != got)
        {
            throw BackupError("Cannot write " + to.toStdString() + ": " +
                              target.errorString().toStdString());
        }
    }
    if (!target.flush())
    {
        throw BackupError("Cannot write " + to.toStdString() + ": " +
                          target.errorString().toStdString());
    }
}

void UserDataBackup::restorePictures(Database& source) const
{
    // Found on 2026-12-25: all pictures were deleted and written again, although nearly all of them
    // were the same. That took most of the time of a restore. It also gave the strips new dates, so
    // the next search for duplicates compared the whole library again.
    const auto forEach =
        [&](const std::function<void(const std::filesystem::path& file, const QByteArray& picture)>&
                work)
    {
        if (Info::hasTable(source, "backup_thumbnail"))
        {
            Statement posters = source.prepare("SELECT video_id, data FROM backup_thumbnail");
            while (posters.step())
            {
                work(paths_.thumbnails / (std::to_string(posters.integer(0)) + ".webp"),
                     posters.blob(1));
            }
        }
        if (Info::hasTable(source, "backup_strip")) // not in older backups
        {
            Statement strips = source.prepare("SELECT video_id, data FROM backup_strip");
            while (strips.step())
            {
                work(PictureStrip::file(paths_.thumbnails, strips.integer(0)), strips.blob(1));
            }
        }
    };
    std::set<std::filesystem::path> same;
    forEach(
        [&same](const std::filesystem::path& file, const QByteArray& picture)
        {
            if (Files::read(file) == picture)
            {
                same.insert(file);
            }
        });
    // First, so that if writing fails, no picture is left that belongs to another video.
    Files::removeOthers(paths_.thumbnails, same);
    forEach(
        [&same](const std::filesystem::path& file, const QByteArray& picture)
        {
            if (!same.contains(file))
            {
                Files::write(file, picture);
            }
        });
}

UserDataBackup::RestoreResult UserDataBackup::restore(const std::filesystem::path& backup,
                                                      const RestoreOptions& options) const
{
    RestoreResult result;
    result.summary = inspect(backup); // throws before anything changes
    std::filesystem::create_directories(paths_.libraryDb.parent_path());
    std::filesystem::create_directories(paths_.thumbnails);

    // Build the new library beside the old one first.
    const std::filesystem::path staging = paths_.libraryDb.string() + ".restoring";
    Files::removeDatabase(staging);
    try
    {
        {
            Database source(backup, Database::Mode::ReadOnly);
            source.exec(("VACUUM INTO " + Files::quoted(staging)).c_str());
        }
        {
            Database db(staging, Database::Mode::ReadWrite);
            for (const char* table : kExtraTables)
            {
                db.exec(("DROP TABLE IF EXISTS " + std::string(table)).c_str());
            }
            // Found on 2026-12-25: without this, the library kept the space of all the pictures in
            // the backup, and had 137 MB instead of less than one.
            db.exec("VACUUM");
        }
        LibraryStore store(staging); // brings an older backup up to date
        for (const auto& [from, to] : options.folderMap)
        {
            // The old place is forgotten; the first scan of the new one finds the same videos by
            // their content and gives them back their tags.
            for (const RootRecord& root : store.roots())
            {
                if (QFile::decodeName(root.path) == from)
                {
                    store.removeRoot(root.id);
                }
            }
        }
    }
    catch (const DatabaseError& failure)
    {
        Files::removeDatabase(staging);
        throw BackupError(std::string("The backup could not be restored: ") + failure.what());
    }

    // Keep what is being replaced.
    std::error_code error;
    if (std::filesystem::exists(paths_.libraryDb, error))
    {
        const QString stamp =
            QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
        result.previousLibrary =
            paths_.libraryDb.string() + ".before-restore-" + stamp.toStdString();
        try
        {
            Database current(paths_.libraryDb, Database::Mode::ReadOnly);
            current.exec(("VACUUM INTO " + Files::quoted(result.previousLibrary)).c_str());
        }
        catch (const DatabaseError&)
        {
            // SQLite can't read a damaged library, and so can't copy it. Stopping here once meant
            // that a backup couldn't be restored just when it was needed. So the files are kept as
            // they are, and only a failure of that, such as a full disk, stops the restore.
            Files::removeDatabase(result.previousLibrary);
            try
            {
                Files::copyDatabase(paths_.libraryDb, result.previousLibrary);
            }
            catch (const std::filesystem::filesystem_error& failure)
            {
                Files::removeDatabase(result.previousLibrary);
                Files::removeDatabase(staging);
                throw BackupError(
                    std::string(
                        "The current library could not be kept, so nothing was restored: ") +
                    failure.what());
            }
        }
        if (std::filesystem::exists(paths_.settings, error))
        {
            std::filesystem::copy_file(paths_.settings,
                                       paths_.settings.string() + ".before-restore-" +
                                           stamp.toStdString(),
                                       std::filesystem::copy_options::overwrite_existing, error);
        }
    }

    Files::removeDatabase(paths_.libraryDb);
    std::filesystem::rename(staging, paths_.libraryDb);

    // Derived data belongs to the old library's video numbers, so it goes, and comes back from
    // the backup or from indexing.
    Files::removeDatabase(paths_.derivedDb);
    try
    {
        Database source(backup, Database::Mode::ReadOnly);
        restorePictures(source);
        if (Info::hasTable(source, "backup_media_info"))
        {
            {
                DerivedStore created(paths_.derivedDb, DerivedStore::Mode::Writer);
            }
            Database derived(paths_.derivedDb, Database::Mode::ReadWrite);
            derived.exec(("ATTACH DATABASE " + Files::quoted(backup) + " AS backup").c_str());
            derived.exec("INSERT INTO video_properties SELECT * FROM backup.backup_media_info;"
                         "INSERT INTO stage_run SELECT * FROM backup.backup_stage_run;"
                         "UPDATE stage_run SET state = 'pending', attempts = 0, crashes = 0 WHERE "
                         "state != 'done'");
            derived.exec("DETACH DATABASE backup");
        }

        if (!options.keepSettings)
        {
            Files::write(paths_.settings, Info::get(source, "settings").toUtf8());
        }
    }
    catch (const DatabaseError&)
    {
        // The library is restored; thumbnails and details are rebuilt by indexing instead.
        Files::removeDatabase(paths_.derivedDb);
        Files::removeOthers(paths_.thumbnails, {});
    }

    QSettings settings(Files::name(paths_.settings), QSettings::IniFormat);
    QStringList folders = settings.value(QStringLiteral("library/videoFolders")).toStringList();
    for (QString& folder : folders)
    {
        const auto mapped = options.folderMap.find(folder);
        if (mapped != options.folderMap.end())
        {
            folder = mapped->second;
        }
    }
    folders.removeDuplicates();
    settings.setValue(QStringLiteral("library/videoFolders"), folders);
    settings.sync();
    for (const QString& folder : folders)
    {
        if (!QFileInfo(folder).isDir())
        {
            result.missingFolders.append(folder);
        }
    }
    return result;
}

} // namespace fezbeky
