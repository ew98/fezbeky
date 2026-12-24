// SPDX-License-Identifier: MIT
#include "core/AppSettings.hpp"
#include "core/PictureStrip.hpp"
#include "ui/PlayerController.hpp"

#include <QDir>
#include <QElapsedTimer>
#include <QProcess>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace fezbeky;

// The command layer, driving the real player process through the shared-memory video path.
class TestPlayerController : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir dir_;
    QString clip_;
    std::unique_ptr<AppSettings> settings_;
    std::unique_ptr<PlayerController> player_;

    void waitForPosition(double seconds)
    {
        QTRY_VERIFY2_WITH_TIMEOUT(qAbs(player_->position() - seconds) < 0.6,
                                  qPrintable(QString::number(player_->position())), 10000);
    }

private slots:
    void initTestCase()
    {
        clip_ = dir_.filePath(QStringLiteral("clip.mkv"));
        QCOMPARE(
            QProcess::execute(QStringLiteral("ffmpeg"),
                              {QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-f"),
                               QStringLiteral("lavfi"), QStringLiteral("-i"),
                               QStringLiteral("testsrc=size=160x90:rate=25:duration=40"),
                               QStringLiteral("-g"), QStringLiteral("25"), QStringLiteral("-c:v"),
                               QStringLiteral("libx264"), QStringLiteral("-pix_fmt"),
                               QStringLiteral("yuv420p"), clip_}),
            0);
    }

    void init()
    {
        settings_ = std::make_unique<AppSettings>(
            std::filesystem::path(dir_.filePath(QStringLiteral("settings.ini")).toStdString()));
        player_ =
            std::make_unique<PlayerController>(QStringLiteral(PLAYER_PROGRAM), settings_.get());
        PlayerSupervisor* supervisor = player_->player();
        supervisor->setVideoSize({160, 90});
        connect(supervisor, &PlayerSupervisor::frameReady, supervisor,
                [supervisor](int generation, int index)
                {
                    supervisor->releaseBuffer(generation, index);
                });
        player_->videoReady({}); // shared memory
        player_->open(clip_.toStdString(), 7, 10);
        QTRY_VERIFY_WITH_TIMEOUT(player_->duration() > 39, 10000);
        waitForPosition(10); // started where it was left
    }

    void cleanup()
    {
        player_.reset();
    }

    void seeksByPercentAndClampsToTheEnds()
    {
        player_->seekPercent(50);
        waitForPosition(20);
        player_->seekRelative(-1000, true);
        waitForPosition(0);
        player_->seekRelative(1000, true);
        QTRY_VERIFY_WITH_TIMEOUT(player_->position() > 39, 10000);
    }

    void replaysAfterTheEnd()
    {
        QVERIFY(!player_->hasEnded());
        player_->seekPercent(100);
        QTRY_VERIFY_WITH_TIMEOUT(player_->hasEnded(), 10000);
        QTRY_VERIFY(!player_->isPlaying());

        player_->togglePause(); // the button, Space or a click on the picture
        QVERIFY(!player_->hasEnded());
        QTRY_VERIFY_WITH_TIMEOUT(player_->isPlaying(), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(player_->position() > 0.2 && player_->position() < 5, 10000);

        // Again, but seeking back from the end: then it's an ordinary play.
        player_->seekPercent(100);
        QTRY_VERIFY_WITH_TIMEOUT(player_->hasEnded(), 10000);
        QTRY_VERIFY(!player_->isPlaying());
        player_->seekPercent(50);
        QVERIFY(!player_->hasEnded());
        waitForPosition(20);
        player_->togglePause();
        QTRY_VERIFY_WITH_TIMEOUT(player_->isPlaying(), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(player_->position() > 20.2, 10000);
        QVERIFY(player_->position() < 25);
        QVERIFY(!player_->hasEnded());
    }

    void previewsDontChangeWhereTheUserLeftOff()
    {
        QVERIFY(player_->previewPath().isEmpty());
        QSignalSpy stopped(player_.get(), &PlayerController::stopped);
        player_->preview(clip_.toStdString(), 7);
        QCOMPARE(stopped.count(), 1); // the video that was open before
        QCOMPARE(player_->previewPath(), clip_);
        QTRY_VERIFY_WITH_TIMEOUT(player_->duration() > 39, 10000);
        player_->seekPercent(50);
        waitForPosition(20);
        player_->close();
        QCOMPARE(stopped.count(), 1);
        QVERIFY(player_->previewPath().isEmpty());

        player_->open(clip_.toStdString(), 7, 10);
        QTRY_VERIFY_WITH_TIMEOUT(player_->duration() > 39, 10000);
        player_->close();
        QCOMPARE(stopped.count(), 2);
    }

    void picturesFollowThePositionAndCanBeJumpedTo()
    {
        QVERIFY(player_->strip().isEmpty());
        QCOMPARE(player_->stripIndex(), -1);
        const std::filesystem::path folder(dir_.path().toStdString());
        QFile file(QFile::decodeName(PictureStrip::file(folder, 7).c_str()));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(PictureStrip::pack({{0, "a"}, {8000, "b"}, {16000, "c"}, {24000, "d"}}));
        file.close();
        player_->setThumbnailFolder(folder);
        player_->stripMade(8); // another video
        QVERIFY(player_->strip().isEmpty());
        player_->stripMade(7); // made while this one plays
        QCOMPARE(player_->strip().size(), 4);
        QCOMPARE(player_->stripIndex(), 1); // playing from 10 s

        player_->togglePause();
        QTRY_VERIFY(!player_->isPlaying());
        player_->jumpPicture(1);
        player_->jumpPicture(1); // faster than the first seek finishes
        QCOMPARE(player_->stripIndex(), 3);
        waitForPosition(24);
        player_->jumpPicture(1); // none left
        waitForPosition(24);
        player_->jumpPicture(-1);
        waitForPosition(16);
        player_->seekTo(20);
        player_->jumpPicture(-1); // to the start of this one first
        waitForPosition(16);
        player_->seekTo(0.5);
        player_->jumpPicture(-1);
        waitForPosition(0);
        QCOMPARE(player_->stripIndex(), 0);
        QVERIFY(QFile::remove(file.fileName()));
    }

    void heldKeySeeksAddUpThenLandExactly()
    {
        player_->togglePause();
        QTRY_VERIFY(!player_->isPlaying());
        player_->seekPercent(25); // 10 s
        waitForPosition(10);
        for (int i = 0; i < 4; ++i)
        {
            player_->seekRelative(5, false, true); // key repeats arrive faster than seeks finish
        }
        player_->finishSeek();
        waitForPosition(30);
    }

    void needsQuietFromOpeningUntilItStops()
    {
        const auto wait = [this](bool quiet)
        {
            return QTest::qWaitFor(
                [this, quiet]
                {
                    return player_->needsQuiet() == quiet;
                },
                10000);
        };
        QVERIFY(player_->needsQuiet());
        player_->togglePause();
        QVERIFY(wait(false));
        player_->togglePause();
        QVERIFY(wait(true));
        player_->seekPercent(100);
        QVERIFY(wait(false)); // at the end
        player_->close();
        QVERIFY(!player_->needsQuiet());

        // From the first moment, before the player process even runs.
        bool atOnce = false;
        const auto connection = connect(player_.get(), &PlayerController::fileChanged, this,
                                        [&]
                                        {
                                            atOnce = player_->needsQuiet();
                                        });
        player_->open(clip_.toStdString(), 7, 0);
        QVERIFY(atOnce);
        disconnect(connection);

        // Not while a message says that a video can't be played.
        player_->open(dir_.filePath(QStringLiteral("missing.mkv")).toStdString(), 7, 0);
        QTRY_VERIFY_WITH_TIMEOUT(!player_->problem().isEmpty(), 10000);
        QVERIFY(!player_->needsQuiet());
    }

    void unusableCardIsRemembered()
    {
        const QByteArray card = "Some card; driver 1; kernel 2";
        const QDate day(2026, 12, 23);
        const std::filesystem::path file(dir_.filePath(QStringLiteral("card.ini")).toStdString());
        {
            AppSettings settings(file);
            QVERIFY(!settings.isUnusableCard(card, day));
            settings.rememberUnusableCard({}, day); // no card
            QVERIFY(!settings.isUnusableCard({}, day));
            settings.rememberUnusableCard(card, day);
        }
        AppSettings settings(file); // the app was started again
        QVERIFY(settings.isUnusableCard(card, day));
        QVERIFY(settings.isUnusableCard(card, day.addDays(29)));
        QVERIFY(!settings.isUnusableCard(card, day.addDays(30)));
        QVERIFY(!settings.isUnusableCard(card, day.addDays(-1))); // the clock was wrong
        QVERIFY(!settings.isUnusableCard("Some card; driver 2; kernel 2", day));
    }

    // Two starts of the app with the same slow card.
    void slowCardIsNotTriedAgainAfterARestart()
    {
        const QStringList nodes =
            QDir(QStringLiteral("/dev/dri")).entryList({QStringLiteral("renderD*")}, QDir::System);
        if (nodes.isEmpty())
        {
            QSKIP("no graphics device");
        }
        const QByteArray node = "/dev/dri/" + nodes.first().toLocal8Bit();
        qputenv("FEZBEKY_SLOW_CARD_MS", "100");
        const auto restore = qScopeGuard(
            []
            {
                qunsetenv("FEZBEKY_SLOW_CARD_MS");
            });
        QList<bool> cardUsed;
        QElapsedTimer sinceOpened;
        qint64 switchedAfter = 0;
        for (int start = 0; start < 2; ++start)
        {
            player_ =
                std::make_unique<PlayerController>(QStringLiteral(PLAYER_PROGRAM), settings_.get());
            PlayerSupervisor* supervisor = player_->player();
            supervisor->setVideoSize({160, 90});
            int frames = 0;
            connect(supervisor, &PlayerSupervisor::frameReady, supervisor,
                    [&frames, supervisor](int generation, int index)
                    {
                        ++frames;
                        supervisor->releaseBuffer(generation, index);
                    });
            connect(supervisor, &PlayerSupervisor::rendererChosen, supervisor,
                    [&](bool gpu, const QString&)
                    {
                        cardUsed.append(gpu);
                        switchedAfter = sinceOpened.elapsed();
                    });
            sinceOpened.start();
            player_->videoReady(node, "this card");
            player_->open(clip_.toStdString(), 7, 0);
            QTRY_VERIFY_WITH_TIMEOUT(!cardUsed.isEmpty(), 10000);
            if (start == 0 && !cardUsed.first())
            {
                QSKIP("the graphics device can't share pictures");
            }
            if (start == 0)
            {
                QTRY_COMPARE_WITH_TIMEOUT(cardUsed, QList<bool>({true, false}), 10000);
                QVERIFY2(switchedAfter < 3000, qPrintable(QString::number(switchedAfter)));
            }
            QTRY_VERIFY_WITH_TIMEOUT(frames > 30, 10000);
        }
        QCOMPARE(cardUsed, QList<bool>({true, false, false})); // the processor from the beginning
    }

    void volumeIsLimitedAndRemembered()
    {
        QSignalSpy notices(player_.get(), &PlayerController::notice);
        player_->setVolume(90);
        player_->changeVolume(25);
        QCOMPARE(player_->volume(), 100);
        QCOMPARE(notices.last().at(0).toString(), QStringLiteral("Volume 100%"));
        player_->toggleMute();
        QVERIFY(player_->isMuted());
        AppSettings reopened(
            std::filesystem::path(dir_.filePath(QStringLiteral("settings.ini")).toStdString()));
        QCOMPARE(reopened.volume(), 100);
        QVERIFY(reopened.muted());
        player_->toggleMute();
    }

    void reportsWhereItStopped()
    {
        QSignalSpy stopped(player_.get(), &PlayerController::stopped);
        player_->seekPercent(50);
        waitForPosition(20);
        player_->close();
        QCOMPARE(stopped.count(), 1);
        QCOMPARE(stopped.first().at(0).toLongLong(), 7);
        QVERIFY(qAbs(stopped.first().at(1).toDouble() - 20) < 1);
    }

    // Found on 2026-12-24: S said nothing in a video without subtitles, and its message appeared
    // in the next video. The same went for A and the sound.
    void missingTracksAreToldAtOnce()
    {
        QSignalSpy notice(player_.get(), &PlayerController::notice);
        const auto press = [&](void (PlayerController::*cycle)())
        {
            notice.clear();
            (player_.get()->*cycle)();
            return notice.isEmpty() ? QString() : notice[0][0].toString();
        };
        QTRY_COMPARE(press(&PlayerController::cycleSubtitles), QStringLiteral("No subtitles"));
        QTRY_COMPARE(press(&PlayerController::cycleAudio), QStringLiteral("No audio"));

        // Known again for the next video, though it has the same tracks: none.
        const auto openNext = [&](const QString& file)
        {
            player_->open(file.toStdString(), 8, 0);
            notice.clear();
            QTRY_VERIFY_WITH_TIMEOUT(player_->position() > 0.3, 10000);
            QTest::qWait(400);
            QCOMPARE(notice.count(), 0); // nothing left over
        };
        openNext(clip_);
        QCOMPARE(press(&PlayerController::cycleSubtitles), QStringLiteral("No subtitles"));

        // One with subtitles and sound tells which.
        const QString words = dir_.filePath(QStringLiteral("words.srt"));
        QFile file(words);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("1\n00:00:01,000 --> 00:00:30,000\nHello\n");
        file.close();
        const QString talking = dir_.filePath(QStringLiteral("talking.mkv"));
        QCOMPARE(QProcess::execute(
                     QStringLiteral("ffmpeg"),
                     {QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error"),
                      QStringLiteral("-i"), clip_, QStringLiteral("-f"), QStringLiteral("lavfi"),
                      QStringLiteral("-i"), QStringLiteral("sine=duration=40"),
                      QStringLiteral("-i"), words, QStringLiteral("-c:v"), QStringLiteral("copy"),
                      QStringLiteral("-metadata:s:s:0"), QStringLiteral("title=Plain"), talking}),
                 0);
        openNext(talking);
        notice.clear();
        player_->cycleSubtitles();
        QTRY_VERIFY(!notice.isEmpty());
        const QString first = notice[0][0].toString();
        notice.clear();
        player_->cycleSubtitles();
        QTRY_VERIFY(!notice.isEmpty());
        const QStringList both{first, notice[0][0].toString()};
        QVERIFY2(both.contains(QStringLiteral("Subtitles off")), qPrintable(both.join(u'|')));
        QVERIFY2(both.filter(QStringLiteral("Subtitles: Plain")).size() == 1,
                 qPrintable(both.join(u'|')));

        // Closed before the player has answered: nothing is left for the next one.
        player_->cycleSubtitles();
        openNext(clip_);
    }

    void refusesCommandsOutsidePlayback()
    {
        // Sent straight to the process, as a compromised app would.
        player_->player()->command({QStringLiteral("loadfile"), QStringLiteral("/etc/passwd")});
        player_->player()->command(
            {QStringLiteral("run"), QStringLiteral("touch"), dir_.filePath(QStringLiteral("ran"))});
        player_->player()->setProperty(QStringLiteral("stream-open-filename"),
                                       QStringLiteral("/etc/hosts"));
        QTest::qWait(500);
        QVERIFY(!QFile::exists(dir_.filePath(QStringLiteral("ran"))));
        QVERIFY(player_->duration() > 39); // still the same video
        QCOMPARE(player_->problem(), QString());
    }
};

QTEST_MAIN(TestPlayerController)
#include "TestPlayerController.moc"
