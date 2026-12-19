// SPDX-License-Identifier: MIT
#include "player/PlayerSupervisor.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <csignal>

#include <sys/mman.h>

using namespace fezbeky;

class TestPlayerProcess : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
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
            static_cast<size_t>(buffer->description[QStringLiteral("stride")].toInteger()) * 180;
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
