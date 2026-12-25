// SPDX-License-Identifier: MIT
#include "FakeTrash.hpp"
#include "TreeSnapshot.hpp"
#include "catalog/LibraryService.hpp"
#include "core/AppSettings.hpp"
#include "db/ComparisonStore.hpp"
#include "library/DuplicateChecker.hpp"
#include "library/SourceFile.hpp"
#include "ui/DuplicateFinder.hpp"

#include <QProcess>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickView>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>
#include <ctime>
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/stat.h>

using namespace fezbeky;

class TestDuplicates : public QObject
{
    Q_OBJECT

private:
    static constexpr int kMegabyte = 1024 * 1024;

    std::unique_ptr<QTemporaryDir> dir_;
    std::filesystem::path media_;
    std::unique_ptr<AppSettings> settings_;
    std::unique_ptr<LibraryService> library_;
    std::unique_ptr<DuplicateFinder> finder_;
    FakeTrash* trash_ = nullptr;

    // Rows of a list are only reachable through the items they are shown in.
    static QQuickItem* findShown(QQuickItem* parent, const QString& name)
    {
        for (QQuickItem* child : parent->childItems())
        {
            if (child->objectName() == name)
            {
                return child;
            }
            if (QQuickItem* found = findShown(child, name))
            {
                return found;
            }
        }
        return nullptr;
    }

    // Colours that stay the same from run to run: left to itself, ffmpeg picks new ones.
    static QString colours(int seed)
    {
        QString options;
        auto value = static_cast<quint32>(seed) * 2654435761U + 12345U;
        for (int i = 0; i < 8; ++i)
        {
            value = value * 1664525U + 1013904223U;
            options += QStringLiteral(":c%1=0x%2").arg(i).arg(value >> 8, 6, 16, QChar(u'0'));
        }
        return options;
    }

    void write(const char* rel, const QByteArray& bytes) const
    {
        const std::filesystem::path path = media_ / rel;
        std::filesystem::create_directories(path.parent_path());
        QFile file(QFile::decodeName(path.c_str()));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(bytes), bytes.size());
        file.close();
        const timespec old = {std::time(nullptr) - 600, 0};
        const timespec times[2] = {old, old};
        ::utimensat(AT_FDCWD, path.c_str(), times, 0);
    }

    std::filesystem::path savedFile() const
    {
        return std::filesystem::path(dir_->path().toStdString()) / "comparisons.db";
    }

    static int threadsGivingWay()
    {
        int count = 0;
        for (const auto& task : std::filesystem::directory_iterator("/proc/self/task"))
        {
            const int id = std::stoi(task.path().filename().string());
            count += ::getpriority(PRIO_PROCESS, static_cast<id_t>(id)) == 19 ? 1 : 0;
        }
        return count;
    }

    void search()
    {
        finder_->search();
        QTRY_COMPARE_WITH_TIMEOUT(finder_->state(), DuplicateFinder::State::Idle, 20000);
    }

    // The ids of one group's copies, found by the name of any of them.
    QList<int> copiesOf(const QString& name) const
    {
        for (const QVariant& group : finder_->groups())
        {
            QList<int> ids;
            bool wanted = false;
            for (const QVariant& copy : group.toMap()[QStringLiteral("copies")].toList())
            {
                ids.append(copy.toMap()[QStringLiteral("id")].toInt());
                wanted = wanted || copy.toMap()[QStringLiteral("name")].toString() == name;
            }
            if (wanted)
            {
                return ids;
            }
        }
        return {};
    }

    bool exists(const char* rel) const
    {
        return std::filesystem::exists(media_ / rel);
    }

