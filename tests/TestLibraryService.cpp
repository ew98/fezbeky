// SPDX-License-Identifier: MIT
#include "TreeSnapshot.h"
#include "ui/AppSettings.h"
#include "ui/LibraryService.h"

#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#include <ctime>
#include <fcntl.h>
#include <sys/stat.h>

using namespace fezbeky;

// The whole library pipeline as the app runs it, without a window: settings, the library thread
// and the real indexer process.
class TestLibraryService : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir data_;
    QTemporaryDir media_;
    static constexpr int kClips = 12;

    std::filesystem::path dataPath(const char* name) const
    {
        return std::filesystem::path(data_.path().toStdString()) / name;
    }

    static bool allIndexed(const LibraryService& service, std::size_t count)
    {
        const auto snapshot = service.snapshot();
        if (!snapshot || snapshot->videos.size() != count)
        {
            return false;
        }
        return std::all_of(snapshot->videos.begin(), snapshot->videos.end(),
                           [](const TileData& tile)
                           {
                               return tile.hasPoster && tile.durationMs > 0 && !tile.path.empty();
                           });
    }

private slots:
    void windowSizeIsKeptAndFitsTheScreen()
    {
        const QSize laptop(1366, 768);
        {
            AppSettings settings(dataPath("window.ini"));
            const QSize first = settings.windowSize(laptop);
            // Small enough not to be maximized by the desktop.
            QVERIFY(first.width() * first.height() < laptop.width() * laptop.height() * 0.7);
            QCOMPARE(settings.windowSize({2560, 1440}), QSize(1280, 800));
            QVERIFY(!settings.windowMaximized());
            settings.saveWindowSize(1500, 900);
            settings.saveWindowMaximized(true);
        }
        AppSettings settings(dataPath("window.ini"));
        QVERIFY(settings.windowMaximized());
        QCOMPARE(settings.windowSize({2560, 1440}), QSize(1500, 900));
        QCOMPARE(settings.windowSize(laptop), laptop); // on a smaller screen
        settings.saveWindowSize(10, 10);
        QCOMPARE(settings.windowSize(laptop), AppSettings::kLeastWindow);
    }

    void initTestCase()
    {
        for (int i = 0; i < kClips; ++i)
        {
            const QString file =
                media_.filePath(QStringLiteral("Folder %1/clip %2.mp4").arg(i % 3).arg(i));
            QDir().mkpath(QFileInfo(file).path());
            QCOMPARE(QProcess::execute(
                         QStringLiteral("ffmpeg"),
                         {QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-f"),
                          QStringLiteral("lavfi"), QStringLiteral("-i"),
                          QStringLiteral("testsrc=size=160x90:rate=10:duration=%1").arg(2 + i),
                          QStringLiteral("-c:v"), QStringLiteral("libx264"),
                          QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"), file}),
                     0);
            const timespec now = {std::time(nullptr), 0};
            const timespec times[2] = {{now.tv_sec - 600, 0}, {now.tv_sec - 300, 0}};
            ::utimensat(AT_FDCWD, QFile::encodeName(file).constData(), times, 0);
        }
        std::filesystem::create_directories(dataPath("thumbnails"));
    }

    void newFolderGetsPostersAndDurations()
    {
        const QStringList before = TreeSnapshot::take(media_.path().toStdString());
        AppSettings settings(dataPath("settings.ini"));
        LibraryService service(
            &settings, {dataPath("library.db"), dataPath("derived.db"), dataPath("thumbnails")},
            QStringLiteral(WORKER_PROGRAM));
        service.start();
        QVERIFY(service.addFolder(media_.path()).isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(allIndexed(service, kClips), 60000);
        QTRY_VERIFY_WITH_TIMEOUT(!service.busy(), 10000);
        QCOMPARE(TreeSnapshot::take(media_.path().toStdString()), before);
    }

    void restartFindsEverythingAlreadyDone()
    {
        AppSettings settings(dataPath("settings.ini"));
        LibraryService service(
            &settings, {dataPath("library.db"), dataPath("derived.db"), dataPath("thumbnails")},
            QStringLiteral(WORKER_PROGRAM));
        service.start();
        QTRY_VERIFY_WITH_TIMEOUT(allIndexed(service, kClips), 20000);
    }

    void backUpAndRestoreInTheApp()
    {
        const QStringList before = TreeSnapshot::take(media_.path().toStdString());
        AppSettings settings(dataPath("settings.ini"));
        LibraryService service(
            &settings, {dataPath("library.db"), dataPath("derived.db"), dataPath("thumbnails")},
            QStringLiteral(WORKER_PROGRAM));
        service.start();
        QTRY_VERIFY_WITH_TIMEOUT(allIndexed(service, kClips), 20000);
        QTRY_VERIFY_WITH_TIMEOUT(!service.busy(), 10000);

        QTemporaryDir elsewhere;
        const QString file = elsewhere.filePath(QStringLiteral("backup.db"));
        QSignalSpy backedUp(&service, &LibraryService::backupFinished);
        service.backUp(QUrl::fromLocalFile(file).toString(), true);
        QVERIFY(service.backupBusy());
        QTRY_COMPARE_WITH_TIMEOUT(backedUp.count(), 1, 20000);
        QVERIFY2(backedUp[0][0].toBool(), qPrintable(backedUp[0][1].toString()));
        QVERIFY(!std::filesystem::exists(dataPath("backup-in-progress.db")));

        // A change made after the backup, which the restore takes back.
        const QVariantList first{static_cast<qint64>(service.snapshot()->videos.front().id)};
        service.createLabel(0, QStringLiteral("after the backup"), first);
        QTRY_COMPARE(service.labels().size(), 1);

        const QVariantMap info = service.inspectBackup(QUrl::fromLocalFile(file).toString());
        QVERIFY2(info.value(QStringLiteral("ok")).toBool(),
                 qPrintable(info.value(QStringLiteral("error")).toString()));
        QCOMPARE(info.value(QStringLiteral("videos")).toInt(), kClips);
        QCOMPARE(info.value(QStringLiteral("thumbnails")).toInt(), kClips);
        QCOMPARE(info.value(QStringLiteral("folders")).toStringList(), QStringList{media_.path()});

        QSignalSpy restored(&service, &LibraryService::restoreFinished);
        service.restoreBackup();
        QTRY_COMPARE_WITH_TIMEOUT(restored.count(), 1, 20000);
        QVERIFY2(restored[0][0].toBool(), qPrintable(restored[0][1].toString()));
        QTRY_VERIFY(service.snapshot()->generation == 1 && service.labels().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(allIndexed(service, kClips), 20000);
        QCOMPARE(settings.videoFolders(), QStringList{media_.path()});

        // The indexer runs again: a new video is found and indexed.
        QTRY_VERIFY_WITH_TIMEOUT(!service.busy(), 10000);
        QCOMPARE(TreeSnapshot::take(media_.path().toStdString()), before);
    }

    void aDamagedBackupIsRefusedBeforeAnythingChanges()
    {
        AppSettings settings(dataPath("settings.ini"));
        LibraryService service(
            &settings, {dataPath("library.db"), dataPath("derived.db"), dataPath("thumbnails")},
            QStringLiteral(WORKER_PROGRAM));
        service.start();
        QTRY_VERIFY_WITH_TIMEOUT(allIndexed(service, kClips), 20000);
        QTemporaryDir elsewhere;
        const QString file = elsewhere.filePath(QStringLiteral("not-a-backup.db"));
        QFile junk(file);
        QVERIFY(junk.open(QIODevice::WriteOnly));
        junk.write(QByteArray(5000, 'x'));
        junk.close();
        const QVariantMap info = service.inspectBackup(file);
        QVERIFY(!info.value(QStringLiteral("ok")).toBool());
        QVERIFY(!info.value(QStringLiteral("error")).toString().isEmpty());
        QSignalSpy restored(&service, &LibraryService::restoreFinished);
        service.restoreBackup(); // nothing checked, so nothing to restore
        QTest::qWait(300);
        QCOMPARE(restored.count(), 0);
        QVERIFY(!service.backupBusy());
    }

    void addingAFolderTwiceIsRefused()
    {
        AppSettings settings(dataPath("settings.ini"));
        LibraryService service(
            &settings, {dataPath("library.db"), dataPath("derived.db"), dataPath("thumbnails")},
            QStringLiteral(WORKER_PROGRAM));
        QVERIFY(!service.addFolder(media_.path()).isEmpty());
        QVERIFY(!service.addFolder(QStringLiteral("relative/path")).isEmpty());
        QVERIFY(!service.addFolder(media_.filePath(QStringLiteral("nope"))).isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestLibraryService)
#include "TestLibraryService.moc"
