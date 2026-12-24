// SPDX-License-Identifier: MIT
#include "player/DrawingPace.hpp"
#include "player/PlaybackStats.hpp"
#include "player/StartPace.hpp"
#include "ui/ShownPace.hpp"

#include <QTest>

using namespace fezbeky;

class TestPlaybackStats : public QObject
{
    Q_OBJECT

private:
    static constexpr qint64 kMs = 1'000'000;

    // Frames at a regular pace, from now on. Returns the time after the last one.
    static qint64 play(PlaybackStats& stats, qint64 now, int frames, qint64 everyMs,
                       const PlaybackStats::Drawing& drawing = {2 * kMs, 3 * kMs, 1 * kMs},
                       qint64 waitedNs = 0)
    {
        for (int i = 0; i < frames; ++i)
        {
            stats.addFrame(now, drawing, waitedNs);
            now += everyMs * kMs;
        }
        return now;
    }

private slots:
    void showsBothRatesAndWhereTheTimeWent()
    {
        PlaybackStats stats;
        stats.setPlaying(true, 0);
        play(stats, 0, 126, 40, {2 * kMs, 3 * kMs, 1 * kMs}, 4 * kMs); // 1 s settling, then 4 s
        QCOMPARE(stats.text(25),
                 QStringLiteral("25 fps video, 25.0 fps shown in 4.0 s of steady playback; drawing "
                                "took 5.0 ms per frame, slowest 5.0 ms (2.0 ms preparing, 3.0 ms "
                                "waiting for the graphics card, which worked 1.0 ms); waited 4.0 "
                                "ms for the window"));
        QVERIFY(stats.text(24000.0 / 1001).startsWith(QStringLiteral("23.98 fps video, ")));
        QVERIFY(stats.text(0).startsWith(QStringLiteral("video of unknown frame rate, 25.0 fps")));
    }

    void skippedFramesShow()
    {
        PlaybackStats stats;
        stats.setPlaying(true, 0);
        play(stats, 0, 100, 80);
        QVERIFY(stats.text(25).contains(QStringLiteral("25 fps video, 12.5 fps shown")));
    }

    void pausesAndJumpsDontCount()
    {
        PlaybackStats stats;
        stats.setPlaying(true, 0);
        qint64 now = play(stats, 0, 76, 40); // 2 s count
        stats.setPlaying(false, now);
        stats.addFrame(now, {900 * kMs, 0, -1}, 0); // the window was resized, for example
        now += 60'000 * kMs;
        stats.setPlaying(true, now);
        now = play(stats, now, 76, 40);
        stats.disturb(now); // a jump: slow frames at first
        now = play(stats, now, 4, 240, {200 * kMs, 0, -1});
        play(stats, now + 40 * kMs, 76, 40);
        const QString text = stats.text(25);
        QVERIFY2(text.contains(QStringLiteral("25.0 fps shown")), qPrintable(text));
        QVERIFY2(text.contains(QStringLiteral("slowest 5.0 ms")), qPrintable(text));
    }

    void processorDrawingHasNoCard()
    {
        PlaybackStats stats;
        stats.setPlaying(true, 0);
        play(stats, 0, 100, 40, {2 * kMs, 0, -1});
        QVERIFY(!stats.text(25).contains(QStringLiteral("graphics card")));
    }

    void slowCardIsNoticed_data()
    {
        QTest::addColumn<double>("drawingMs");
        QTest::addColumn<double>("videoRate");
        QTest::addColumn<bool>("slow");
        QTest::newRow("borli") << 83.3 << 25.0 << true;
        QTest::newRow("nearly too slow") << 35.0 << 25.0 << false;
        QTest::newRow("just too slow") << 37.0 << 25.0 << true;
        QTest::newRow("fast") << 7.0 << 60.0 << false;
        QTest::newRow("more than a screen shows") << 12.0 << 120.0 << false;
        QTest::newRow("unknown rate") << 83.3 << 0.0 << true;
    }

