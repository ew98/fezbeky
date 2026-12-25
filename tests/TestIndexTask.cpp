// SPDX-License-Identifier: MIT
#include "db/DerivedStore.hpp"
#include "db/LibraryStore.hpp"
#include "worker/IndexTask.hpp"

#include <QProcess>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QTest>

#include <functional>
#include <memory>

using namespace fezbeky;

// The indexer's work without its process, for what goes wrong around the videos. All of these were
// found on 2026-12-25.
class TestIndexTask : public QObject
{
    Q_OBJECT

private:
    static constexpr int kVideos = 4;

    QTemporaryDir clip_;
    std::unique_ptr<QTemporaryDir> dir_;
    std::filesystem::path root_;
    std::filesystem::path drive_;
    std::filesystem::path thumbnails_;
    std::int64_t volume_ = 0;
    PauseGate gate_;
    std::unique_ptr<IndexTask> task_;
    std::function<void()> afterVideo_;
    QList<std::int64_t> read_; // the videos that could be read, in this order
    int idle_ = 0;

    // As when the indexer starts.
    void startIndexer()
    {
        task_ = std::make_unique<IndexTask>(
            IndexTask::Paths{root_ / "library.db", root_ / "derived.db", thumbnails_, false},
            gate_);
        connect(task_.get(), &IndexTask::indexed, this,
                [this](std::int64_t video, bool ok)
                {
                    if (ok)
                    {
                        read_.append(video);
                    }
                    if (afterVideo_)
                    {
                        afterVideo_();
                    }
                });
        connect(task_.get(), &IndexTask::idle, this,
                [this]
                {
                    ++idle_;
                });
    }

    void run()
    {
        read_.clear();
        task_->run({{volume_, QByteArray::fromStdString(drive_.native())}});
    }

    int count(const QString& stage, const QString& state) const
    {
        DerivedStore derived(root_ / "derived.db", DerivedStore::Mode::Reader);
        int result = 0;
        for (std::int64_t video = 1; video <= kVideos; ++video)
        {
            const auto found = derived.stage(video, stage);
            result += found && found->state == state ? 1 : 0;
        }
        return result;
    }

    int done(const char* stage) const
    {
        return count(QString::fromLatin1(stage), QStringLiteral("done"));
    }

    int failed() const
    {
        return count(QStringLiteral("metadata"), QStringLiteral("failed")) +
               count(QStringLiteral("poster"), QStringLiteral("failed")) +
               count(QStringLiteral("strip"), QStringLiteral("failed"));
    }

private slots:
    void initTestCase()
    {
        QCOMPARE(QProcess::execute(QStringLiteral("ffmpeg"),
                                   {QStringLiteral("-nostdin"), QStringLiteral("-v"),
                                    QStringLiteral("error"), QStringLiteral("-f"),
                                    QStringLiteral("lavfi"), QStringLiteral("-i"),
                                    QStringLiteral("testsrc=size=320x180:rate=25:duration=2"),
                                    QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
                                    clip_.filePath(QStringLiteral("clip.mp4"))}),
                 0);
    }

    void init()
    {
        dir_ = std::make_unique<QTemporaryDir>();
        root_ = dir_->path().toStdString();
        drive_ = root_ / "drive";
        thumbnails_ = root_ / "thumbnails";
        std::filesystem::create_directories(drive_);
        std::filesystem::create_directories(thumbnails_);
        LibraryStore store(root_ / "library.db");
        volume_ = store.volumeId(QStringLiteral("disk"), QStringLiteral("Disk"));
        std::vector<ScanEntry> entries;
        for (int i = 1; i <= kVideos; ++i)
        {
            const std::string name = std::to_string(i) + ".mp4";
            std::filesystem::copy_file(clip_.filePath(QStringLiteral("clip.mp4")).toStdString(),
                                       drive_ / name);
            entries.push_back(
                {QByteArray::fromStdString(name), 1, 1, QByteArray::number(i), false});
        }
        store.applyScan(volume_, store.beginScan(), entries);
        afterVideo_ = {};
        idle_ = 0;
        startIndexer();
    }

    void picturesThatCannotBeSavedAreMadeLater_data()
    {
        QTest::addColumn<int>("permissions");
        QTest::newRow("read-only folder") << 0555;
        QTest::newRow("closed folder") << 0;
    }

    void picturesThatCannotBeSavedAreMadeLater()
    {
        QFETCH(const int, permissions);
        const auto open = qScopeGuard(
            [folder = thumbnails_]
            {
                std::filesystem::permissions(folder, std::filesystem::perms(0755));
            });
        std::filesystem::permissions(thumbnails_, std::filesystem::perms(permissions));
        // More often than a video that can't be read is tried.
        for (int start = 0; start <= IndexTask::kMaxAttempts; ++start)
        {
            startIndexer();
            run();
        }
        QCOMPARE(failed(), 0);
        QCOMPARE(done("metadata"), kVideos); // needs no picture folder
        QCOMPARE(done("poster"), 0);

        std::filesystem::permissions(thumbnails_, std::filesystem::perms(0755));
        run();
        QCOMPARE(done("poster"), kVideos);
        QCOMPARE(done("strip"), kVideos);

        // Once they are made, a closed folder must not stop the indexer either.
        std::filesystem::permissions(thumbnails_, std::filesystem::perms(permissions));
        idle_ = 0;
        run();
        QCOMPARE(idle_, 1);
        QCOMPARE(failed(), 0);
    }

    void anUnpluggedDriveIsNotTheVideosFault()
    {
        const std::filesystem::path away = root_ / "away";
        afterVideo_ = [&]
        {
            if (std::filesystem::exists(drive_))
            {
                std::filesystem::rename(drive_, away);
            }
        };
        run();
        QCOMPARE(read_.size(), 1);
        QCOMPARE(failed(), 0);

        afterVideo_ = {};
        std::filesystem::rename(away, drive_);
        run(); // by the same indexer
        QCOMPARE(read_.size(), kVideos - 1);
        QCOMPARE(done("poster"), kVideos);
        QCOMPARE(done("strip"), kVideos);
    }

    void aNewVideoDoesNotWaitForTheOlderOnes()
    {
        afterVideo_ = [this]
        {
            task_->setHurry(true); // as when a scan has found something
        };
        run();
        QCOMPARE(read_, QList<std::int64_t>{kVideos});
        QCOMPARE(idle_, 1);
        task_->setHurry(false);
        afterVideo_ = {};
        run();
        QCOMPARE(read_, (QList<std::int64_t>{3, 2, 1}));
    }

    void aCancelBeforeTheRunCounts()
    {
        task_->cancel();
        run();
        QCOMPARE(read_.size(), 0);
        QCOMPARE(idle_, 1);
    }
};

QTEST_GUILESS_MAIN(TestIndexTask)
#include "TestIndexTask.moc"
