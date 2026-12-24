// SPDX-License-Identifier: MIT
#include "player/PlayerSupervisor.hpp"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QPoint>
#include <QProcess>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QThread>
#include <QTimer>

#include <algorithm>
#include <array>
#include <csignal>
#include <limits>
#include <vector>

#include <sys/mman.h>

using namespace fezbeky;

class TestPlayerProcess : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // The video driver library built for this app only looks for drivers in its own folder.
        if (!qEnvironmentVariableIsSet("LIBVA_DRIVERS_PATH"))
        {
            qputenv("LIBVA_DRIVERS_PATH", "/usr/lib/x86_64-linux-gnu/dri");
        }
        // Solid red, so the pixels that arrive can be checked.
        clip_ = dir_.filePath(QStringLiteral("red.mkv"));
        QCOMPARE(
            QProcess::execute(QStringLiteral("ffmpeg"),
                              {QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-f"),
                               QStringLiteral("lavfi"), QStringLiteral("-i"),
                               QStringLiteral("color=red:size=320x180:rate=25:duration=20"),
                               QStringLiteral("-c:v"), QStringLiteral("libx264"),
                               QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"), clip_}),
            0);
    }

    void init()
    {
        player_ = std::make_unique<PlayerSupervisor>(QStringLiteral(PLAYER_PROGRAM));
        player_->setVideoSize({320, 180});
        // Acts like the window: shows each frame, then hands the buffer back.
        connect(player_.get(), &PlayerSupervisor::frameReady, player_.get(),
                [this](int generation, int index)
                {
                    player_->releaseBuffer(generation, index);
                });
    }

    void playsThroughSharedMemory()
    {
        QSignalSpy buffers(player_.get(), &PlayerSupervisor::bufferAdded);
        QSignalSpy frames(player_.get(), &PlayerSupervisor::frameReady);
        play(clip_);
        QTRY_VERIFY(frames.count() > 20);
        QCOMPARE(buffers.count(), 3);
        const auto buffer = buffers[0][0].value<std::shared_ptr<VideoBuffer>>();
        const size_t bytes =
            static_cast<size_t>(std::get<SharedMemoryLayout>(buffer->layout).stride) * 180;
        void* memory = ::mmap(nullptr, bytes, PROT_READ, MAP_SHARED, buffer->fds[0].get(), 0);
        QVERIFY(memory != MAP_FAILED);
        const auto* pixel = static_cast<const uchar*>(memory) + bytes / 2 + 640;
        // RGBX byte order, which the window uploads without converting.
        QVERIFY2(pixel[0] > 200 && pixel[1] < 40 && pixel[2] < 40,
                 qPrintable(QStringLiteral("%1 %2 %3").arg(pixel[0]).arg(pixel[1]).arg(pixel[2])));
        ::munmap(memory, bytes);
    }

    void smallVideoIsDrawnAtItsOwnSize()
    {
        // Fullscreen: the window enlarges the frame on the graphics card, not mpv on the CPU.
        player_->setVideoSize({1920, 1080});
        QSignalSpy buffers(player_.get(), &PlayerSupervisor::bufferAdded);
        QSignalSpy frames(player_.get(), &PlayerSupervisor::frameReady);
        play(clip_);
        QTRY_VERIFY(!buffers.isEmpty() &&
                    buffers.last()[0].value<std::shared_ptr<VideoBuffer>>()->size ==
                        QSize(320, 180));
        frames.clear();
        QTRY_VERIFY(frames.count() > 10);
    }

    void largeVideoIsDrawnAtTheWindowSize()
    {
        player_->setVideoSize({200, 200}); // square window, wide video
        QSignalSpy buffers(player_.get(), &PlayerSupervisor::bufferAdded);
        QSignalSpy frames(player_.get(), &PlayerSupervisor::frameReady);
        play(clip_);
        QTRY_VERIFY(frames.count() > 10);
        QCOMPARE(buffers.last()[0].value<std::shared_ptr<VideoBuffer>>()->size, QSize(200, 200));
    }

    void reportsHowWellItPlays()
    {
        QString stats;
        connect(player_.get(), &PlayerSupervisor::propertyChanged, this,
                [&stats](const QString& name, const QVariant& value)
                {
                    if (name == u"fezbeky-stats")
                    {
                        stats = value.toString();
                    }
                });
        play(clip_);
        QTRY_VERIFY2_WITH_TIMEOUT(stats.contains(QStringLiteral("of steady playback")),
                                  qPrintable(stats), 15000);
        QVERIFY2(stats.startsWith(QStringLiteral("25 fps video, ")), qPrintable(stats));
        QVERIFY2(stats.contains(QStringLiteral("320x180 drawn at 320x180")), qPrintable(stats));
        const double shown = stats.section(u' ', 3, 3).toDouble();
        QVERIFY2(shown > 5 && shown < 27, qPrintable(stats)); // slow if the computer is busy
    }

    void barsAreSolidBlack_data()
    {
        QTest::addColumn<QSize>("window");
        QTest::addColumn<QPoint>("bar");
        QTest::newRow("above and below") << QSize(200, 200) << QPoint(100, 10);
        QTest::newRow("at the sides") << QSize(300, 100) << QPoint(10, 50);
    }

    void barsAreSolidBlack()
    {
        QFETCH(QSize, window);
        QFETCH(QPoint, bar);
        player_->setVideoSize(window);
        // Hands each buffer back only after looking at it, or the player may be drawing in it.
        player_->disconnect(player_.get());
        QSignalSpy buffers(player_.get(), &PlayerSupervisor::bufferAdded);
        int checked = 0;
        int transparent = 0;
        Pixel barColor{};
        Pixel videoColor{};
        connect(player_.get(), &PlayerSupervisor::frameReady, this,
                [&](int generation, int index)
                {
                    for (const auto& added : buffers)
                    {
                        const auto buffer = added[0].value<std::shared_ptr<VideoBuffer>>();
                        if (buffer->generation != generation || buffer->index != index ||
                            buffer->size != window)
                        {
                            continue;
                        }
                        ++checked;
                        for (int y = 0; y < window.height(); ++y)
                        {
                            for (const int x : {0, window.width() / 2, window.width() - 1})
                            {
                                transparent += pixel(*buffer, {x, y})[3] == 255 ? 0 : 1;
                            }
                        }
                        barColor = pixel(*buffer, bar);
                        videoColor = pixel(*buffer, {window.width() / 2, window.height() / 2});
                    }
                    player_->releaseBuffer(generation, index);
                });
        play(clip_);
        QTRY_VERIFY(checked > 10);
        QCOMPARE(transparent, 0);
        QCOMPARE(barColor, (Pixel{0, 0, 0, 255}));
        QVERIFY(videoColor[0] > 200);
    }

    // For measuring by hand, for example:
    //   FEZBEKY_MEASURE_CLIP=clip.mp4 FEZBEKY_MEASURE_SIZE=2560x1440 TestPlayerProcess drawingCost
    // Set FEZBEKY_MEASURE_NODE=/dev/dri/renderD128 to measure the GPU path.
    void drawingCost()
    {
        const QString clip = qEnvironmentVariable("FEZBEKY_MEASURE_CLIP");
        if (clip.isEmpty())
        {
            QSKIP("set FEZBEKY_MEASURE_CLIP to measure");
        }
        const QStringList size =
            qEnvironmentVariable("FEZBEKY_MEASURE_SIZE", QStringLiteral("1920x1080")).split(u'x');
        player_->setVideoSize({size.value(0).toInt(), size.value(1).toInt()});
        if (qEnvironmentVariableIsSet("FEZBEKY_MEASURE_NODE"))
        {
            player_->setRenderNode(qEnvironmentVariable("FEZBEKY_MEASURE_NODE").toLocal8Bit());
        }
        QString stats;
        connect(player_.get(), &PlayerSupervisor::propertyChanged, this,
                [&stats](const QString& name, const QVariant& value)
                {
                    if (name == u"fezbeky-stats")
                    {
                        stats = value.toString();
                    }
                });
        play(clip);
        QTest::qWait(10500);
        qInfo().noquote() << "Playback:" << stats;
    }

    void playsThroughTheGpu_data()
    {
        QTest::addColumn<QByteArray>("node");
        const QDir dri(QStringLiteral("/dev/dri"));
        for (const QString& name : dri.entryList({QStringLiteral("renderD*")}, QDir::System))
        {
            QTest::newRow(qPrintable(name)) << dri.filePath(name).toLocal8Bit();
        }
        if (dri.entryList({QStringLiteral("renderD*")}, QDir::System).isEmpty())
        {
            QTest::newRow("none") << QByteArray();
        }
    }

    void playsThroughTheGpu()
    {
        QFETCH(QByteArray, node);
        if (node.isEmpty())
        {
            QSKIP("no graphics device");
        }
        player_->setRenderNode(node);
        QSignalSpy chosen(player_.get(), &PlayerSupervisor::rendererChosen);
        QSignalSpy frames(player_.get(), &PlayerSupervisor::frameReady);
        play(clip_);
        QTRY_COMPARE(chosen.count(), 1);
        if (!chosen[0][0].toBool())
        {
            QSKIP(qPrintable(chosen[0][1].toString()));
        }
        QTRY_VERIFY(frames.count() > 20);
    }

    void slowCardHandsOverToTheProcessor_data()
    {
        QTest::addColumn<QByteArray>("node");
        QTest::addColumn<bool>("sound");
        const QDir dri(QStringLiteral("/dev/dri"));
        for (const QString& name : dri.entryList({QStringLiteral("renderD*")}, QDir::System))
        {
            QTest::newRow(qPrintable(name + u" with sound"))
                << dri.filePath(name).toLocal8Bit() << true;
            QTest::newRow(qPrintable(name + u" without sound"))
                << dri.filePath(name).toLocal8Bit() << false;
        }
        if (dri.entryList({QStringLiteral("renderD*")}, QDir::System).isEmpty())
        {
            QTest::newRow("none") << QByteArray() << false;
        }
    }

    void slowCardHandsOverToTheProcessor()
    {
        QFETCH(QByteArray, node);
        QFETCH(bool, sound);
        if (node.isEmpty())
        {
            QSKIP("no graphics device");
        }
        QString clip = clip_;
        if (sound)
        {
            clip = dir_.filePath(QStringLiteral("sound.mkv"));
            QCOMPARE(QProcess::execute(QStringLiteral("ffmpeg"),
                                       {QStringLiteral("-v"), QStringLiteral("error"),
                                        QStringLiteral("-y"), QStringLiteral("-i"), clip_,
                                        QStringLiteral("-f"), QStringLiteral("lavfi"),
                                        QStringLiteral("-i"), QStringLiteral("anullsrc"),
                                        QStringLiteral("-shortest"), QStringLiteral("-c:v"),
                                        QStringLiteral("copy"), QStringLiteral("-c:a"),
                                        QStringLiteral("aac"), clip}),
                     0);
        }
        qputenv("FEZBEKY_SLOW_CARD_MS", "80");
        const auto restore = qScopeGuard(
            []
            {
                qunsetenv("FEZBEKY_SLOW_CARD_MS");
            });
        player_->setRenderNode(node);
        QSignalSpy chosen(player_.get(), &PlayerSupervisor::rendererChosen);
        QSignalSpy buffers(player_.get(), &PlayerSupervisor::bufferAdded);
        // The middle of every picture the processor prepares, as the window would show it.
        std::vector<Pixel> pictures;
        connect(player_.get(), &PlayerSupervisor::frameReady, this,
                [&](int generation, int index)
                {
                    for (const auto& added : buffers)
                    {
                        const auto buffer = added[0].value<std::shared_ptr<VideoBuffer>>();
                        if (buffer->generation == generation && buffer->index == index &&
                            std::holds_alternative<SharedMemoryLayout>(buffer->layout))
                        {
                            pictures.push_back(pixel(
                                *buffer, {buffer->size.width() / 2, buffer->size.height() / 2}));
                        }
                    }
                });
        QString stats;
        double position = 0;
        bool jumpedBack = false;
        QString stopped;
        connect(player_.get(), &PlayerSupervisor::propertyChanged, this,
                [&](const QString& name, const QVariant& value)
                {
                    if (name == u"fezbeky-stats")
                    {
                        stats = value.toString();
                    }
                    else if (name == u"time-pos")
                    {
                        jumpedBack = jumpedBack || value.toDouble() < position - 0.5;
                        position = value.toDouble();
                    }
                    else if (name == u"pause" || name == u"eof-reached")
                    {
                        if (value.toBool())
                        {
                            stopped += QStringLiteral("%1 at %2 s; ").arg(name).arg(position);
                        }
                    }
                });
        play(clip);
        QTRY_VERIFY(chosen.count() >= 1);
        if (!chosen[0][0].toBool())
        {
            QSKIP(qPrintable(chosen[0][1].toString()));
        }
        QTRY_COMPARE_WITH_TIMEOUT(chosen.count(), 2, 10000);
        QVERIFY(!chosen[1][0].toBool());
        QTRY_VERIFY_WITH_TIMEOUT(stats.contains(QStringLiteral("since the switch")) &&
                                     stats.contains(QStringLiteral("of steady playback")),
                                 10000);
        QVERIFY2(!stats.contains(QStringLiteral("graphics card")), qPrintable(stats));
        QVERIFY(pictures.size() > 20);
        for (const Pixel& picture : pictures) // not one black one
        {
            QVERIFY2(
                picture[0] > 200 && picture[1] < 40 && picture[2] < 40,
                qPrintable(
                    QStringLiteral("%1 %2 %3").arg(picture[0]).arg(picture[1]).arg(picture[2])));
        }
        QVERIFY(!jumpedBack);
        QVERIFY2(stopped.isEmpty(), qPrintable(stopped));

        // The next video doesn't try the card again.
        player_->stop();
        chosen.clear();
        pictures.clear();
        play(clip);
        QTRY_VERIFY(pictures.size() > 5);
        QCOMPARE(chosen.count(), 1);
        QVERIFY(!chosen[0][0].toBool());
    }

    void failingCardHandsOverToTheProcessor_data()
    {
        QTest::addColumn<QByteArray>("node");
        QTest::addColumn<bool>("playing"); // fails when the window changes size, not at the start
        const QDir dri(QStringLiteral("/dev/dri"));
        for (const QString& name : dri.entryList({QStringLiteral("renderD*")}, QDir::System))
        {
            QTest::newRow(qPrintable(name + u" at the start"))
                << dri.filePath(name).toLocal8Bit() << false;
            QTest::newRow(qPrintable(name + u" while playing"))
                << dri.filePath(name).toLocal8Bit() << true;
        }
        if (dri.entryList({QStringLiteral("renderD*")}, QDir::System).isEmpty())
        {
            QTest::newRow("none") << QByteArray() << false;
        }
    }

    // The card can be opened, but its pictures can't be shared with the window.
    void failingCardHandsOverToTheProcessor()
    {
        QFETCH(QByteArray, node);
        QFETCH(bool, playing);
        if (node.isEmpty())
        {
            QSKIP("no graphics device");
        }
        qputenv("FEZBEKY_CARD_FAILS_AT", playing ? "2" : "1");
        const auto restore = qScopeGuard(
            []
            {
                qunsetenv("FEZBEKY_CARD_FAILS_AT");
            });
        player_->setRenderNode(node);
        QSignalSpy chosen(player_.get(), &PlayerSupervisor::rendererChosen);
        QSignalSpy failed(player_.get(), &PlayerSupervisor::failed);
        QSignalSpy buffers(player_.get(), &PlayerSupervisor::bufferAdded);
        QSignalSpy frames(player_.get(), &PlayerSupervisor::frameReady);
        play(clip_);
        QTRY_VERIFY(chosen.count() >= 1);
        if (!chosen[0][0].toBool())
        {
            QSKIP(qPrintable(chosen[0][1].toString()));
        }
        if (playing)
        {
            QTRY_VERIFY(frames.count() > 10);
            QCOMPARE(chosen.count(), 1);
            player_->setVideoSize({200, 200});
        }
        QTRY_COMPARE(chosen.count(), 2);
        QVERIFY(!chosen[1][0].toBool());
        frames.clear();
        QTRY_VERIFY(frames.count() > 20);
        QVERIFY(std::holds_alternative<SharedMemoryLayout>(
            buffers.last()[0].value<std::shared_ptr<VideoBuffer>>()->layout));
        QCOMPARE(failed.count(), 0);

        // The next video doesn't try the card again.
        player_->stop();
        chosen.clear();
        frames.clear();
        play(clip_);
        QTRY_VERIFY(frames.count() > 5);
        QCOMPARE(chosen.count(), 1);
        QVERIFY(!chosen[0][0].toBool());
        QCOMPARE(failed.count(), 0);
    }

    void decodesOnTheCard_data()
    {
        QTest::addColumn<QByteArray>("node");
        QTest::addColumn<bool>("damaged");
        const QDir dri(QStringLiteral("/dev/dri"));
        for (const QString& name : dri.entryList({QStringLiteral("renderD*")}, QDir::System))
        {
            QTest::newRow(qPrintable(name + u" undamaged"))
                << dri.filePath(name).toLocal8Bit() << false;
            QTest::newRow(qPrintable(name + u" damaged"))
                << dri.filePath(name).toLocal8Bit() << true;
        }
        if (dri.entryList({QStringLiteral("renderD*")}, QDir::System).isEmpty())
        {
            QTest::newRow("none") << QByteArray() << false;
        }
    }

    // An undamaged video stays on the card. After failures the processor takes over at once,
    // though the next complete picture in this file is far away.
    void decodesOnTheCard()
    {
        QFETCH(QByteArray, node);
        QFETCH(bool, damaged);
        if (node.isEmpty())
        {
            QSKIP("no graphics device");
        }
        const QString whole = dir_.filePath(QStringLiteral("whole.mkv"));
        const QString broken = dir_.filePath(QStringLiteral("broken.mkv"));
        const QStringList quiet{QStringLiteral("-v"), QStringLiteral("error"),
                                QStringLiteral("-y")};
        if (!QFile::exists(whole))
        {
            QCOMPARE(
                QProcess::execute(
                    QStringLiteral("ffmpeg"),
                    quiet + QStringList{QStringLiteral("-f"), QStringLiteral("lavfi"),
                                        QStringLiteral("-i"),
                                        QStringLiteral("testsrc2=size=640x360:rate=25:duration=12"),
                                        QStringLiteral("-c:v"), QStringLiteral("libx264"),
                                        QStringLiteral("-bf"), QStringLiteral("0"),
                                        QStringLiteral("-g"), QStringLiteral("1000"),
                                        QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"),
                                        whole}),
                0);
            QCOMPARE(
                QProcess::execute(
                    QStringLiteral("ffmpeg"),
                    quiet + QStringList{QStringLiteral("-i"), whole, QStringLiteral("-c"),
                                        QStringLiteral("copy"), QStringLiteral("-bsf:v"),
                                        QStringLiteral("noise=amount='if(between(n,50,60),1,0)'"),
                                        broken}),
                0);
        }
        player_->setRenderNode(node);
        QSignalSpy frames(player_.get(), &PlayerSupervisor::frameReady);
        QString decoder;
        bool onCard = false;
        qsizetype framesBefore = 0; // when the card was given up
        connect(player_.get(), &PlayerSupervisor::propertyChanged, this,
                [&](const QString& name, const QVariant& value)
                {
                    if (name == u"hwdec-current")
                    {
                        decoder = value.toString();
                        onCard = onCard || decoder.startsWith(u"vaapi");
                        framesBefore = frames.count();
                    }
                });
        play(damaged ? broken : whole);
        QTRY_VERIFY(frames.count() > 5);
        if (!onCard)
        {
            QSKIP("this card can't decode the clip");
        }
        if (damaged)
        {
            QTRY_COMPARE(decoder, QStringLiteral("no"));
            QTRY_VERIFY_WITH_TIMEOUT(frames.count() > framesBefore + 50, 4000);
        }
        else
        {
            QTRY_VERIFY_WITH_TIMEOUT(frames.count() > 125, 10000);
            QVERIFY2(decoder.startsWith(u"vaapi"), qPrintable(decoder));
        }
    }

    // mpv doesn't always report the duration if the file before was just as long. That is rare, so
    // this checks that the player sends it by itself, before anything mpv reports.
    // Found on 2026-12-24: the player waited for mpv to take the volume, while mpv waited for the
    // player to draw the first picture. Only mpv's limit of 0.2 seconds ended that, at each start.
    void settingTheVolumeDoesNotDelayTheFirstPicture()
    {
        qint64 fastest = std::numeric_limits<qint64>::max();
        for (int i = 0; i < 4; ++i) // a busy computer can delay some, but the wait hit them all
        {
            init(); // a new player process, as the app starts one for each video
            QElapsedTimer timer;
            connect(player_.get(), &PlayerSupervisor::rendererChosen, this,
                    [&timer]
                    {
                        timer.start(); // the process is running
                    });
            QSignalSpy loaded(player_.get(), &PlayerSupervisor::loaded);
            QSignalSpy frames(player_.get(), &PlayerSupervisor::frameReady);
            QTimer volume; // again and again, so that one comes at the wrong moment
            connect(&volume, &QTimer::timeout, player_.get(),
                    [this]
                    {
                        player_->setProperty(QStringLiteral("volume"), QStringLiteral("50"));
                    });
            play(clip_);
            volume.start(1);
            QVERIFY(loaded.wait(10000));
            frames.clear(); // an empty one comes before the file is open
            QVERIFY(frames.wait(10000));
            fastest = std::min(fastest, timer.elapsed());
        }
        QVERIFY2(fastest < 150, qPrintable(QStringLiteral("%1 ms").arg(fastest)));
    }

    void everyFileComesWithItsDuration()
    {
        double duration = 0;
        connect(player_.get(), &PlayerSupervisor::loaded, this,
                [&]
                {
                    duration = 0;
                });
        connect(player_.get(), &PlayerSupervisor::propertyChanged, this,
                [&](const QString& name, const QVariant& value)
                {
                    if (name == u"duration")
                    {
                        duration = value.toDouble();
                    }
                });
        QSignalSpy loaded(player_.get(), &PlayerSupervisor::loaded);
        for (int file = 1; file <= 3; ++file)
        {
            play(clip_);
            QTRY_COMPARE(loaded.count(), file);
            QTRY_VERIFY_WITH_TIMEOUT(duration > 19, 1000);
        }
    }

    void everyFileStartsAtNormalSpeed()
    {
        QSignalSpy loaded(player_.get(), &PlayerSupervisor::loaded);
        double speed = 0;
        connect(player_.get(), &PlayerSupervisor::propertyChanged, this,
                [&](const QString& name, const QVariant& value)
                {
                    if (name == u"speed")
                    {
                        speed = value.toDouble();
                    }
                });
        play(clip_);
        QTRY_COMPARE(loaded.count(), 1);
        player_->command({QStringLiteral("set"), QStringLiteral("speed"), QStringLiteral("2")});
        QTRY_COMPARE(speed, 2.0);
        play(clip_);
        QTRY_COMPARE(loaded.count(), 2);
        QTRY_COMPARE_WITH_TIMEOUT(speed, 1.0, 2000);
    }

    // An old rate would make the graphics card seem too slow, or not slow enough.
    void unknownFrameRateIsNotTheOneBefore()
    {
        QFile known(clip_);
        QVERIFY(known.open(QIODevice::ReadOnly));
        QByteArray bytes = known.readAll();
        // Matroska's "default duration" of a frame, 4 bytes long, becomes 6 bytes to skip.
        const qsizetype rate = bytes.indexOf(QByteArray::fromHex("23e38384"));
        QVERIFY(rate > 0);
        bytes.replace(rate, 2, QByteArray::fromHex("ec86"));
        QFile unknown(dir_.filePath(QStringLiteral("unknown-rate.mkv")));
        QVERIFY(unknown.open(QIODevice::WriteOnly));
        QCOMPARE(unknown.write(bytes), bytes.size());
        unknown.close();

        QString stats;
        connect(player_.get(), &PlayerSupervisor::loaded, this,
                [&]
                {
                    stats.clear();
                });
        connect(player_.get(), &PlayerSupervisor::propertyChanged, this,
                [&](const QString& name, const QVariant& value)
                {
                    if (name == u"fezbeky-stats")
                    {
                        stats = value.toString();
                    }
                });
        QSignalSpy loaded(player_.get(), &PlayerSupervisor::loaded);
        play(clip_);
        QTRY_VERIFY(!stats.isEmpty());
        QVERIFY2(stats.startsWith(QStringLiteral("25 fps video, ")), qPrintable(stats));
        play(unknown.fileName());
        QTRY_COMPARE(loaded.count(), 2);
        QTRY_VERIFY(!stats.isEmpty());
        QVERIFY2(stats.startsWith(QStringLiteral("video of unknown frame rate, ")),
                 qPrintable(stats));
    }

    void survivesACrash()
    {
        QSignalSpy frames(player_.get(), &PlayerSupervisor::frameReady);
        QSignalSpy failed(player_.get(), &PlayerSupervisor::failed);
        play(clip_);
        QTRY_VERIFY(frames.count() > 0);
        QCOMPARE(::kill(static_cast<pid_t>(player_->processId()), SIGSEGV), 0);
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(failed[0][0].value<PlayerSupervisor::Failure>(),
                 PlayerSupervisor::Failure::Crashed);

        frames.clear();
        play(clip_); // "Try again"
        QTRY_VERIFY(frames.count() > 5);
    }

    void survivesAHang()
    {
        player_->setHangTimeout(1500);
        QSignalSpy frames(player_.get(), &PlayerSupervisor::frameReady);
        QSignalSpy failed(player_.get(), &PlayerSupervisor::failed);
        play(clip_);
        QTRY_VERIFY(frames.count() > 0);
        QCOMPARE(::kill(static_cast<pid_t>(player_->processId()), SIGSTOP), 0);
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(failed[0][0].value<PlayerSupervisor::Failure>(), PlayerSupervisor::Failure::Hung);
    }

    void busyWindowDoesNotBlameThePlayer_data()
    {
        QTest::addColumn<bool>("whenChecking");
        QTest::newRow("just before a check") << true; // which then comes before any answer is read
        QTest::newRow("at another moment") << false;
    }

    // A window that is stuck itself can't tell whether the player answers.
    void busyWindowDoesNotBlameThePlayer()
    {
        QFETCH(bool, whenChecking);
        player_->setHangTimeout(1000);
        QSignalSpy frames(player_.get(), &PlayerSupervisor::frameReady);
        QSignalSpy failed(player_.get(), &PlayerSupervisor::failed);
        bool wasStuck = false;
        const auto getStuck = [&]
        {
            if (frames.count() > 5 && !wasStuck)
            {
                QThread::msleep(2000);
                frames.clear();
                wasStuck = true;
            }
        };
        // Qt lets timers with the same interval fire together, in the order they were started.
        QTimer together;
        connect(&together, &QTimer::timeout, this, getStuck);
        if (whenChecking)
        {
            together.start(500);
        }
        play(clip_);
        QTRY_VERIFY(frames.count() > 5 || wasStuck);
        if (!whenChecking)
        {
            QMetaObject::invokeMethod(this, getStuck, Qt::QueuedConnection);
        }
        QTRY_VERIFY(wasStuck);
        QTRY_VERIFY(frames.count() > 5 || failed.count() > 0);
        QCOMPARE(failed.count(), 0);
    }

    void reportsAnUnplayableFile()
    {
        const QString path = dir_.filePath(QStringLiteral("noise.mp4"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QByteArray(200000, '\x5a'));
        file.close();
        QSignalSpy failed(player_.get(), &PlayerSupervisor::failed);
        play(path);
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(failed[0][0].value<PlayerSupervisor::Failure>(),
                 PlayerSupervisor::Failure::Unplayable);
        QVERIFY(player_->processId() > 0);
    }

    void reportsAMissingProgram()
    {
        PlayerSupervisor broken(QStringLiteral("/nonexistent/player"));
        QSignalSpy failed(&broken, &PlayerSupervisor::failed);
        broken.load(clip_.toStdString());
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(failed[0][0].value<PlayerSupervisor::Failure>(),
                 PlayerSupervisor::Failure::CannotStart);
    }

private:
    using Pixel = std::array<int, 4>;

    static Pixel pixel(const VideoBuffer& buffer, QPoint at)
    {
        const auto stride = static_cast<size_t>(std::get<SharedMemoryLayout>(buffer.layout).stride);
        const size_t bytes = stride * static_cast<size_t>(buffer.size.height());
        void* memory = ::mmap(nullptr, bytes, PROT_READ, MAP_SHARED, buffer.fds[0].get(), 0);
        if (memory == MAP_FAILED)
        {
            return {};
        }
        const auto* color = static_cast<const uchar*>(memory) +
                            stride * static_cast<size_t>(at.y()) + static_cast<size_t>(at.x()) * 4;
        const Pixel result{color[0], color[1], color[2], color[3]};
        ::munmap(memory, bytes);
        return result;
    }

    void play(const QString& path)
    {
        player_->load(QFile::encodeName(path).toStdString());
        player_->setProperty(QStringLiteral("ao"), QStringLiteral("null"));
    }

    QTemporaryDir dir_;
    QString clip_;
    std::unique_ptr<PlayerSupervisor> player_;
};

QTEST_GUILESS_MAIN(TestPlayerProcess)
#include "TestPlayerProcess.moc"