    void slowCardIsNoticed()
    {
        QFETCH(double, drawingMs);
        QFETCH(double, videoRate);
        QFETCH(bool, slow);
        DrawingPace pace;
        for (int i = 1; i < DrawingPace::kFrames; ++i)
        {
            QVERIFY(!pace.tooSlow(qint64(drawingMs * kMs), videoRate));
        }
        QCOMPARE(pace.tooSlow(qint64(drawingMs * kMs), videoRate), slow);
    }

    void oneSlowFrameIsNotASlowCard()
    {
        DrawingPace pace;
        for (int i = 0; i < 4 * DrawingPace::kFrames; ++i)
        {
            QVERIFY(!pace.tooSlow((i == 10 ? 300 : 5) * kMs, 25));
        }
    }

    void hopelessCardIsNoticedAtOnce()
    {
        DrawingPace pace;
        for (int i = 1; i < DrawingPace::kHopelessFrames; ++i)
        {
            QVERIFY(!pace.hopeless(100 * kMs, 60));
        }
        QVERIFY(!pace.hopeless(20 * kMs, 60)); // one that isn't: count again
        for (int i = 1; i < DrawingPace::kHopelessFrames; ++i)
        {
            QVERIFY(!pace.hopeless(100 * kMs, 60));
        }
        QVERIFY(pace.hopeless(100 * kMs, 60));
        for (int i = 0; i < 50; ++i)
        {
            QVERIFY(!pace.hopeless(70 * kMs, 25)); // slow, but that takes a whole series to say
        }
    }

    void showsWhatReachesTheScreen()
    {
        ShownPace pace;
        QVERIFY(pace.text().isEmpty());
        qint64 now = 0;
        for (int i = 0; i < 101; ++i)
        {
            pace.addDrawing(30 * kMs);
            pace.addPicture(now, 4 * kMs);
            pace.addSkipped();
            now += (i == 50 ? 5000 : 50) * kMs; // a pause
        }
        QCOMPARE(
            pace.text(),
            QStringLiteral("20.0 pictures per second for 5.0 s, 101 skipped; 4.0 ms to get one "
                           "ready, 30.0 ms to draw the window"));
    }

    void shortPlaybackSaysSo()
    {
        PlaybackStats stats;
        stats.setPlaying(true, 0);
        play(stats, 0, 10, 40);
        QCOMPARE(stats.text(25),
                 QStringLiteral("25 fps video, too little steady playback to measure"));
    }

    void showsHowAVideoStarts()
    {
        StartPace pace;
        pace.addPicture(0); // before a video is opened
        QVERIFY(pace.text().isEmpty());

        pace.begin(100 * kMs);
        qint64 now = 180 * kMs;
        pace.addPicture(now, 70 * kMs);
        now += 95 * kMs;
        pace.addPicture(now, 3 * kMs, 12 * kMs);
        for (int i = 0; i < 100; ++i)
        {
            QCOMPARE(pace.isComplete(), now - 180 * kMs > StartPace::kLengthNs);
            now += 33 * kMs;
            pace.addPicture(now, 3 * kMs);
        }
        QCOMPARE(
            pace.text(),
            QStringLiteral("first picture after 80 ms, then one every 33 ms, 1 of 58 late, "
                           "the last 95 ms in; longest gap 95 ms (70 ms drawing, 12 ms waiting "
                           "for the window)"));

        // A pause ends it, but not before the first picture: mpv reports one while it opens a file.
        pace.begin(0);
        pace.end();
        for (int i = 0; i < 10; ++i)
        {
            pace.addPicture(i * 40 * kMs);
        }
        pace.end();
        QVERIFY(pace.isComplete());
        pace.addPicture(5000 * kMs);
        QCOMPARE(pace.text(),
                 QStringLiteral("first picture after 0 ms, then one every 40 ms, none late"));
    }
};

QTEST_GUILESS_MAIN(TestPlaybackStats)
#include "TestPlaybackStats.moc"
