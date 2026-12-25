// SPDX-License-Identifier: MIT
#include "core/AppLock.hpp"
#include "core/PictureStrip.hpp"
#include "db/Database.hpp"
#include "db/DerivedStore.hpp"
#include "db/LibraryStore.hpp"
#include "db/UserDataBackup.hpp"

#include <QFile>
#include <QProcess>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <chrono>

using namespace fezbeky;

// Backup on one "machine" and restore on another, through the real program's command line, the
// way it is used from the Flatpak: the backup goes through stdout and stdin.
class TestBackup : public QObject
{
    Q_OBJECT

private:
    struct Machine
    {
        QTemporaryDir home;

        std::filesystem::path data() const
        {
            return std::filesystem::path(home.path().toStdString()) / "data/fezbeky";
        }
        std::filesystem::path config() const
        {
            return std::filesystem::path(home.path().toStdString()) / "config/fezbeky";
        }
        QProcessEnvironment environment() const
        {
            QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
            env.insert(QStringLiteral("XDG_DATA_HOME"), home.filePath(QStringLiteral("data")));
            env.insert(QStringLiteral("XDG_CONFIG_HOME"), home.filePath(QStringLiteral("config")));
            env.insert(QStringLiteral("XDG_CACHE_HOME"), home.filePath(QStringLiteral("cache")));
            return env;
        }
    };

    struct Run
    {
        int code = -1;
        QByteArray out;
        QString messages;
    };

    static Run fezbeky(const Machine& machine, const QStringList& args,
                       const QByteArray& input = {})
    {
        QProcess process;
        process.setProcessEnvironment(machine.environment());
        process.start(QStringLiteral(FEZBEKY_PROGRAM), args);
        process.write(input);
        process.closeWriteChannel();
        process.waitForFinished(30000);
        return Run{process.exitCode(), process.readAllStandardOutput(),
                   QString::fromLocal8Bit(process.readAllStandardError())};
    }

    Machine old_;
    std::int64_t taggedVideo_ = 0;
    QByteArray backup_;
    QByteArray fullBackup_;

    static QStringList folders(const Machine& machine)
    {
        QSettings settings(QString::fromStdString((machine.config() / "settings.ini").native()),
                           QSettings::IniFormat);
        return settings.value(QStringLiteral("library/videoFolders")).toStringList();
    }

private slots:
    void initTestCase()
    {
        // A library on the old machine: one folder on the home disk, one on a USB drive.
        std::filesystem::create_directories(old_.data() / "thumbnails");
        std::filesystem::create_directories(old_.config());
        LibraryStore store(old_.data() / "library.db");
        const std::int64_t home =
            store.volumeId(QStringLiteral("uuid:old-home"), QStringLiteral("home"));
        const std::int64_t usb =
            store.volumeId(QStringLiteral("uuid:usb-1"), QStringLiteral("USB"));
        store.addRoot("/home/ed/Videos", home, "ed/Videos");
        store.addRoot("/media/ed/USB/Films", usb, "Films");
        const std::int64_t scan = store.beginScan();
        store.applyScan(home, scan, {ScanEntry{"ed/Videos/beach.mp4", 100, 1, "HASH-A", false}});
        store.applyScan(usb, scan, {ScanEntry{"Films/alps.mkv", 200, 1, "HASH-B", false}});
        for (const VideoRecord& video : store.videos())
        {
            if (video.relPath.endsWith("beach.mp4"))
            {
                taggedVideo_ = video.id;
            }
        }
        store.setLabel({taggedVideo_}, store.createLabel(LabelKind::Tag, QStringLiteral("beach")),
                       true);
        store.setLabel({taggedVideo_},
                       store.createLabel(LabelKind::Category, QStringLiteral("Travel")), true);
        store.savePosition(taggedVideo_, 42000);

        DerivedStore derived(old_.data() / "derived.db", DerivedStore::Mode::Writer);
        VideoProperties info;
        info.durationMs = 61000;
        derived.saveVideoProperties(taggedVideo_, info);
        QFile poster(QString::fromStdString(
            (old_.data() / "thumbnails" / (std::to_string(taggedVideo_) + ".webp")).native()));
        QVERIFY(poster.open(QIODevice::WriteOnly));
        poster.write("RIFF-fake-webp");
        poster.close();
        QFile strip(QFile::decodeName(
            PictureStrip::file(old_.data() / "thumbnails", taggedVideo_).c_str()));
        QVERIFY(strip.open(QIODevice::WriteOnly));
        strip.write(PictureStrip::pack({{0, "one"}, {9000, "two"}}));
        strip.close();

        QSettings settings(QString::fromStdString((old_.config() / "settings.ini").native()),
                           QSettings::IniFormat);
        settings.setValue(QStringLiteral("library/videoFolders"),
                          QStringList{"/home/ed/Videos", "/media/ed/USB/Films"});
        settings.setValue(QStringLiteral("player/volume"), 35);
    }

