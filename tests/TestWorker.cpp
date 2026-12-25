// SPDX-License-Identifier: MIT
#include "TreeSnapshot.hpp"
#include "core/PictureStrip.hpp"
#include "db/Database.hpp"
#include "db/DerivedStore.hpp"
#include "db/LibraryStore.hpp"
#include "index/WorkerProtocol.hpp"
#include "index/WorkerSupervisor.hpp"

#include <QFile>
#include <QProcess>
#include <QScopeGuard>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QTimer>

#include <csignal>
#include <ctime>
#include <fcntl.h>
#include <fstream>
#include <memory>
#include <sys/stat.h>

using namespace fezbeky;

// Runs the real worker process against a folder of real and broken videos.
class TestWorker : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir data_;
    QTemporaryDir media_;
    std::filesystem::path root_;
    std::filesystem::path folder_;
    std::unique_ptr<LibraryStore> store_;
    std::unique_ptr<WorkerSupervisor> worker_;
    std::int64_t volume_ = 0;
    std::int64_t nextJob_ = 1;
    QList<QCborMap> messages_;

    std::filesystem::path dataPath(const char* name) const
    {
        return std::filesystem::path(data_.path().toStdString()) / name;
    }

    // Not started yet, with results of its own.
    std::unique_ptr<WorkerSupervisor> secondWorker() const
    {
        auto worker = std::make_unique<WorkerSupervisor>(QStringLiteral(WORKER_PROGRAM));
        worker->setConfiguration(WorkerProtocol::configure(
            dataPath("library.db"), dataPath("second.db"), dataPath("thumbnails")));
        worker->setRestartDelay(100, 1000);
        return worker;
    }

    void makeClip(const std::filesystem::path& path, const char* source, int seconds)
    {
        std::filesystem::create_directories(path.parent_path());
        QCOMPARE(QProcess::execute(
                     QStringLiteral("ffmpeg"),
                     {QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-f"),
                      QStringLiteral("lavfi"), QStringLiteral("-i"),
                      QStringLiteral("%1:size=320x180:rate=25:duration=%2")
                          .arg(QLatin1String(source))
                          .arg(seconds),
                      QStringLiteral("-c:v"), QStringLiteral("libx264"), QStringLiteral("-pix_fmt"),
                      QStringLiteral("yuv420p"), QString::fromStdString(path.native())}),
                 0);
        settle(path);
    }

    static void settle(const std::filesystem::path& path)
    {
        const timespec now = {std::time(nullptr), 0};
        const timespec times[2] = {{now.tv_sec - 600, 0}, {now.tv_sec - 300, 0}};
        ::utimensat(AT_FDCWD, path.c_str(), times, 0);
    }

    // Scans the folder through the worker and records the result, as the app does.
    void scan()
    {
        const std::int64_t job = nextJob_++;
        const std::int64_t scanId = store_->beginScan();
        bool done = false;
        auto connection = connect(
            worker_.get(), &WorkerSupervisor::received, this,
            [&](const QCborMap& message)
            {
                const QString type = message[QStringLiteral("type")].toString();
                if (message[QStringLiteral("job")].toInteger() != job)
                {
                    return;
                }
                if (type == u"found")
                {
                    store_->applyScan(
                        volume_, scanId,
                        WorkerProtocol::decode(message[QStringLiteral("entries")].toArray()));
                }
                else if (type == u"scanned")
                {
                    store_->finishScan(volume_, message[QStringLiteral("prefix")].toByteArray(),
                                       scanId);
                    done = true;
                }
            });
        worker_->send(WorkerProtocol::scan(job, volume_, root_, folder_));
        QTRY_VERIFY_WITH_TIMEOUT(done, 20000);
        disconnect(connection);
    }

    // Whether the indexer has said that it has nothing left to do.
    static bool isIdle(const QSignalSpy& received)
    {
        return std::any_of(
            received.cbegin(), received.cend(),
            [](const QList<QVariant>& args)
            {
                return args[0].value<QCborMap>()[QStringLiteral("type")].toString() == u"indexIdle";
            });
    }

    void index()
    {
        QSignalSpy received(worker_.get(), &WorkerSupervisor::received);
        worker_->send(WorkerProtocol::index({{volume_, WorkerProtocol::bytes(root_)}}));
        QTRY_VERIFY_WITH_TIMEOUT(isIdle(received), 60000);
    }

    std::int64_t videoAt(const char* rel)
    {
        for (const VideoRecord& video : store_->videos())
        {
            if (video.relPath == rel)
            {
                return video.id;
            }
        }
        return 0;
    }

