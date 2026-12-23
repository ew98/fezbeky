// SPDX-License-Identifier: MIT
#include "db/DerivedStore.hpp"
#include "db/LibraryStore.hpp"

#include <QTemporaryDir>
#include <QTest>

#include <memory>

using namespace fezbeky;

class TestLibraryStore : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir dir_;
    std::unique_ptr<LibraryStore> store_;
    std::int64_t volume_ = 0;

    static ScanEntry file(const char* rel, const char* hash, std::int64_t mtime = 1)
    {
        return ScanEntry{QByteArray(rel), 100, mtime, QByteArray(hash), false};
    }

    static ScanEntry unchanged(const char* rel, std::int64_t mtime = 1)
    {
        return ScanEntry{QByteArray(rel), 100, mtime, QByteArray(), false};
    }

    void scan(const std::vector<ScanEntry>& entries, const QByteArray& prefix = "Videos")
    {
        const std::int64_t id = store_->beginScan();
        store_->applyScan(volume_, id, entries);
        store_->finishScan(volume_, prefix, id);
    }

    VideoRecord only()
    {
        const auto videos = store_->videos();
        if (videos.size() != 1)
        {
            qFatal("expected one video, found %zu", videos.size());
        }
        return videos.front();
    }

    std::int64_t tag(const char* name)
    {
        return store_->createLabel(LabelRecord::Kind::Tag, QString::fromUtf8(name));
    }

    QList<std::int64_t> labelsOf(std::int64_t video)
    {
        return store_->videoLabels().value(video);
    }