    void backupGoesToStdout()
    {
        const Run run = fezbeky(old_, {QStringLiteral("--backup"), QStringLiteral("-"),
                                       QStringLiteral("--without-thumbnails")});
        QCOMPARE(run.code, 0);
        QVERIFY(run.out.startsWith("SQLite format 3"));
        QVERIFY2(run.messages.contains(QStringLiteral("Videos:      2 (1 with tags")),
                 qPrintable(run.messages));
        QVERIFY(run.messages.contains(QStringLiteral("Thumbnails:  not included")));
        backup_ = run.out;

        // Thumbnails are included unless left out.
        const Run full = fezbeky(old_, {QStringLiteral("--backup"), QStringLiteral("-")});
        QCOMPARE(full.code, 0);
        QVERIFY(full.messages.contains(QStringLiteral("Thumbnails:  1")));
        fullBackup_ = full.out;
    }

    void infoChecksTheFile()
    {
        QTemporaryDir dir;
        const QString file = dir.filePath(QStringLiteral("b.db"));
        QFile out(file);
        QVERIFY(out.open(QIODevice::WriteOnly));
        out.write(backup_);
        out.close();
        const Run run = fezbeky(old_, {QStringLiteral("--backup-info"), file});
        QCOMPARE(run.code, 0);
        QVERIFY(run.messages.contains(QStringLiteral("Folder:      /media/ed/USB/Films")));
    }

    void restoresOnAnotherMachine()
    {
        Machine fresh;
        const Run run = fezbeky(fresh,
                                {QStringLiteral("--restore"), QStringLiteral("-"),
                                 QStringLiteral("--map-folder"),
                                 QStringLiteral("/home/ed/Videos=/home/edward/Videos/")},
                                backup_);
        QVERIFY2(run.code == 0, qPrintable(run.messages));
        QVERIFY2(run.messages.contains(QStringLiteral("Library restored")),
                 qPrintable(run.messages));

        LibraryStore store(fresh.data() / "library.db");
        QCOMPARE(store.labels().size(), 2u);
        // The mapped folder's old place is forgotten, but the video and its tags wait for the scan.
        QCOMPARE(store.videoLabels().value(taggedVideo_).size(), 2);
        QCOMPARE(store.roots().size(), 1u);
        QCOMPARE(store.roots().front().path, QByteArray("/media/ed/USB/Films"));
        QCOMPARE(folders(fresh), (QStringList{"/home/edward/Videos", "/media/ed/USB/Films"}));
        QSettings settings(QString::fromStdString((fresh.config() / "settings.ini").native()),
                           QSettings::IniFormat);
        QCOMPARE(settings.value(QStringLiteral("player/volume")).toInt(), 35);
        QVERIFY(!std::filesystem::exists(fresh.data() / "derived.db"));

        // The first scan of the new place finds the same video by its content.
        const std::int64_t home =
            store.volumeId(QStringLiteral("uuid:new-home"), QStringLiteral("home"));
        const std::int64_t scan = store.beginScan();
        store.applyScan(home, scan,
                        {ScanEntry{"edward/Videos/beach renamed.mp4", 100, 5, "HASH-A", false}});
        store.finishScan(home, "edward/Videos", scan);
        QCOMPARE(store.videoLabels().value(taggedVideo_).size(), 2);
    }