private slots:
    void initTestCase()
    {
        QQuickStyle::setStyle(QStringLiteral("Basic"));
    }

    void init()
    {
        dir_ = std::make_unique<QTemporaryDir>();
        const std::filesystem::path folder(dir_->path().toStdString());
        media_ = folder / "media";
        std::filesystem::create_directories(folder / "thumbnails");
        std::filesystem::create_directories(folder / "trash");

        const QByteArray large(5 * kMegabyte, 'a');
        write("one/beach.mp4", large);
        write("two/beach copy.mp4", large);
        write("three/b\xc3\xa9"
              "ach #1 100%.mp4",
              large);
        // Same size and same samples, but one byte differs between them.
        QByteArray almost(6 * kMegabyte, 'b');
        write("one/almost.mp4", almost);
        almost[kMegabyte + kMegabyte / 2] = 'x';
        write("two/almost.mp4", almost);
        // One file with two names.
        write("one/linked.mp4", QByteArray(1000, 'c'));
        std::filesystem::create_hard_link(media_ / "one/linked.mp4", media_ / "two/linked.mp4");
        write("one/small.mp4", QByteArray(2000, 'd'));
        write("two/small.mp4", QByteArray(2000, 'd'));
        write("one/single.mp4", QByteArray(3000, 'e'));

        settings_ = std::make_unique<AppSettings>(folder / "settings.ini");
        library_ = std::make_unique<LibraryService>(settings_.get(),
                                                    LibraryWriter::Paths{folder / "library.db",
                                                                         folder / "derived.db",
                                                                         folder / "thumbnails"},
                                                    QStringLiteral(WORKER_PROGRAM));
        auto trash = std::make_unique<FakeTrash>(folder / "trash");
        trash_ = trash.get();
        finder_ = std::make_unique<DuplicateFinder>(library_.get(), std::move(trash),
                                                    folder / "comparisons.db");
        library_->start();
        QVERIFY(library_->addFolder(QString::fromStdString(media_.native())).isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(library_->snapshot() && library_->snapshot()->videos.size() == 5 &&
                                     !library_->busy(),
                                 20000);
    }

    void cleanup()
    {
        finder_.reset();
        library_.reset();
        settings_.reset();
        dir_.reset();
    }

    void findsOnlyTrueCopies()
    {
        const QStringList before = TreeSnapshot::take(media_);
        search();
        QCOMPARE(TreeSnapshot::take(media_), before);
        QCOMPARE(finder_->groups().size(), 2);
        QCOMPARE(copiesOf(QStringLiteral("beach.mp4")).size(), 3); // the largest saving first
        QCOMPARE(finder_->groups().first().toMap()[QStringLiteral("copies")].toList().size(), 3);
        QCOMPARE(copiesOf(QStringLiteral("small.mp4")).size(), 2);
        QVERIFY(copiesOf(QStringLiteral("almost.mp4")).isEmpty());
        QVERIFY(copiesOf(QStringLiteral("linked.mp4")).isEmpty());
        QVERIFY(finder_->message().contains(QStringLiteral("contents differ: 2")));
        QVERIFY(finder_->selected().isEmpty()); // nothing is chosen for the user
    }

    void searchingAgainShowsWhatChanged()
    {
        search();
        QCOMPARE(copiesOf(QStringLiteral("small.mp4")).size(), 2);
        QSignalSpy changed(finder_.get(), &DuplicateFinder::groupsChanged);
        search();
        QCOMPARE(finder_->groups().size(), 2);
        QVERIFY(changed.count() >= 1);

        // A third copy, and one of the beach copies deleted, outside the app.
        write("three/small.mp4", QByteArray(2000, 'd'));
        std::filesystem::remove(media_ / "two/beach copy.mp4");
        QTRY_VERIFY_WITH_TIMEOUT(library_->snapshot()->videos.size() == 5 && !library_->busy(),
                                 20000);
        QTest::qWait(3000);
        search();
        QCOMPARE(copiesOf(QStringLiteral("small.mp4")).size(), 3);
        QCOMPARE(copiesOf(QStringLiteral("beach.mp4")).size(), 2);
    }

    void renamedFolderIsFollowed_data()
    {
        QTest::addColumn<int>("how"); // 0 new path added first, 1 old removed first, 2 changed
        QTest::newRow("new path added first") << 0;
        QTest::newRow("old path removed first") << 1;
        QTest::newRow("changed in place") << 2;
    }

    void renamedFolderIsFollowed()
    {
        QFETCH(int, how);
        const auto path = [](const std::filesystem::path& folder)
        {
            return QString::fromStdString(folder.native());
        };
        const auto settle = [this]
        {
            QTest::qWait(1500);
            QTRY_VERIFY_WITH_TIMEOUT(!library_->busy(), 20000);
            QTest::qWait(1500);
            QTRY_VERIFY_WITH_TIMEOUT(!library_->busy(), 20000);
        };
        const std::filesystem::path top(dir_->path().toStdString());
        library_->removeFolder(path(media_));
        for (const char* sub : {"one", "two", "three"})
        {
            QVERIFY(library_->addFolder(path(media_ / sub)).isEmpty());
        }
        settle();
        search();
        QCOMPARE(finder_->groups().size(), 2);
        const auto ids = [this]
        {
            std::vector<std::int64_t> result;
            for (const TileData& tile : library_->snapshot()->videos)
            {
                result.push_back(tile.id);
            }
            return result;
        };
        const std::vector<std::int64_t> before = ids();

        // Renamed in the file manager, then the folders changed in Settings.
        std::filesystem::rename(media_, top / "Media");
        for (const char* sub : {"one", "two", "three"})
        {
            if (how == 2)
            {
                QCOMPARE(library_->changeFolder(path(media_ / sub), path(top / "Media" / sub)),
                         QString());
            }
            else if (how == 1)
            {
                library_->removeFolder(path(media_ / sub));
                QVERIFY(library_->addFolder(path(top / "Media" / sub)).isEmpty());
            }
            else
            {
                QVERIFY(library_->addFolder(path(top / "Media" / sub)).isEmpty());
                library_->removeFolder(path(media_ / sub));
            }
        }
        settle();
        for (const TileData& tile : library_->snapshot()->videos)
        {
            QVERIFY2(QString::fromStdString(tile.path.native()).contains(u"/Media/"),
                     qPrintable(QString::fromStdString(tile.path.native())));
        }
        if (how == 2)
        {
            QCOMPARE(ids(), before); // the same videos, with all that was made for them
            QCOMPARE(settings_->videoFolders(),
                     QStringList({path(top / "Media" / "one"), path(top / "Media" / "two"),
                                  path(top / "Media" / "three")}));
        }
        search();
        QCOMPARE(finder_->groups().size(), 2);
        media_ = top / "Media";
    }

    void folderRenamedWhileOpenWaitsForChange()
    {
        const QString one = QString::fromStdString((media_ / "one").native());
        const QString renamed = QString::fromStdString((media_ / "One").native());
        library_->removeFolder(QString::fromStdString(media_.native()));
        QTRY_VERIFY_WITH_TIMEOUT(library_->snapshot()->videos.empty(), 20000);
        QVERIFY(library_->addFolder(one).isEmpty());
        const auto allIn = [this](const QString& folder)
        {
            const auto snapshot = library_->snapshot();
            return snapshot->videos.size() == 5 &&
                   std::all_of(snapshot->videos.begin(), snapshot->videos.end(),
                               [&folder](const TileData& tile)
                               {
                                   return QString::fromStdString(tile.path.native())
                                       .startsWith(folder + u'/');
                               });
        };
        QTRY_VERIFY_WITH_TIMEOUT(allIn(one) && !library_->busy(), 20000);
        QTest::qWait(1000);
        QTRY_VERIFY_WITH_TIMEOUT(!library_->busy(), 20000);
        std::vector<std::int64_t> before;
        for (const TileData& tile : library_->snapshot()->videos)
        {
            before.push_back(tile.id);
        }

        // Renamed outside the app; the settings still name the old path. Its videos wait.
        std::filesystem::rename(media_ / "one", media_ / "One");
        QTRY_COMPARE_WITH_TIMEOUT(library_->notFound(), QStringList{one}, 20000);
        QTRY_VERIFY_WITH_TIMEOUT(library_->snapshot()->videos.size() == 5 &&
                                     library_->snapshot()->videos.front().state ==
                                         LocationState::NotFound,
                                 20000);
        QVERIFY(library_->unreachable().isEmpty()); // the drive is there
        QTest::qWait(1500);
        QCOMPARE(library_->snapshot()->videos.size(), 5u);
        for (const TileData& tile : library_->snapshot()->videos)
        {
            QCOMPARE(tile.state, LocationState::NotFound);
            QVERIFY(tile.path.empty()); // nothing to play
        }

        QCOMPARE(library_->changeFolder(one, renamed), QString());
        QTRY_VERIFY_WITH_TIMEOUT(library_->notFound().isEmpty() && !library_->busy() &&
                                     library_->snapshot()->videos.front().state ==
                                         LocationState::Present,
                                 20000);
        QTest::qWait(1000);
        QTRY_VERIFY_WITH_TIMEOUT(!library_->busy(), 20000);
        std::vector<std::int64_t> after;
        for (const TileData& tile : library_->snapshot()->videos)
        {
            after.push_back(tile.id);
            QCOMPARE(tile.state, LocationState::Present);
            QVERIFY(QString::fromStdString(tile.path.native()).startsWith(renamed + u'/'));
        }
        QCOMPARE(after, before);

        // Gone again, and this time removed: then its videos leave.
        std::filesystem::rename(media_ / "One", media_ / "ONE");
        QTRY_COMPARE_WITH_TIMEOUT(library_->notFound(), QStringList{renamed}, 20000);
        library_->removeFolder(renamed);
        QTRY_VERIFY_WITH_TIMEOUT(library_->snapshot()->videos.empty(), 20000);
    }

    void changingAFolderChecksTheNewPath()
    {
        const QString media = QString::fromStdString(media_.native());
        const QString one = QString::fromStdString((media_ / "one").native());
        QVERIFY(!library_->changeFolder(media, media).isEmpty());
        QVERIFY(!library_->changeFolder(media, QStringLiteral("relative/path")).isEmpty());
        QVERIFY(!library_->changeFolder(media, media + QStringLiteral("/nothing")).isEmpty());
        QVERIFY(!library_->changeFolder(one, media).isEmpty()); // not in the list
        // Folders inside one another are refused.
        library_->removeFolder(media);
        QVERIFY(library_->addFolder(one).isEmpty());
        const QString two = QString::fromStdString((media_ / "two").native());
        QVERIFY(library_->addFolder(two).isEmpty());
        QVERIFY(library_->changeFolder(two, media).contains(one));
        QVERIFY(library_->changeFolder(two, one).contains(QStringLiteral("already")));
        QCOMPARE(settings_->videoFolders(), QStringList({one, two}));
        // A file: URL with a trailing slash is the same folder.
        const QString three = QString::fromStdString((media_ / "three").native());
        QCOMPARE(library_->changeFolder(two, QUrl::fromLocalFile(three + u'/').toString()),
                 QString());
        QCOMPARE(settings_->videoFolders(), QStringList({one, three}));
    }

    void searchChecksTheFoldersFirst()
    {
        QSignalSpy checked(library_.get(), &LibraryService::foldersChecked);
        QSignalSpy found(library_.get(), &LibraryService::copiesFound);
        connect(library_.get(), &LibraryService::foldersChecked, this,
                [&found, &checked]
                {
                    // The files of each search are only listed after its check.
                    QCOMPARE(found.count(), checked.count() - 1);
                });
        search();
        QCOMPARE(checked.count(), 1);
        QCOMPARE(found.count(), 1);
        QCOMPARE(finder_->groups().size(), 2);

        // Stopped while the folders are checked: at once, and the check ends unnoticed.
        finder_->search();
        QCOMPARE(finder_->step(), QStringLiteral("Checking the video folders"));
        finder_->cancel();
        QCOMPARE(finder_->state(), DuplicateFinder::State::Idle);
        QVERIFY(finder_->message().contains(QStringLiteral("stopped")));
        QCOMPARE(checked.count(), 1);
        QTRY_COMPARE_WITH_TIMEOUT(checked.count(), 2, 20000);
        QTest::qWait(200);
        QCOMPARE(found.count(), 1);
        QCOMPARE(finder_->state(), DuplicateFinder::State::Idle);
    }

    void oneCopyAlwaysStays()
    {
        search();
        const QList<int> ids = copiesOf(QStringLiteral("beach.mp4"));
        for (const int id : ids)
        {
            finder_->setSelected(id, true);
        }
        QCOMPARE(finder_->selected().size(), 2);
        finder_->selectExtras();
        QCOMPARE(finder_->selected().size(), 3);
        QVERIFY(!finder_->selected().contains(ids.first()));
        finder_->moveSelectedToTrash();
        QTRY_COMPARE(finder_->state(), DuplicateFinder::State::Idle);
        QCOMPARE(trash_->requests.size(), 1u);
        QVERIFY(finder_->groups().isEmpty());
        QVERIFY(finder_->message().startsWith(QStringLiteral("3 files were moved")));
        // Each video is still in the library, and a new search finds nothing more.
        QTRY_VERIFY_WITH_TIMEOUT(!library_->busy(), 10000);
        QCOMPARE(library_->snapshot()->videos.size(), 5u);
        for (const TileData& tile : library_->snapshot()->videos)
        {
            QCOMPARE(tile.state, LocationState::Present);
            QVERIFY(std::filesystem::exists(tile.path));
        }
        search();
        QCOMPARE(finder_->summary(), QStringLiteral("No duplicates."));
    }

    void changedFilesAreNotMoved_data()
    {
        QTest::addColumn<bool>("kept");
        QTest::newRow("the one to keep is gone") << true;
        QTest::newRow("the one to move was edited") << false;
    }

    void changedFilesAreNotMoved()
    {
        QFETCH(bool, kept);
        search();
        const QList<int> ids = copiesOf(QStringLiteral("small.mp4"));
        finder_->setSelected(ids.last(), true);
        const QStringList chosen = finder_->selectedPaths();
        QCOMPARE(chosen.size(), 1);
        const bool second = chosen.first().contains(QStringLiteral("/two/"));
        const char* victim = second == kept ? "one/small.mp4" : "two/small.mp4";
        if (kept)
        {
            std::filesystem::remove(media_ / victim);
        }
        else
        {
            write(victim, QByteArray(2001, 'z'));
        }
        finder_->moveSelectedToTrash();
        QCOMPARE(finder_->state(), DuplicateFinder::State::Idle);
        QVERIFY(trash_->requests.empty());
        QVERIFY(finder_->message().startsWith(QStringLiteral("Nothing was moved")));
    }

    void problemsAreReported()
    {
        search();
        finder_->selectExtras();
        trash_->broken = true;
        finder_->moveSelectedToTrash();
        QTRY_COMPARE(finder_->state(), DuplicateFinder::State::Idle);
        QVERIFY(finder_->message().contains(QStringLiteral("no file manager")));
        QCOMPARE(finder_->groups().size(), 2);

        trash_->broken = false;
        trash_->stuck = trash_->requests.front().front();
        finder_->setMoveTimeout(600);
        finder_->moveSelectedToTrash();
        QTRY_COMPARE(finder_->state(), DuplicateFinder::State::Idle);
        QVERIFY2(finder_->message().contains(QStringLiteral("2 files were moved")) &&
                     finder_->message().contains(QStringLiteral("Still in place: 1")),
                 qPrintable(finder_->message()));
        QCOMPARE(finder_->groups().size(), 1);
    }

    void everyCopyPlaysItsOwnFile()
    {
        search();
        QSignalSpy played(finder_.get(), &DuplicateFinder::playRequested);
        QSet<QString> files;
        const QList<int> ids = copiesOf(QStringLiteral("beach.mp4"));
        for (const int id : ids)
        {
            finder_->play(id);
            files.insert(
                QString::fromStdString(played.last()[0].value<std::filesystem::path>().native()));
        }
        QCOMPARE(played.count(), 3);
        QCOMPARE(files.size(), 3);
        std::filesystem::remove(media_ / "one/beach.mp4");
        for (const int id : ids)
        {
            finder_->play(id);
        }
        QCOMPARE(played.count(), 5);
        QVERIFY(finder_->message().contains(QStringLiteral("one/beach.mp4")));
    }

    void versionsOfAVideoAreFoundByPercentage()
    {
        std::filesystem::create_directories(media_ / "films");
        const auto ffmpeg = [](const QStringList& arguments)
        {
            return QProcess::execute(QStringLiteral("ffmpeg"),
                                     QStringList{QStringLiteral("-v"), QStringLiteral("error")} +
                                         arguments) == 0;
        };
        const auto film = [&](const char* name, int seed)
        {
            QStringList arguments;
            QString joined;
            for (int scene = 0; scene < 8; ++scene)
            {
                arguments << QStringLiteral("-f") << QStringLiteral("lavfi") << QStringLiteral("-i")
                          << QStringLiteral("gradients=s=320x180:rate=10:speed=0.01:n=%1:seed=%2:"
                                            "duration=%3")
                                     .arg(3 + scene % 5)
                                     .arg(seed + scene)
                                     .arg(5 + scene % 3 * 3) +
                                 colours(seed + scene);
                joined += QStringLiteral("[%1:v]").arg(scene);
            }
            return ffmpeg(arguments + QStringList{QStringLiteral("-filter_complex"),
                                                  joined + QStringLiteral("concat=n=8:v=1"),
                                                  QStringLiteral("-pix_fmt"),
                                                  QStringLiteral("yuv420p"),
                                                  QString::fromStdString(media_ / "films" / name)});
        };
        const QString original = QString::fromStdString(media_ / "films/original.mp4");
        QVERIFY(film("original.mp4", 1));
        QVERIFY(film("unrelated.mp4", 500));
        QVERIFY(ffmpeg({QStringLiteral("-i"), original, QStringLiteral("-vf"),
                        QStringLiteral("scale=160:90"),
                        QString::fromStdString(media_ / "films/shrunk.mkv")}));
        // Nothing changes in these, so the app can't tell whether they are the same.
        QVERIFY(ffmpeg({QStringLiteral("-i"), original, QStringLiteral("-vf"),
                        QStringLiteral("trim=end_frame=1,loop=300:1:0,setpts=N/10/TB"),
                        QString::fromStdString(media_ / "films/still.mp4")}));
        QVERIFY(ffmpeg({QStringLiteral("-i"), QString::fromStdString(media_ / "films/still.mp4"),
                        QStringLiteral("-vf"), QStringLiteral("scale=160:90"),
                        QString::fromStdString(media_ / "films/still-small.mp4")}));
        // All of its pictures, but only half of them from the original.
        QVERIFY(ffmpeg({QStringLiteral("-i"), original, QStringLiteral("-i"),
                        QString::fromStdString(media_ / "films/unrelated.mp4"),
                        QStringLiteral("-filter_complex"),
                        QStringLiteral("[0:v]trim=0:39,setpts=PTS-STARTPTS[a];[1:v]trim=0:20,"
                                       "setpts=PTS-STARTPTS[b];[a][b]concat=n=2:v=1"),
                        QString::fromStdString(media_ / "films/mixed.mp4")}));
        for (const auto& entry : std::filesystem::directory_iterator(media_ / "films"))
        {
            const timespec old = {std::time(nullptr) - 600, 0};
            const timespec times[2] = {old, old};
            ::utimensat(AT_FDCWD, entry.path().c_str(), times, 0);
        }
        QSignalSpy stripped(library_.get(), &LibraryService::stripReady);
        library_->rescanNow();
        QTRY_COMPARE_WITH_TIMEOUT(stripped.count(), 6, 60000);
        std::int64_t small = 0;
        QTRY_VERIFY_WITH_TIMEOUT(
            std::all_of(library_->snapshot()->videos.begin(), library_->snapshot()->videos.end(),
                        [&small](const TileData& tile)
                        {
                            small = tile.title == u"shrunk" ? tile.id : small;
                            return tile.path.string().find("/films/") == std::string::npos ||
                                   (tile.durationMs > 0 && tile.width > 0);
                        }) &&
                small != 0,
            10000);

        const QStringList before = TreeSnapshot::take(media_);
        finder_->search();
        QTRY_COMPARE_WITH_TIMEOUT(finder_->state(), DuplicateFinder::State::Idle, 60000);
        QCOMPARE(TreeSnapshot::take(media_), before);
        QCOMPARE(finder_->alike(), 80);
        const QList<int> versions = copiesOf(QStringLiteral("shrunk.mkv"));
        QCOMPARE(versions.size(), 2);
        QCOMPARE(copiesOf(QStringLiteral("original.mp4")), versions); // the sharper one first
        QVERIFY(copiesOf(QStringLiteral("unrelated.mp4")).isEmpty());
        QVERIFY(copiesOf(QStringLiteral("mixed.mp4")).isEmpty());
        QCOMPARE(copiesOf(QStringLiteral("beach.mp4")).size(), 3); // identical files as before
        const QList<int> stills = copiesOf(QStringLiteral("still-small.mp4"));
        QCOMPARE(stills.size(), 2);
        QCOMPARE(copiesOf(QStringLiteral("still.mp4")), stills);
        for (const QVariant& group : finder_->groups())
        {
            const QVariantMap last = group.toMap()["copies"].toList().last().toMap();
            QCOMPARE(last["match"].toString() == u"Might be alike", last["id"] == stills.last());
        }

        // Searching again after a restart doesn't look at the videos again.
        {
            QSignalSpy looked(library_.get(), &LibraryService::looked);
            DuplicateFinder next(library_.get(), std::make_unique<FileTrash>(), savedFile());
            next.search();
            QTRY_COMPARE_WITH_TIMEOUT(next.state(), DuplicateFinder::State::Idle, 60000);
            QCOMPARE(next.groups().size(), finder_->groups().size());
            QCOMPARE(next.summary(), finder_->summary());
            QCOMPARE(looked.count(), 0);
        }

        finder_->selectExtras(); // identical files only
        QCOMPARE(finder_->selected().size(), 3);
        QVERIFY(!finder_->selected().contains(versions.last()));
        QCOMPARE(finder_->selectedAlike(), 0);
        finder_->setAlike(50);
        QVERIFY(finder_->selected().isEmpty()); // to be judged again
        QCOMPARE(copiesOf(QStringLiteral("mixed.mp4")).size(), 3);
        finder_->setAlike(100);
        QVERIFY(copiesOf(QStringLiteral("shrunk.mkv")).isEmpty());
        QCOMPARE(finder_->groups().size(), 2);
        finder_->setAlike(80);

        // Its tags go to the version that stays.
        library_->createLabel(0, QStringLiteral("holiday"), {static_cast<qint64>(small)});
        QTRY_COMPARE(library_->labels().size(), 1);
        finder_->setSelected(versions.last(), true);
        QCOMPARE(finder_->selectedAlike(), 1);
        const std::size_t videos = library_->snapshot()->videos.size();
        const std::filesystem::path thumbnail =
            library_->thumbnailFolder() / (std::to_string(small) + ".webp");
        QVERIFY(std::filesystem::exists(thumbnail));
        finder_->moveSelectedToTrash();
        QTRY_COMPARE(finder_->state(), DuplicateFinder::State::Idle);
        QVERIFY(!exists("films/shrunk.mkv") && exists("films/original.mp4"));
        QTRY_VERIFY(std::any_of(library_->snapshot()->videos.begin(),
                                library_->snapshot()->videos.end(),
                                [](const TileData& tile)
                                {
                                    return tile.title == u"original" && tile.labelIds.size() == 1;
                                }));
        QVERIFY(copiesOf(QStringLiteral("original.mp4")).isEmpty());
        // The moved one has left the library, its count and its thumbnail, also after the next
        // scan.
        QTRY_COMPARE(library_->snapshot()->videos.size(), videos - 1);
        QCOMPARE(library_->labels().first().toMap()["count"].toInt(), 1);
        QTRY_VERIFY_WITH_TIMEOUT(!std::filesystem::exists(thumbnail), 20000);
        QTRY_VERIFY_WITH_TIMEOUT(!library_->busy(), 20000);
        QCOMPARE(library_->snapshot()->videos.size(), videos - 1);

        // Put back from the Trash, it gets its thumbnail and its tag again.
        // The only file in there, under a number.
        const std::filesystem::path trash =
            std::filesystem::path(dir_->path().toStdString()) / "trash";
        std::filesystem::rename(std::filesystem::directory_iterator(trash)->path(),
                                media_ / "films/shrunk.mkv");
        library_->rescanNow();
        QTRY_VERIFY_WITH_TIMEOUT(std::any_of(library_->snapshot()->videos.begin(),
                                             library_->snapshot()->videos.end(),
                                             [](const TileData& tile)
                                             {
                                                 return tile.title == u"shrunk" && tile.hasPoster &&
                                                        tile.labelIds.size() == 1;
                                             }),
                                 20000);
    }

    void searchWaitsWhilePaused()
    {
        QSignalSpy finished(finder_.get(), &DuplicateFinder::searchFinished);
        finder_->setPaused(true);
        finder_->search();
        // The thread it runs on gives way to everything else, and only that one.
        QTRY_COMPARE(threadsGivingWay(), 1);
        QTest::qWait(400);
        QCOMPARE(finder_->state(), DuplicateFinder::State::Searching);
        finder_->setPaused(false);
        QTRY_COMPARE_WITH_TIMEOUT(finder_->state(), DuplicateFinder::State::Idle, 20000);
        QCOMPARE(finished.count(), 1);
        QCOMPARE(finder_->groups().size(), 2);

        finder_->setPaused(true);
        finder_->search();
        finder_->cancel();
        QTRY_COMPARE(finder_->state(), DuplicateFinder::State::Idle);
        QCOMPARE(finished.count(), 1);
    }

    void savedHashesAreUsedOnlyForTheSameFile()
    {
        const std::filesystem::path a = media_ / "one/beach.mp4";
        const QByteArray hash("hash");
        ComparisonStore::Pair pair{1, 100, 2, 200};
        {
            ComparisonStore store(savedFile(), 1);
            store.saveDigest(a, 10, 20, hash);
            store.saveDigest(media_ / "one/deleted.mp4", 10, 20, hash);
            store.saveDigest(media_ / "unplugged/film.mp4", 10, 20, hash);
            store.savePercentage(pair, 90);
            store.savePercentage({1, 100, 3, 300}, 70);
        }
        ComparisonStore store(savedFile(), 1);
        QCOMPARE(store.digest(a, 10, 20), hash);
        QVERIFY(store.digest(a, 11, 20).isEmpty());
        QVERIFY(store.digest(a, 10, 21).isEmpty());
        QCOMPARE(store.percentages().size(), 2u);
        store.prune(
            [](std::int64_t id)
            {
                return id == 3 ? 301 : id * 100; // the third was made again
            });
        QCOMPARE(store.percentages(), (std::map<ComparisonStore::Pair, int>{{pair, 90}}));
        QCOMPARE(store.digest(a, 10, 20), hash);
        QVERIFY(store.digest(media_ / "one/deleted.mp4", 10, 20).isEmpty());
        QCOMPARE(store.digest(media_ / "unplugged/film.mp4", 10, 20), hash);
        // Another way of comparing makes the percentages worthless, but not the hashes.
        ComparisonStore later(savedFile(), 2);
        QVERIFY(later.percentages().empty());
        QCOMPARE(later.digest(a, 10, 20), hash);
    }

    void damagedSavedResultsAreReplaced()
    {
        QFile file(QFile::decodeName(savedFile().c_str()));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QByteArray(20000, 'x'));
        file.close();
        search();
        QCOMPARE(finder_->groups().size(), 2);
        ComparisonStore store(savedFile(), StripComparer::kRevision);
        const DuplicateChecker::Copy copy{media_ / "one/beach.mp4", 5 * kMegabyte,
                                          SourceFile::stat(media_ / "one/beach.mp4")->mtimeNs};
        QVERIFY(!store.digest(copy.path, copy.size, copy.mtimeNs).isEmpty());
    }

    void searchCanBeStopped()
    {
        finder_->search();
        finder_->cancel();
        QCOMPARE(finder_->state(), DuplicateFinder::State::Idle);
        QVERIFY(finder_->message().startsWith(QStringLiteral("The search was stopped.")));
        search(); // while the folders are still checked for the first one
        QCOMPARE(finder_->groups().size(), 2);
    }

    void aRestoreClearsTheResults_data()
    {
        QTest::addColumn<int>("when"); // 0 after a search, 1 during one, 2 while moving files
        QTest::newRow("after a search") << 0;
        QTest::newRow("during a search") << 1;
        QTest::newRow("while files are moved") << 2;
    }

    // In the restored library the same number can mean another video, so nothing found before may
    // be used on it.
    void aRestoreClearsTheResults()
    {
        QFETCH(int, when);
        const QString backup = dir_->filePath(QStringLiteral("backup.db"));
        QSignalSpy backedUp(library_->backup(), &LibraryBackup::finished);
        library_->backup()->backUp(backup, false);
        QTRY_COMPARE_WITH_TIMEOUT(backedUp.count(), 1, 20000);
        QVERIFY2(backedUp[0][0].toBool(), qPrintable(backedUp[0][1].toString()));
        QSignalSpy inspected(library_->backup(), &LibraryBackup::inspected);
        library_->backup()->inspect(backup);
        QTRY_COMPARE_WITH_TIMEOUT(inspected.count(), 1, 20000);
        QVERIFY(inspected[0][0].toMap()[QStringLiteral("ok")].toBool());

        if (when == 1)
        {
            finder_->setPaused(true);
            finder_->search();
            QTRY_COMPARE(threadsGivingWay(), 1); // past the folders, and comparing
        }
        else
        {
            search();
            QCOMPARE(finder_->groups().size(), 2);
            finder_->setSelected(copiesOf(QStringLiteral("beach.mp4")).last(), true);
            QCOMPARE(finder_->selected().size(), 1);
        }
        if (when == 2)
        {
            finder_->moveSelectedToTrash();
            QCOMPARE(finder_->state(), DuplicateFinder::State::Moving);
        }

        QSignalSpy restored(library_->backup(), &LibraryBackup::restoreFinished);
        library_->backup()->restore();
        QVERIFY(finder_->groups().isEmpty()); // at once, before the library is replaced
        QVERIFY(finder_->selected().isEmpty());
        QVERIFY(finder_->summary().isEmpty());
        finder_->setPaused(false);
        QTRY_COMPARE_WITH_TIMEOUT(restored.count(), 1, 20000);
        QVERIFY2(restored[0][0].toBool(), qPrintable(restored[0][1].toString()));
        QTRY_COMPARE_WITH_TIMEOUT(library_->snapshot()->generation, 1, 20000);
        QTRY_COMPARE_WITH_TIMEOUT(finder_->state(), DuplicateFinder::State::Idle, 20000);
        QVERIFY(finder_->groups().isEmpty()); // nothing late came in either
        QVERIFY(finder_->summary().isEmpty());

        search();
        QCOMPARE(finder_->groups().size(), 2);
        QCOMPARE(copiesOf(QStringLiteral("beach.mp4")).size(), when == 2 ? 2 : 3);
    }

    void addressesKeepUnusualNames()
    {
        QCOMPARE(FileTrash::uri("/a b/100% #1?\xff.mp4"),
                 QByteArray("file:///a%20b/100%25%20%231%3F%FF.mp4"));
    }

    // With the real Files app, when a desktop session made for this test provides one. It isn't run
    // by default, because it would use the real Trash.
    void realFileManagerMovesToTrash()
    {
        if (!qEnvironmentVariableIsSet("FEZBEKY_TEST_FILE_MANAGER"))
        {
            QSKIP("FEZBEKY_TEST_FILE_MANAGER is not set");
        }
        const std::filesystem::path file = media_ / "three/b\xc3\xa9"
                                                    "ach #1 100%.mp4";
        QVERIFY(std::filesystem::exists(file));
        FileTrash trash;
        QSignalSpy asked(&trash, &FileTrash::asked);
        trash.request({file});
        QTRY_COMPARE_WITH_TIMEOUT(asked.count(), 1, 25000);
        QVERIFY2(asked[0][0].toBool(), qPrintable(asked[0][1].toString()));
        QTRY_VERIFY_WITH_TIMEOUT(!std::filesystem::exists(file), 10000);
        QVERIFY(exists("one/beach.mp4"));
    }

    // Found on 2026-12-24: after files were moved, the list was back at its top, and the place in
    // it had to be found again.
    void theListKeepsItsPlace()
    {
        for (int i = 0; i < 12; ++i)
        {
            const QByteArray bytes(400'000 - i * 1000, static_cast<char>('A' + i));
            for (const char* folder : {"one", "two", "three"})
            {
                write(
                    qPrintable(QStringLiteral("%1/many %2.mp4").arg(QLatin1String(folder)).arg(i)),
                    bytes);
            }
        }
        library_->rescanNow();
        QTRY_VERIFY_WITH_TIMEOUT(library_->snapshot()->videos.size() == 17 && !library_->busy(),
                                 20000);
        QQuickView view;
        view.setResizeMode(QQuickView::SizeRootObjectToView);
        view.resize(1100, 700);
        view.setInitialProperties({{QStringLiteral("finder"), QVariant::fromValue(finder_.get())}});
        view.loadFromModule("Fezbeky", "DuplicatesView");
        QCOMPARE(view.status(), QQuickView::Ready);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        search();
        QCOMPARE(finder_->groups().size(), 14);
        QQuickItem* list = findShown(view.rootObject(), QStringLiteral("groups"));
        QVERIFY(list);
        // The mouse's back button does the same as the arrow, over the list as well.
        QSignalSpy closed(view.rootObject(), SIGNAL(closed()));
        QTest::mouseClick(&view, Qt::BackButton, {},
                          list->mapToScene(list->boundingRect().center()).toPoint());
        QCOMPARE(closed.count(), 1);

        const auto fromTop = [list]
        {
            return list->property("contentY").toDouble() - list->property("originY").toDouble();
        };
        // The group at the upper edge of the list, and how far it is scrolled out of it.
        const auto place = [list]
        {
            const double top = list->property("contentY").toDouble() + 12;
            QQuickItem* group = nullptr;
            QMetaObject::invokeMethod(list, "itemAt", Q_RETURN_ARG(QQuickItem*, group),
                                      Q_ARG(qreal, 10), Q_ARG(qreal, top));
            return group == nullptr ? QString()
                                    : QStringLiteral("%1, %2")
                                          .arg(group->property("modelData")
                                                   .toMap()[QStringLiteral("title")]
                                                   .toString())
                                          .arg(qRound(top - group->y()));
        };
        const auto moveOneOf = [this](const QString& name, int files)
        {
            const QList<int> copies = copiesOf(name);
            for (int i = 0; i < files; ++i)
            {
                finder_->setSelected(copies[copies.size() - 1 - i], true);
            }
            finder_->moveSelectedToTrash();
        };
        QTRY_VERIFY(list->property("contentHeight").toDouble() > 2500);
        QVERIFY(list->setProperty("contentY", list->property("originY").toDouble() + 1300));
        QTRY_VERIFY(!place().isEmpty());
        const QString before = place();

        // A group further down that stays, with one file fewer.
        moveOneOf(QStringLiteral("many 9.mp4"), 1);
        QTRY_COMPARE(copiesOf(QStringLiteral("many 9.mp4")).size(), 2);
        QTest::qWait(100);
        QCOMPARE(place(), before);

        // One above that goes altogether.
        moveOneOf(QStringLiteral("many 1.mp4"), 2);
        QTRY_VERIFY(copiesOf(QStringLiteral("many 1.mp4")).isEmpty());
        QTest::qWait(100);
        QCOMPARE(place(), before);

        // One file of the group at the edge: it frees less now, so it is listed further down. The
        // list doesn't follow it, and the next group stays where it is on the screen.
        const auto onScreen = [&list](const QString& title)
        {
            for (const QQuickItem* group :
                 list->property("contentItem").value<QQuickItem*>()->childItems())
            {
                if (group->isVisible() &&
                    group->property("modelData").toMap()[QStringLiteral("title")] == title)
                {
                    return qRound(group->y() - list->property("contentY").toDouble());
                }
            }
            return -10'000;
        };
        QCOMPARE(before.section(u',', 0, 0), QStringLiteral("many 4"));
        const int next = onScreen(QStringLiteral("many 5"));
        QVERIFY(next > 0);
        moveOneOf(QStringLiteral("many 4.mp4"), 1);
        QTRY_COMPARE(copiesOf(QStringLiteral("many 4.mp4")).size(), 2);
        QTest::qWait(100);
        QCOMPARE(onScreen(QStringLiteral("many 5")), next);

        // At the top it stays at the top.
        QVERIFY(list->setProperty("contentY", list->property("originY")));
        moveOneOf(QStringLiteral("beach.mp4"), 1);
        QTRY_COMPARE(copiesOf(QStringLiteral("beach.mp4")).size(), 2);
        QTest::qWait(100);
        QCOMPARE(fromTop(), 0.0);
        QVERIFY(list->setProperty("contentY", list->property("originY").toDouble() + 700));

        // A new search starts at the top.
        search();
        QTest::qWait(100);
        QCOMPARE(fromTop(), 0.0);
    }

    // Found on 2026-12-24: part of a name such as "<b>" was missing in the message, and one single
    // file was "1 of them".
    void namesAndNumbersAreShownRight()
    {
        QQuickView view;
        view.setInitialProperties({{QStringLiteral("finder"), QVariant::fromValue(finder_.get())}});
        view.loadFromModule("Fezbeky", "DuplicatesView");
        QCOMPARE(view.status(), QQuickView::Ready);
        const auto* message = view.rootObject()->findChild<QObject*>(QStringLiteral("message"));
        QVERIFY(message);
        QCOMPARE(message->property("textFormat").toInt(), static_cast<int>(Qt::PlainText));

        auto* confirm = view.rootObject()->findChild<QObject*>(QStringLiteral("confirm"));
        QVERIFY(confirm);
        const auto* warning = confirm->findChild<QObject*>(QStringLiteral("alikeWarning"));
        QVERIFY(warning);
        QVERIFY(confirm->setProperty("alike", 1));
        QVERIFY(confirm->setProperty("paths", QStringList{QStringLiteral("/a")}));
        QVERIFY(warning->property("text").toString().startsWith(QStringLiteral("It is not")));
        QVERIFY(
            confirm->setProperty("paths", QStringList{QStringLiteral("/a"), QStringLiteral("/b")}));
        QVERIFY(warning->property("text").toString().startsWith(QStringLiteral("1 of them is")));
    }

    void nothingMovesWithoutConfirming()
    {
        QQuickView view;
        view.setResizeMode(QQuickView::SizeRootObjectToView);
        view.resize(1100, 700);
        view.setInitialProperties({{QStringLiteral("finder"), QVariant::fromValue(finder_.get())}});
        view.loadFromModule("Fezbeky", "DuplicatesView");
        QCOMPARE(view.status(), QQuickView::Ready);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        auto* confirm = view.rootObject()->findChild<QObject*>(QStringLiteral("confirm"));
        QVERIFY(confirm);
        const auto item = [&](const char* name)
        {
            QQuickItem* found = findShown(view.rootObject(), QLatin1String(name));
            return found != nullptr ? found : confirm->findChild<QQuickItem*>(QLatin1String(name));
        };
        const auto click = [&](const char* name)
        {
            QQuickItem* target = item(name);
            QVERIFY2(target, name);
            const QPointF middle(target->width() / 2, target->height() / 2);
            QTest::mouseClick(&view, Qt::LeftButton, {}, target->mapToScene(middle).toPoint());
        };
        const auto opened = [&]
        {
            return confirm->property("opened").toBool();
        };
        const QStringList before = TreeSnapshot::take(media_);

        click("searchButton");
        QTRY_COMPARE(finder_->groups().size(), 2);
        QVERIFY(!item("trashButton")->isEnabled());
        QTRY_VERIFY(item("extrasButton")->isVisible());
        QTest::qWait(50); // the buttons take their places
        click("copy");
        QCOMPARE(finder_->selected().size(), 1);
        click("copy");
        QVERIFY(finder_->selected().isEmpty());
        click("extrasButton");
        QCOMPARE(finder_->selected().size(), 3);
        QSignalSpy played(finder_.get(), &DuplicateFinder::playRequested);
        click("playCopy");
        QCOMPARE(played.count(), 1);
        QCOMPARE(finder_->selected().size(), 3); // the ticks stay

        click("trashButton");
        QTRY_VERIFY(opened());
        QCOMPARE(confirm->property("title").toString(), QStringLiteral("Are you sure?"));
        QCOMPARE(confirm->property("paths").toStringList().size(), 3);
        click("cancelButton");
        QTRY_VERIFY(!confirm->property("visible").toBool());
        for (const Qt::Key key : {Qt::Key_Return, Qt::Key_Space, Qt::Key_Escape})
        {
            click("trashButton");
            QTRY_VERIFY(opened());
            QTest::keyClick(&view, key);
            QTest::qWait(50);
            if (opened())
            {
                click("cancelButton");
            }
            QTRY_VERIFY(!confirm->property("visible").toBool());
        }
        QVERIFY(trash_->requests.empty());
        QCOMPARE(TreeSnapshot::take(media_), before);

        click("trashButton");
        QTRY_VERIFY(opened());
        click("confirmButton");
        QTRY_VERIFY(finder_->groups().isEmpty());
        QCOMPARE(trash_->requests.size(), 1u);
        QCOMPARE(trash_->requests.front().size(), 3u);
        QVERIFY(exists("one/single.mp4"));
        QVERIFY(exists("one/almost.mp4") && exists("two/almost.mp4"));
    }
};

QTEST_MAIN(TestDuplicates)
#include "TestDuplicates.moc"