private slots:
    void init()
    {
        for (const char* suffix : {"", "-wal", "-shm"})
        {
            QFile::remove(dir_.filePath(QStringLiteral("library.db") + QLatin1String(suffix)));
        }
        store_ = std::make_unique<LibraryStore>(
            dir_.filePath(QStringLiteral("library.db")).toStdString());
        volume_ = store_->volumeId(QStringLiteral("uuid:test"), QStringLiteral("Test"));
        store_->addRoot("/mnt/test/Videos", volume_, "Videos");
    }

    void cleanup()
    {
        store_.reset();
    }

    void newFilesBecomeVideos()
    {
        scan({file("Videos/a.mp4", "A"), file("Videos/b.mkv", "B")});
        QCOMPARE(store_->videos().size(), 2u);
    }

    void movedFileKeepsItsTags()
    {
        scan({file("Videos/a.mp4", "A")});
        const std::int64_t id = only().id;
        const std::int64_t beach = tag("beach");
        store_->setLabel({id}, beach, true);

        scan({file("Videos/2024/renamed.mp4", "A")});
        const VideoRecord moved = only();
        QCOMPARE(moved.id, id);
        QCOMPARE(moved.relPath, QByteArray("Videos/2024/renamed.mp4"));
        QCOMPARE(moved.state, LocationState::Present);
        QCOMPARE(moved.locationCount, 1); // the old place was forgotten, not just marked
        QCOMPARE(labelsOf(id), QList<std::int64_t>{beach});
    }

    void identicalCopiesAreOneVideo()
    {
        scan({file("Videos/a.mp4", "A"), file("Videos/copy of a.mp4", "A")});
        QCOMPARE(only().locationCount, 2);
    }

    void unchangedFilesAreNotReread()
    {
        scan({file("Videos/a.mp4", "A")});
        const std::int64_t id = only().id;
        scan({unchanged("Videos/a.mp4")});
        QCOMPARE(only().id, id);
        QCOMPARE(only().state, LocationState::Present);
    }

    void deletedFileLeavesTheLibraryAndItsTagsReturnWithIt()
    {
        scan({file("Videos/a.mp4", "A"), file("Videos/b.mp4", "B")});
        const std::int64_t a = store_->videos()[0].id;
        const std::int64_t b = store_->videos()[1].id;
        const std::int64_t beach = tag("beach");
        store_->setLabel({a}, beach, true);
        store_->savePosition(a, 5000);
        scan({});
        QCOMPARE(store_->videos().size(), 0u);
        QCOMPARE(store_->labels().front().count, 0);
        store_->dropMissing();

        // Back under another name.
        scan({file("Videos/back.mp4", "A")});
        QCOMPARE(only().id, a);
        QCOMPARE(only().positionMs, std::int64_t{5000});
        QCOMPARE(labelsOf(a), QList<std::int64_t>{beach});
        QCOMPARE(store_->labels().front().count, 1);

        // Of the other nothing was worth keeping, but another video doesn't get its number.
        scan({unchanged("Videos/back.mp4"), file("Videos/c.mp4", "C")});
        QCOMPARE(store_->videos().size(), 2u);
        QVERIFY(store_->videos()[1].id > b);
        // Something may still be saved for it, as when its file is deleted while it plays.
        store_->savePosition(b, 1000);
        store_->setLabel({b}, beach, true);
        QCOMPARE(store_->labels().front().count, 1);
    }

    void fileMovedToAnotherFolderStaysTheSameVideo()
    {
        scan({file("Videos/one/a.mp4", "A")});
        const std::int64_t id = only().id;
        // The folder it left is scanned first.
        scan({}, "Videos/one");
        QCOMPARE(store_->videos().size(), 0u);
        scan({file("Videos/two/a.mp4", "A")}, "Videos/two");
        store_->dropMissing();
        QCOMPARE(only().id, id);
        QCOMPARE(only().relPath, QByteArray("Videos/two/a.mp4"));
    }

    void missingVideosOfEarlierVersionsLeaveTheLibrary()
    {
        scan({file("Videos/a.mp4", "A"), file("Videos/b.mp4", "B")});
        const std::int64_t a = store_->videos()[0].id;
        store_->setLabel({a}, tag("beach"), true);
        store_->database().exec("UPDATE location SET state = 'missing'");
        LibraryStore again(dir_.path().toStdString() + "/library.db");
        QCOMPARE(again.videos().size(), 0u);
        QCOMPARE(again.videoLabels().value(a).size(), 1);
    }

    void removedVideoIsForgottenUnlessAnotherFileIsLeft()
    {
        scan({file("Videos/a.mp4", "A"), file("Videos/copy.mp4", "A"), file("Videos/b.mp4", "B")});
        QCOMPARE(store_->videos().size(), 2u);
        const std::int64_t a = store_->videos()[0].id;
        const std::int64_t b = store_->videos()[1].id;
        store_->setLabel({a, b}, tag("beach"), true);
        store_->savePosition(a, 5000);
        QList<QByteArray> gone{"Videos/a.mp4"};
        const auto isGone = [&gone](std::int64_t, const QByteArray& path)
        {
            return gone.contains(path);
        };
        store_->forgetRemoved({a, b}, isGone);
        QCOMPARE(store_->videos().size(), 2u);
        QCOMPARE(store_->videos()[0].relPath, QByteArray("Videos/copy.mp4"));
        QCOMPARE(labelsOf(a).size(), 1);

        // The last one.
        gone.append("Videos/copy.mp4");
        store_->forgetRemoved({a}, isGone);
        QCOMPARE(only().id, b);
        QCOMPARE(store_->labels().front().count, 1);

        // A copy on a drive that isn't connected still counts.
        gone.append("Videos/b.mp4");
        store_->markOffline(volume_, "Videos");
        store_->forgetRemoved({b}, isGone);
        QCOMPARE(only().state, LocationState::Offline);
    }

    void editedInPlaceCarriesTagsToNewIdentity()
    {
        scan({file("Videos/a.mp4", "A", 1)});
        const std::int64_t beach = tag("beach");
        store_->setLabel({only().id}, beach, true);
        scan({file("Videos/a.mp4", "A2", 2)});
        QCOMPARE(labelsOf(only().id), QList<std::int64_t>{beach});
    }

    void settlingFileIsKept()
    {
        scan({file("Videos/a.mp4", "A")});
        scan({ScanEntry{"Videos/a.mp4", 150, 9, {}, true}});
        QCOMPARE(only().state, LocationState::Present);
    }

    void subfolderScanLeavesTheRestAlone()
    {
        scan({file("Videos/a.mp4", "A"), file("Videos/sub/b.mp4", "B")});
        scan({}, "Videos/sub");
        QCOMPARE(only().relPath, QByteArray("Videos/a.mp4"));
    }

    void unpluggedDriveIsOffline()
    {
        scan({file("Videos/a.mp4", "A")});
        store_->markOffline(volume_, "Videos");
        QCOMPARE(only().state, LocationState::Offline);
    }

    void removingAFolderForgetsItsVideos()
    {
        scan({file("Videos/a.mp4", "A")});
        store_->removeRoot(store_->roots().front().id);
        QCOMPARE(store_->videos().size(), 0u);
        QCOMPARE(store_->roots().size(), 0u);
    }

    void nestedRootKeepsSharedLocations()
    {
        const RootRecord inner = store_->addRoot("/mnt/test/Videos/sub", volume_, "Videos/sub");
        scan({file("Videos/a.mp4", "A"), file("Videos/sub/b.mp4", "B")});
        store_->removeRoot(store_->roots().front().id); // the outer one
        QCOMPARE(store_->videos().size(), 1u);
        QCOMPARE(store_->roots().front().id, inner.id);
    }

    void changedFolderKeepsEveryVideo()
    {
        scan({file("Videos/a.mp4", "A"), file("Videos/sub/b.mp4", "B"),
              file("Videos/caf\xe9.mp4", "C")}); // not UTF-8, as names can be
        const std::int64_t tagged = store_->videos().front().id;
        store_->setLabel({tagged}, tag("kept"), true);
        std::vector<std::int64_t> before;
        for (const VideoRecord& video : store_->videos())
        {
            before.push_back(video.id);
        }

        store_->moveRoot(store_->roots().front().id, "/mnt/test/Films", volume_, "Films");
        QCOMPARE(store_->roots().front().path, QByteArray("/mnt/test/Films"));
        QCOMPARE(store_->roots().front().relPath, QByteArray("Films"));
        // The next scan finds them unchanged at their new place, without reading them.
        scan({unchanged("Films/a.mp4"), unchanged("Films/sub/b.mp4"),
              unchanged("Films/caf\xe9.mp4")},
             "Films");
        store_->dropMissing();
        const auto videos = store_->videos();
        QCOMPARE(videos.size(), 3u);
        for (std::size_t i = 0; i < videos.size(); ++i)
        {
            QCOMPARE(videos[i].id, before[i]);
            QVERIFY(videos[i].relPath.startsWith("Films/"));
            QCOMPARE(videos[i].state, LocationState::Present);
        }
        QCOMPARE(videos[2].relPath, QByteArray("Films/caf\xe9.mp4"));
        QCOMPARE(labelsOf(tagged).size(), 1);
    }

    void changedFolderOnAnotherDrive()
    {
        scan({file("Videos/a.mp4", "A")});
        const std::int64_t id = only().id;
        const std::int64_t other =
            store_->volumeId(QStringLiteral("uuid:other"), QStringLiteral("Other"));
        store_->moveRoot(store_->roots().front().id, "/media/other", other, "");
        QCOMPARE(only().volumeId, other);
        QCOMPARE(only().relPath, QByteArray("a.mp4"));
        // Copied without its time: read again, and still the same video.
        const std::int64_t next = store_->beginScan();
        store_->applyScan(other, next, {file("a.mp4", "A", 7)});
        store_->finishScan(other, "", next);
        store_->dropMissing();
        QCOMPARE(only().id, id);
    }

    void changedFolderYieldsToAKnownPlace()
    {
        // Only possible with folders inside one another, which Settings refuses.
        store_->addRoot("/mnt/test/Films", volume_, "Films");
        scan({file("Videos/a.mp4", "A")});
        scan({file("Films/more/a.mp4", "A")}, "Films");
        QCOMPARE(only().locationCount, 2);
        store_->moveRoot(store_->roots().front().id, "/mnt/test/Films/more", volume_, "Films/more");
        QCOMPARE(only().locationCount, 1);
        QCOMPARE(only().relPath, QByteArray("Films/more/a.mp4"));
    }

    void changedFolderInsideItselfMovesNothing()
    {
        scan({file("Videos/a.mp4", "A"), file("Videos/sub/b.mp4", "B")});
        store_->moveRoot(store_->roots().front().id, "/mnt/test/Videos/sub", volume_, "Videos/sub");
        // What the new folder holds was already in its place; the rest is no longer listed.
        QCOMPARE(only().relPath, QByteArray("Videos/sub/b.mp4"));
        scan({unchanged("Videos/sub/b.mp4")}, "Videos/sub");
        store_->dropMissing();
        QCOMPARE(only().relPath, QByteArray("Videos/sub/b.mp4"));
    }

    void labelNamesIgnoreCase()
    {
        QCOMPARE(tag("Beach"), tag("bEACH"));
        QVERIFY(store_->createLabel(LabelRecord::Kind::Category, QStringLiteral("beach")) !=
                tag("beach"));
    }

    void labelCountsOnlyVideosWithAPlace()
    {
        scan({file("Videos/a.mp4", "A"), file("Videos/b.mp4", "B")});
        const std::int64_t beach = tag("beach");
        QList<std::int64_t> ids;
        for (const VideoRecord& video : store_->videos())
        {
            ids.append(video.id);
        }
        store_->setLabel(ids, beach, true);
        QCOMPARE(store_->labels().front().count, 2);
        store_->setLabel({ids.front()}, beach, false);
        QCOMPARE(store_->labels().front().count, 1);
    }

    void pathsNeedNotBeUtf8()
    {
        scan({file("Videos/caf\xe9.mp4", "A")});
        QCOMPARE(only().relPath, QByteArray("Videos/caf\xe9.mp4"));
    }

    void reopensExistingLibrary()
    {
        scan({file("Videos/a.mp4", "A")});
        store_.reset();
        store_ = std::make_unique<LibraryStore>(
            dir_.filePath(QStringLiteral("library.db")).toStdString());
        QCOMPARE(store_->videos().size(), 1u);
        QVERIFY(store_->beginScan() > 1);
    }

    void refusesNewerSchema()
    {
        store_->database().setUserVersion(LibraryStore::kSchemaVersion + 1);
        store_.reset();
        QVERIFY_THROWS_EXCEPTION(
            DatabaseError, LibraryStore(dir_.filePath(QStringLiteral("library.db")).toStdString()));
    }

    void sameFolderOnAnotherDiskForgetsTheOldDisk()
    {
        LibraryStore store(dir_.filePath(QStringLiteral("newdisk.db")).toStdString());
        const std::int64_t oldDisk =
            store.volumeId(QStringLiteral("uuid:old"), QStringLiteral("old"));
        store.addRoot("/home/ed/Videos", oldDisk, "ed/Videos");
        std::int64_t scan = store.beginScan();
        store.applyScan(oldDisk, scan,
                        {ScanEntry{"ed/Videos/a.mp4", 10, 1, "A", false},
                         ScanEntry{"ed/Videos/b.mp4", 20, 1, "B", false}});
        store.finishScan(oldDisk, "ed/Videos", scan);
        const std::int64_t tagged = store.videos().front().id;
        store.setLabel({tagged}, store.createLabel(LabelRecord::Kind::Tag, QStringLiteral("t")),
                       true);

        const std::int64_t newDisk =
            store.volumeId(QStringLiteral("uuid:new"), QStringLiteral("new"));
        store.addRoot("/home/ed/Videos", newDisk, "Videos");
        scan = store.beginScan();
        store.applyScan(newDisk, scan,
                        {ScanEntry{"Videos/a.mp4", 10, 1, "A", false},
                         ScanEntry{"Videos/b.mp4", 20, 1, "B", false}});
        store.finishScan(newDisk, "Videos", scan);

        const auto videos = store.videos();
        QCOMPARE(videos.size(), 2u);
        for (const VideoRecord& video : videos)
        {
            QCOMPARE(video.volumeId, newDisk);
            QCOMPARE(video.locationCount, 1);
        }
        QCOMPARE(store.videoLabels().value(tagged).size(), 1);
        QCOMPARE(store.roots().size(), 1u);
    }

    // Version 1 of derived.db called the table media_info. Nothing may have to be indexed again.
    void derivedDataSurvivesTheRenamedTable()
    {
        const std::filesystem::path file =
            dir_.filePath(QStringLiteral("derived-v1.db")).toStdString();
        {
            DerivedStore store(file, DerivedStore::Mode::Writer);
            VideoProperties properties;
            properties.durationMs = 61000;
            properties.title = QStringLiteral("Beach");
            store.saveVideoProperties(7, properties);
            store.startStage(7, QStringLiteral("poster"), 5);
            store.finishStage(7, QStringLiteral("poster"), true, {});
        }
        const auto toVersion1 = [&file](const char* sql)
        {
            Database db(file, Database::Mode::ReadWrite);
            db.exec(sql);
            db.setUserVersion(1);
        };
        const auto check = [&file]
        {
            // Until the worker has opened it, the window finds nothing, and doesn't fail.
            QVERIFY(DerivedStore(file, DerivedStore::Mode::Reader).videoProperties().isEmpty());
            {
                DerivedStore store(file, DerivedStore::Mode::Writer);
            }
            DerivedStore store(file, DerivedStore::Mode::Reader);
            QCOMPARE(store.videoProperties().size(), 1);
            QCOMPARE(store.videoProperties().value(7).durationMs, 61000);
            QCOMPARE(store.videoProperties().value(7).title, QStringLiteral("Beach"));
            QCOMPARE(store.stage(7, QStringLiteral("poster"))->state, QStringLiteral("done"));
        };
        toVersion1("ALTER TABLE video_properties RENAME TO media_info");
        check();
        // Again, with a table left over from using this version, an older one, and this one.
        toVersion1("ALTER TABLE video_properties RENAME TO media_info;"
                   "CREATE TABLE video_properties (video_id INTEGER PRIMARY KEY)");
        check();
    }
};

QTEST_GUILESS_MAIN(TestLibraryStore)
#include "TestLibraryStore.moc"