    void restoresThumbnailsWhenIncluded()
    {
        Machine fresh;
        QCOMPARE(
            fezbeky(fresh, {QStringLiteral("--restore"), QStringLiteral("-")}, fullBackup_).code,
            0);
        DerivedStore derived(fresh.data() / "derived.db", DerivedStore::Mode::Reader);
        QCOMPARE(derived.videoProperties().value(taggedVideo_).durationMs, 61000);
        QVERIFY(std::filesystem::exists(fresh.data() / "thumbnails" /
                                        (std::to_string(taggedVideo_) + ".webp")));
        QFile strip(QFile::decodeName(
            PictureStrip::file(fresh.data() / "thumbnails", taggedVideo_).c_str()));
        QVERIFY(strip.open(QIODevice::ReadOnly));
        QCOMPARE(PictureStrip::times(strip), (QList<qint64>{0, 9000}));
        // The extra tables of the backup don't end up in the library.
        Database library(fresh.data() / "library.db", Database::Mode::ReadOnly);
        Statement extra =
            library.prepare("SELECT count(*) FROM sqlite_master WHERE name LIKE 'backup_%'");
        QVERIFY(extra.step());
        QCOMPARE(extra.integer(0), 0);
    }

    // After an update, a backup can be made before the worker has renamed the table.
    void backsUpDerivedDataOfVersion1()
    {
        {
            Database derived(old_.data() / "derived.db", Database::Mode::ReadWrite);
            derived.exec("ALTER TABLE video_properties RENAME TO media_info");
            derived.setUserVersion(1);
        }
        const Run full = fezbeky(old_, {QStringLiteral("--backup"), QStringLiteral("-")});
        QVERIFY2(full.code == 0, qPrintable(full.messages));
        Machine fresh;
        QCOMPARE(fezbeky(fresh, {QStringLiteral("--restore"), QStringLiteral("-")}, full.out).code,
                 0);
        DerivedStore derived(fresh.data() / "derived.db", DerivedStore::Mode::Reader);
        QCOMPARE(derived.videoProperties().value(taggedVideo_).durationMs, 61000);
    }

    void keepsWhatItReplaces()
    {
        Machine machine;
        QCOMPARE(fezbeky(machine, {QStringLiteral("--restore"), QStringLiteral("-")}, backup_).code,
                 0);
        const Run again =
            fezbeky(machine, {QStringLiteral("--restore"), QStringLiteral("-")}, backup_);
        QCOMPARE(again.code, 0);
        QVERIFY(again.messages.contains(QStringLiteral("was kept as")));
        int kept = 0;
        for (const auto& entry : std::filesystem::directory_iterator(machine.data()))
        {
            kept +=
                entry.path().filename().native().find("library.db.before-restore-") == 0 ? 1 : 0;
        }
        QCOMPARE(kept, 1);
    }

    void refusesDamagedOrForeignFilesAndChangesNothing()
    {
        Machine machine;
        QCOMPARE(fezbeky(machine, {QStringLiteral("--restore"), QStringLiteral("-")}, backup_).code,
                 0);
        const auto before = std::filesystem::file_size(machine.data() / "library.db");

        QByteArray damaged = backup_;
        damaged.truncate(damaged.size() / 2);
        Run run = fezbeky(machine, {QStringLiteral("--restore"), QStringLiteral("-")}, damaged);
        QCOMPARE(run.code, 1);
        QVERIFY2(run.messages.contains(QStringLiteral("Nothing was changed")),
                 qPrintable(run.messages));

        run = fezbeky(machine, {QStringLiteral("--restore"), QStringLiteral("-")},
                      QByteArray("hello"));
        QCOMPARE(run.code, 1);
        QCOMPARE(std::filesystem::file_size(machine.data() / "library.db"), before);
    }