private slots:
    void initTestCase()
    {
        root_ = media_.path().toStdString();
        folder_ = root_ / "Videos";
        makeClip(folder_ / "red.mp4", "color=red", 4);
        makeClip(folder_ / "Trips/testsrc.mkv", "testsrc=rate=25", 6);
        std::ofstream(folder_ / "broken.mp4") << std::string(50000, 'z');
        settle(folder_ / "broken.mp4");

        store_ = std::make_unique<LibraryStore>(dataPath("library.db"));
        volume_ = store_->volumeId(QStringLiteral("test"), QStringLiteral("Test"));
        std::filesystem::create_directories(dataPath("thumbnails"));
        worker_ = std::make_unique<WorkerSupervisor>(QStringLiteral(WORKER_PROGRAM));
        worker_->setConfiguration(WorkerProtocol::configure(
            dataPath("library.db"), dataPath("derived.db"), dataPath("thumbnails")));
        connect(worker_.get(), &WorkerSupervisor::received, this,
                [this](const QCborMap& message)
                {
                    messages_.append(message);
                });
        worker_->start();
    }

    void cleanupTestCase()
    {
        worker_.reset();
    }

    void scanFindsTheVideos()
    {
        const QStringList before = TreeSnapshot::take(root_);
        scan();
        QCOMPARE(store_->videos().size(), 3u);
        QVERIFY(videoAt("Videos/Trips/testsrc.mkv") != 0);
        QCOMPARE(TreeSnapshot::take(root_), before);
    }

    void indexReadsDetailsAndMakesPosters()
    {
        const QStringList before = TreeSnapshot::take(root_);
        index();
        QCOMPARE(TreeSnapshot::take(root_), before);

        DerivedStore derived(dataPath("derived.db"), DerivedStore::Mode::Reader);
        const auto info = derived.videoProperties();
        const VideoProperties red = info.value(videoAt("Videos/red.mp4"));
        QVERIFY2(qAbs(red.durationMs - 4000) < 200, qPrintable(QString::number(red.durationMs)));
        QCOMPARE(red.width, 320);
        QCOMPARE(red.videoCodec, QStringLiteral("h264"));

        for (const char* rel : {"Videos/red.mp4", "Videos/Trips/testsrc.mkv"})
        {
            QFile poster(QString::fromStdString(dataPath("thumbnails") /
                                                (std::to_string(videoAt(rel)) + ".webp")));
            QVERIFY2(poster.open(QIODevice::ReadOnly), rel);
            const QByteArray head = poster.read(16);
            QVERIFY(head.startsWith("RIFF") && head.mid(8, 4) == "WEBP");
        }
    }

    void indexMakesStripsAfterThePosters()
    {
        bool strips = false;
        int made = 0;
        for (const QCborMap& message : std::as_const(messages_))
        {
            const QString type = message[QStringLiteral("type")].toString();
            strips = strips || type == u"stripping";
            QVERIFY(!(strips && type == u"indexing"));
            made += type == u"stripped" && message[QStringLiteral("ok")].toBool() ? 1 : 0;
        }
        QCOMPARE(made, 2); // not for the broken file
        QFile strip(QFile::decodeName(
            PictureStrip::file(dataPath("thumbnails"), videoAt("Videos/red.mp4")).c_str()));
        QVERIFY(strip.open(QIODevice::ReadOnly));
        QVERIFY(PictureStrip::times(strip).size() >= 1);
        QVERIFY(PictureStrip::image(strip, 0).startsWith("RIFF"));
    }

    void brokenFileFailsWithoutHarm()
    {
        const std::int64_t broken = videoAt("Videos/broken.mp4");
        bool reported = false;
        for (const QCborMap& message : std::as_const(messages_))
        {
            if (message[QStringLiteral("type")].toString() == u"indexed" &&
                message[QStringLiteral("video")].toInteger() == broken)
            {
                QVERIFY(!message[QStringLiteral("ok")].toBool());
                QVERIFY(!message[QStringLiteral("error")].toString().isEmpty());
                reported = true;
            }
        }
        QVERIFY(reported);
        QVERIFY(worker_->isRunning());
        DerivedStore derived(dataPath("derived.db"), DerivedStore::Mode::Reader);
        QCOMPARE(derived.stage(broken, QStringLiteral("metadata"))->state,
                 QStringLiteral("failed"));
    }

    void indexingAgainDoesNothing()
    {
        messages_.clear();
        index();
        for (const QCborMap& message : std::as_const(messages_))
        {
            QVERIFY(message[QStringLiteral("type")].toString() != u"indexing");
            QVERIFY(message[QStringLiteral("type")].toString() != u"stripping");
        }
    }

    void newWorkInterruptsStrips()
    {
        // With every strip gone, they are all made again. A second request during the first one
        // starts over at once, and still everything is made.
        for (const char* rel : {"Videos/red.mp4", "Videos/Trips/testsrc.mkv"})
        {
            QVERIFY(
                std::filesystem::remove(PictureStrip::file(dataPath("thumbnails"), videoAt(rel))));
        }
        const QCborMap request = WorkerProtocol::index({{volume_, WorkerProtocol::bytes(root_)}});
        QSignalSpy received(worker_.get(), &WorkerSupervisor::received);
        worker_->send(request);
        worker_->send(request);
        // Both end with one answer. Waiting only for the files left it for index() below, which
        // then returned too early, and the next test got the answer meant for index().
        QTRY_VERIFY_WITH_TIMEOUT(isIdle(received), 20000);
        for (const char* rel : {"Videos/red.mp4", "Videos/Trips/testsrc.mkv"})
        {
            QVERIFY(
                std::filesystem::exists(PictureStrip::file(dataPath("thumbnails"), videoAt(rel))));
        }
        index();
    }

    // As while the user watches a video, which can take longer than one file is allowed to.
    void pausedWorkerStandsStillAndIsNotBlamed()
    {
        const auto strips = [this]
        {
            int count = 0;
            for (const char* rel : {"Videos/red.mp4", "Videos/Trips/testsrc.mkv"})
            {
                count += std::filesystem::exists(
                             PictureStrip::file(dataPath("thumbnails"), videoAt(rel)))
                             ? 1
                             : 0;
            }
            return count;
        };
        for (const char* rel : {"Videos/red.mp4", "Videos/Trips/testsrc.mkv"})
        {
            QVERIFY(
                std::filesystem::remove(PictureStrip::file(dataPath("thumbnails"), videoAt(rel))));
        }
        QSignalSpy restarted(worker_.get(), &WorkerSupervisor::restarted);
        worker_->setHangTimeout(10000, 1000);
        const auto restore = qScopeGuard(
            [this]
            {
                worker_->setPaused(false);
                worker_->setHangTimeout(10000, 120000);
            });

        // Before it begins.
        messages_.clear();
        worker_->setPaused(true);
        worker_->send(WorkerProtocol::index({{volume_, WorkerProtocol::bytes(root_)}}));
        worker_->send(WorkerProtocol::scan(nextJob_++, volume_, root_, folder_));
        QTest::qWait(1500);
        for (const QCborMap& message : std::as_const(messages_))
        {
            QVERIFY2(message[QStringLiteral("type")].toString() == u"changed", // the watcher
                     qPrintable(QCborValue(message).toDiagnosticNotation()));
        }

        // In the middle of the first strip.
        const auto connection =
            connect(worker_.get(), &WorkerSupervisor::received, this,
                    [this](const QCborMap& message)
                    {
                        if (message[QStringLiteral("type")].toString() == u"stripping")
                        {
                            worker_->setPaused(true);
                        }
                    });
        worker_->setPaused(false);
        QTest::qWait(3500); // past the time for one file, and the checks
        disconnect(connection);
        QVERIFY(strips() < 2);
        QCOMPARE(restarted.count(), 0);

        worker_->setPaused(false);
        QTRY_COMPARE_WITH_TIMEOUT(strips(), 2, 20000);
        index();
        QCOMPARE(restarted.count(), 0);
    }

    void pauseHoldsForTheNextWorkerProcess()
    {
        const auto worker = secondWorker();
        QStringList types;
        connect(worker.get(), &WorkerSupervisor::received, this,
                [&types](const QCborMap& message)
                {
                    types.append(message[QStringLiteral("type")].toString());
                });
        worker->setPaused(true);
        worker->start();
        worker->send(WorkerProtocol::scan(1, volume_, root_, folder_));
        QTRY_VERIFY_WITH_TIMEOUT(types.contains(QStringLiteral("hello")), 10000);
        QTest::qWait(700);
        QVERIFY(!types.contains(QStringLiteral("scanned")));
        worker->setPaused(false);
        QTRY_VERIFY_WITH_TIMEOUT(types.contains(QStringLiteral("scanned")), 10000);
    }

    void filesOfForgottenVideosAreRemoved()
    {
        const auto poster = dataPath("thumbnails") / "987654.webp";
        const auto strip = PictureStrip::file(dataPath("thumbnails"), 987654);
        const auto other = dataPath("thumbnails") / "notes.txt";
        for (const auto& path : {poster, strip, other})
        {
            QFile file(QFile::decodeName(path.c_str()));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("x");
        }
        index();
        QVERIFY(!std::filesystem::exists(poster));
        QVERIFY(!std::filesystem::exists(strip));
        QVERIFY(std::filesystem::exists(other));
        QVERIFY(std::filesystem::exists(dataPath("thumbnails") /
                                        (std::to_string(videoAt("Videos/red.mp4")) + ".webp")));
    }

    void moveIsRecognisedWithoutReindexing()
    {
        const std::int64_t id = videoAt("Videos/red.mp4");
        std::filesystem::rename(folder_ / "red.mp4", folder_ / "Trips/red moved.mp4");
        scan();
        QCOMPARE(videoAt("Videos/Trips/red moved.mp4"), id);
        QCOMPARE(store_->videos().size(), 3u);
    }

    void watcherReportsNewFiles()
    {
        QSignalSpy received(worker_.get(), &WorkerSupervisor::received);
        worker_->send(WorkerProtocol::watch({WorkerProtocol::bytes(folder_)}));
        QTest::qWait(300);
        std::filesystem::create_directories(folder_ / "New");
        std::ofstream(folder_ / "New/clip.mp4") << "x";
        QTRY_VERIFY_WITH_TIMEOUT(
            std::any_of(received.cbegin(), received.cend(),
                        [this](const QList<QVariant>& args)
                        {
                            const QCborMap message = args[0].value<QCborMap>();
                            if (message[QStringLiteral("type")].toString() != u"changed")
                            {
                                return false;
                            }
                            for (const QCborValue& folder :
                                 message[QStringLiteral("folders")].toArray())
                            {
                                if (WorkerProtocol::path(folder) == folder_ / "New" ||
                                    WorkerProtocol::path(folder) == folder_)
                                {
                                    return true;
                                }
                            }
                            return false;
                        }),
            10000);
        std::filesystem::remove_all(folder_ / "New");
    }

    void longPathsArrive_data()
    {
        QTest::addColumn<int>("files");
        QTest::addColumn<bool>("readable");
        QTest::newRow("found") << 250 << true;
        QTest::newRow("unreadable") << 120 << false;
    }

    // Found on 2026-12-24: a message is dropped if it is too large. Files with long paths were
    // missing from the library, and with unreadable ones the scan never ended.
    void longPathsArrive()
    {
        QFETCH(const int, files);
        QFETCH(const bool, readable);
        const QTemporaryDir media;
        const std::filesystem::path root = media.path().toStdString();
        std::filesystem::path folder = root;
        for (int i = 0; i < 15; ++i)
        {
            folder /= std::string(99, static_cast<char>('a' + i));
        }
        std::filesystem::create_directories(folder);
        for (int i = 0; i < files; ++i)
        {
            const auto file = folder / (std::to_string(i) + ".mp4");
            std::ofstream(file) << i;
            settle(file);
            if (!readable)
            {
                std::filesystem::permissions(file, std::filesystem::perms::none);
            }
        }
        const auto worker = secondWorker();
        qsizetype found = 0;
        qint64 unreadable = -1;
        connect(worker.get(), &WorkerSupervisor::received, this,
                [&](const QCborMap& message)
                {
                    const QString type = message[QStringLiteral("type")].toString();
                    if (type == u"found")
                    {
                        found += message[QStringLiteral("entries")].toArray().size();
                    }
                    else if (type == u"scanned")
                    {
                        unreadable = message[QStringLiteral("unreadableCount")].toInteger();
                    }
                });
        worker->start();
        worker->send(WorkerProtocol::scan(1, volume_ + 1, root, root));
        QTRY_VERIFY_WITH_TIMEOUT(unreadable >= 0, 10000);
        QCOMPARE(found, readable ? files : 0);
        QCOMPARE(unreadable, readable ? 0 : files);
    }

    // Found on 2026-12-24: after copying in very many folders at once, some were not noticed.
    void manyChangedFoldersAreAllTold()
    {
        constexpr int kFolders = 1500;
        const QTemporaryDir media;
        const std::filesystem::path root = media.path().toStdString();
        const auto folder = [&root](int i)
        {
            return root / (std::string(150, 'x') + std::to_string(i));
        };
        for (int i = 0; i < kFolders; ++i)
        {
            std::filesystem::create_directories(folder(i));
        }
        const auto worker = secondWorker();
        QSet<QByteArray> told;
        connect(worker.get(), &WorkerSupervisor::received, this,
                [&told](const QCborMap& message)
                {
                    if (message[QStringLiteral("type")].toString() == u"changed")
                    {
                        for (const QCborValue& path : message[QStringLiteral("folders")].toArray())
                        {
                            told.insert(path.toByteArray());
                        }
                    }
                });
        worker->start();
        worker->send(WorkerProtocol::watch({WorkerProtocol::bytes(root)}));
        // Until it watches: a folder is told as soon as something in it changes.
        QTRY_VERIFY_WITH_TIMEOUT(
            (std::ofstream(root / "first.mp4") << "x", told.contains(WorkerProtocol::bytes(root))),
            10000);
        for (int i = 0; i < kFolders; ++i)
        {
            std::ofstream(folder(i) / "clip.mp4") << "x";
        }
        QTRY_VERIFY2_WITH_TIMEOUT(told.size() > kFolders, qPrintable(QString::number(told.size())),
                                  10000);
    }

    void hungWorkerIsRestarted()
    {
        const auto worker = secondWorker();
        QSignalSpy received(worker.get(), &WorkerSupervisor::received);
        QSignalSpy restarted(worker.get(), &WorkerSupervisor::restarted);
        worker->setHangTimeout(2000, 120000);
        worker->start();
        QTRY_VERIFY_WITH_TIMEOUT(!received.isEmpty(), 10000);
        QCOMPARE(::kill(static_cast<pid_t>(worker->processId()), SIGSTOP), 0);
        QTRY_COMPARE_WITH_TIMEOUT(restarted.count(), 1, 10000);
        QCOMPARE(restarted[0][0].toString(), QStringLiteral("stopped answering"));
    }

    // A window that is stuck itself can't tell whether the worker answers.
    void busyWindowDoesNotBlameTheWorker()
    {
        const auto worker = secondWorker();
        QSignalSpy received(worker.get(), &WorkerSupervisor::received);
        QSignalSpy restarted(worker.get(), &WorkerSupervisor::restarted);
        worker->setHangTimeout(2000, 120000);
        bool wasStuck = false;
        // Just before a check: Qt lets timers with the same interval fire together, in the order
        // they were started.
        QTimer together;
        connect(&together, &QTimer::timeout, this,
                [&]
                {
                    if (!received.isEmpty() && !wasStuck)
                    {
                        QThread::msleep(3000);
                        wasStuck = true;
                    }
                });
        together.start(1000);
        worker->start();
        QTRY_VERIFY_WITH_TIMEOUT(wasStuck, 15000);
        const qint64 process = worker->processId();
        QTest::qWait(2500); // past the next checks, and a restart
        QCOMPARE(restarted.count(), 0);
        QVERIFY(process != 0);
        QCOMPARE(worker->processId(), process);
    }

    void crashedWorkerIsRestarted()
    {
        QSignalSpy restarted(worker_.get(), &WorkerSupervisor::restarted);
        worker_->setRestartDelay(100, 1000);
        ::kill(static_cast<pid_t>(worker_->processId()), SIGKILL);
        QTRY_COMPARE_WITH_TIMEOUT(restarted.count(), 1, 10000);
        QVERIFY(worker_->isRunning());
        scan(); // and the new one works
    }

    void failedFileIsTriedOnceMoreAfterARestart()
    {
        const std::int64_t broken = videoAt("Videos/broken.mp4");
        const auto attempts = [&]
        {
            return DerivedStore(dataPath("derived.db"), DerivedStore::Mode::Reader)
                .stage(broken, QStringLiteral("poster"))
                ->attempts;
        };
        QCOMPARE(attempts(), 1);
        index(); // the indexer was restarted by the test before
        QCOMPARE(attempts(), 2);
        index();
        QCOMPARE(attempts(), 2);
    }

    void fileThatKeepsCrashingIsSkipped()
    {
        DerivedStore derived(dataPath("crash.db"), DerivedStore::Mode::Writer);
        for (int crash = 1; crash <= DerivedStore::kMaxCrashes; ++crash)
        {
            derived.startStage(7, QStringLiteral("metadata"), 100);
            QCOMPARE(derived.recoverStages(true), 1);
        }
        QCOMPARE(derived.stage(7, QStringLiteral("metadata"))->state, QStringLiteral("skipped"));

        // Opening it again changes nothing, but a newer indexer tries the file again.
        const auto stateAfterOpening = [&]
        {
            return DerivedStore(dataPath("crash.db"), DerivedStore::Mode::Writer)
                .stage(7, QStringLiteral("metadata"))
                ->state;
        };
        QCOMPARE(stateAfterOpening(), QStringLiteral("skipped"));
        Database(dataPath("crash.db"), Database::Mode::ReadWrite).exec("PRAGMA application_id = 0");
        QCOMPARE(stateAfterOpening(), QStringLiteral("pending"));

        // Stopped by the app rather than crashed: no blame.
        derived.startStage(8, QStringLiteral("metadata"), 100);
        derived.recoverStages(false);
        QCOMPARE(derived.stage(8, QStringLiteral("metadata"))->crashes, 0);
        QCOMPARE(derived.stage(8, QStringLiteral("metadata"))->state, QStringLiteral("pending"));
    }
};

QTEST_GUILESS_MAIN(TestWorker)
#include "TestWorker.moc"