    // Found on 2026-12-24: a restore refused to replace a damaged library, because SQLite can't
    // make a copy of one to keep. So the backup couldn't be used just when it was needed.
    void replacesADamagedLibraryAndKeepsItAsItIs()
    {
        Machine machine;
        std::filesystem::create_directories(machine.data());
        const auto write = [&](const char* name, const QByteArray& bytes)
        {
            QFile file(QFile::decodeName((machine.data() / name).c_str()));
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        };
        const QByteArray damaged(9000, 'x');
        const QByteArray journal("changes not yet in library.db");
        QVERIFY(write("library.db", damaged));
        QVERIFY(write("library.db-wal", journal));

        const Run run =
            fezbeky(machine, {QStringLiteral("--restore"), QStringLiteral("-")}, backup_);
        QVERIFY2(run.code == 0, qPrintable(run.messages));
        QCOMPARE(LibraryStore(machine.data() / "library.db").videos().size(), std::size_t{2});

        QByteArray kept;
        QByteArray keptJournal;
        for (const auto& entry : std::filesystem::directory_iterator(machine.data()))
        {
            const QString name = QFile::decodeName(entry.path().filename().c_str());
            QFile file(QFile::decodeName(entry.path().c_str()));
            if (name.startsWith(QStringLiteral("library.db.before-restore-")))
            {
                QVERIFY(file.open(QIODevice::ReadOnly));
                (name.endsWith(QStringLiteral("-wal")) ? keptJournal : kept) = file.readAll();
            }
        }
        QCOMPARE(kept, damaged);
        QCOMPARE(keptJournal, journal);
    }

    // Found on 2026-12-25: every picture was written again. After a restore, the next search for
    // duplicates started from nothing, because it goes by the dates of the picture strips. And the
    // library kept the space that the pictures had taken in the backup.
    void picturesThatAreTheSameAreLeftAlone()
    {
        const QTemporaryDir dir;
        const std::filesystem::path root(dir.path().toStdString());
        const UserDataBackup::Paths paths{root / "library.db", root / "derived.db",
                                          root / "thumbnails", root / "settings.ini"};
        std::filesystem::create_directories(paths.thumbnails);
        {
            LibraryStore store(paths.libraryDb);
            const std::int64_t volume =
                store.volumeId(QStringLiteral("disk"), QStringLiteral("Disk"));
            store.applyScan(volume, store.beginScan(),
                            {{"same.mp4", 1, 1, "a", false},
                             {"changed.mp4", 2, 1, "b", false},
                             {"deleted.mp4", 3, 1, "c", false}});
            const DerivedStore derived(paths.derivedDb, DerivedStore::Mode::Writer);
        }
        std::vector<std::int64_t> ids;
        for (const VideoRecord& video : LibraryStore(paths.libraryDb).videos())
        {
            ids.push_back(video.id);
        }
        QCOMPARE(ids.size(), 3u);
        const auto poster = [&paths](std::int64_t id)
        {
            return paths.thumbnails / (std::to_string(id) + ".webp");
        };
        const auto strip = [&paths](std::int64_t id)
        {
            return PictureStrip::file(paths.thumbnails, id);
        };
        const auto write = [](const std::filesystem::path& path, const QByteArray& bytes)
        {
            QFile file(QFile::decodeName(path.c_str()));
            QVERIFY(file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size());
        };
        const auto read = [](const std::filesystem::path& path)
        {
            QFile file(QFile::decodeName(path.c_str()));
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        const QByteArray picture(1'000'000, 'p');
        for (const std::int64_t id : ids)
        {
            write(poster(id), picture + QByteArray::number(id));
            write(strip(id), picture + QByteArray::number(id));
        }
        UserDataBackup(paths).create(root / "backup.db", true);

        const auto earlier =
            std::filesystem::last_write_time(strip(ids[0])) - std::chrono::hours(1);
        for (const auto& file : {poster(ids[0]), strip(ids[0])})
        {
            std::filesystem::last_write_time(file, earlier);
        }
        write(strip(ids[1]), "another picture");
        std::filesystem::remove(poster(ids[2]));
        const std::int64_t later = *std::max_element(ids.begin(), ids.end()) + 100;
        write(poster(later), "of a video that isn't in the backup");
        UserDataBackup(paths).restore(root / "backup.db", {});

        QCOMPARE(std::filesystem::last_write_time(poster(ids[0])), earlier);
        QCOMPARE(std::filesystem::last_write_time(strip(ids[0])), earlier);
        for (const std::int64_t id : ids)
        {
            QCOMPARE(read(poster(id)), picture + QByteArray::number(id));
            QCOMPARE(read(strip(id)), picture + QByteArray::number(id));
        }
        QVERIFY(!std::filesystem::exists(poster(later)));
        QVERIFY(std::filesystem::file_size(paths.libraryDb) < 1'000'000);

        // Without pictures in the backup, a number may mean another video than before.
        UserDataBackup(paths).create(root / "small.db", false);
        UserDataBackup(paths).restore(root / "small.db", {});
        QVERIFY(std::filesystem::is_empty(paths.thumbnails));
    }

    void refusesWhileTheAppIsOpen()
    {
        Machine machine;
        std::filesystem::create_directories(machine.data());
        AppLock running(machine.data() / "app.lock");
        QVERIFY(running.isHeld());
        const Run run =
            fezbeky(machine, {QStringLiteral("--restore"), QStringLiteral("-")}, backup_);
        QCOMPARE(run.code, 1);
        QVERIFY(run.messages.contains(QStringLiteral("Close Fezbeky first")));
        QVERIFY(!std::filesystem::exists(machine.data() / "library.db"));
    }

    void aSecondStartOnlyLeavesALineInTheLog()
    {
        Machine machine;
        std::filesystem::create_directories(machine.data());
        const AppLock running(machine.data() / "app.lock");
        QVERIFY(running.isHeld());
        const Run run = fezbeky(machine, {});
        QCOMPARE(run.code, 0);
        QCOMPARE(run.messages, QString());
        QFile log(QString::fromStdString((machine.data() / "logs/fezbeky.log").native()));
        QVERIFY(log.open(QIODevice::ReadOnly));
        const QByteArray text = log.readAll();
        QCOMPARE(text.count('\n'), 1);
        QVERIFY2(text.contains("already open"), text.constData());
        // The rest belongs to the copy that is open.
        QVERIFY(!std::filesystem::exists(machine.data() / "library.db"));
        QVERIFY(!std::filesystem::exists(machine.data() / "logs/running"));
    }

    // Found on 2026-12-25: with a data folder that it couldn't write to, the app said that it was
    // open already.
    void aLockThatCannotBeMadeIsNotTakenForAnOpenApp()
    {
        Machine machine;
        std::filesystem::create_directories(machine.data() / "app.lock"); // a folder in its place
        for (const QStringList& args :
             {QStringList(), QStringList{QStringLiteral("--restore"), QStringLiteral("-")}})
        {
            const Run run = fezbeky(machine, args, backup_);
            QCOMPARE(run.code, 1);
            QVERIFY2(run.messages.contains(QStringLiteral("write to")), qPrintable(run.messages));
            QVERIFY(!run.messages.contains(QStringLiteral("already open")));
            QVERIFY(!run.messages.contains(QStringLiteral("Close Fezbeky")));
        }
    }

    void backupNeedsALibrary()
    {
        Machine empty;
        const Run run = fezbeky(empty, {QStringLiteral("--backup"), QStringLiteral("-")});
        QCOMPARE(run.code, 1);
        QVERIFY(run.out.isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestBackup)
#include "TestBackup.moc"
