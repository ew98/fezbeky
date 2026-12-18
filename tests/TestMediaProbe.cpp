// SPDX-License-Identifier: MIT
#include "media/MediaProbe.h"

#include <QBuffer>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

using namespace fezbeky;

// Posters from videos that play fine but are awkward to take a picture from.
class TestMediaProbe : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir dir_;

    QString make(const QString& name, const QStringList& arguments)
    {
        const QString file = dir_.filePath(name);
        const int code = QProcess::execute(
            QStringLiteral("ffmpeg"), QStringList{QStringLiteral("-v"), QStringLiteral("error")} +
                                          arguments + QStringList{file});
        return code == 0 ? file : QString();
    }

    static bool hasPoster(const QString& file)
    {
        return MediaFile(file.toStdString()).poster(480).startsWith("RIFF");
    }

private slots:
    void onlyOneKeyframe()
    {
        // Reaching 10% means decoding thousands of frames from the start.
        const QString file = make(
            QStringLiteral("onekey.mp4"),
            QStringLiteral("-f lavfi -i testsrc2=size=160x90:rate=60:duration=400 -c:v libx264 "
                           "-preset ultrafast -g 99999 -keyint_min 99999 -sc_threshold 0 "
                           "-pix_fmt yuv420p")
                .split(u' '));
        QVERIFY(!file.isEmpty());
        QVERIFY(hasPoster(file));
    }

    void pictureEndsLongBeforeTheSound()
    {
        const QString file =
            make(QStringLiteral("shortpicture.mp4"),
                 QStringLiteral("-f lavfi -i testsrc2=size=160x90:rate=10:duration=3 -f lavfi -i "
                                "sine=duration=100 -c:v libx264 -pix_fmt yuv420p -c:a aac")
                     .split(u' '));
        QVERIFY(!file.isEmpty());
        QVERIFY(hasPoster(file));
    }

    void everyPictureSizeIsSafe_data()
    {
        QTest::addColumn<QString>("size");
        for (const char* size : {"424x316", "220x480", "424x432", "204x360", "348x480", "320x180",
                                 "854x480", "1080x1920", "606x1080", "178x144"})
        {
            QTest::newRow(size) << QString::fromLatin1(size);
        }
    }

    void everyPictureSizeIsSafe()
    {
        // The scaler writes whole blocks of pixels, past the end of a row whose width isn't a
        // multiple of the block. The heap checker stops the test if it leaves the buffer.
        QFETCH(QString, size);
        const QString file =
            make(size + QStringLiteral(".mp4"),
                 QStringLiteral("-f lavfi -i testsrc2=size=%1:rate=10:duration=10 -c:v libx264 "
                                "-preset ultrafast -pix_fmt yuv420p")
                     .arg(size)
                     .split(u' '));
        QVERIFY(!file.isEmpty());
        for (int i = 0; i < 10; ++i)
        {
            QVERIFY(hasPoster(file));
        }
    }

    void stripCoversTheWholeVideo_data()
    {
        QTest::addColumn<QString>("options");
        QTest::addColumn<QString>("name");
        // Keyframes every 5 s; only one, at the start; and times that don't begin at zero.
        QTest::newRow("usual") << "-g 50 -keyint_min 50 -sc_threshold 0" << "usual.mp4";
        QTest::newRow("one keyframe") << "-g 9999 -keyint_min 9999 -sc_threshold 0" << "single.mkv";
        QTest::newRow("transport stream") << "-g 50 -output_ts_offset 100" << "offset.ts";
    }

    void stripCoversTheWholeVideo()
    {
        QFETCH(QString, options);
        QFETCH(QString, name);
        const QString file =
            make(name, (QStringLiteral("-f lavfi -i testsrc2=size=424x316:rate=10:duration=60 "
                                       "-c:v libx264 -preset ultrafast -pix_fmt yuv420p ") +
                        options)
                           .split(u' '));
        QVERIFY(!file.isEmpty());
        MediaFile media(file.toStdString());
        const auto pictures = media.strip(192,
                                          []
                                          {
                                              return true;
                                          });
        QVERIFY(pictures.has_value());
        QVERIFY2(pictures->size() >= 9, qPrintable(QString::number(pictures->size())));
        std::int64_t last = -1;
        for (const PictureStrip::Picture& picture : *pictures)
        {
            QVERIFY(picture.image.startsWith("RIFF"));
            QVERIFY2(picture.timeMs > last && picture.timeMs - last < 11000,
                     qPrintable(QStringLiteral("%1 after %2").arg(picture.timeMs).arg(last)));
            last = picture.timeMs;
        }
        QVERIFY(pictures->front().timeMs < 500);
        QVERIFY(last >= 50000 && last < 60000);

        int asked = 0;
        QVERIFY(!media
                     .strip(192,
                            [&]
                            {
                                return ++asked < 3;
                            })
                     .has_value());
        QCOMPARE(asked, 3);
    }

    void stripFileRejectsDamage()
    {
        QByteArray bytes = PictureStrip::pack({{0, "first"}, {5000, "second"}});
        QBuffer good(&bytes);
        QVERIFY(good.open(QIODevice::ReadOnly));
        QCOMPARE(PictureStrip::times(good), (QList<qint64>{0, 5000}));
        QCOMPARE(PictureStrip::image(good, 1), QByteArray("second"));
        QVERIFY(PictureStrip::image(good, 2).isEmpty());
        QVERIFY(PictureStrip::image(good, -1).isEmpty());
        for (qsizetype length = 0; length < bytes.size(); ++length)
        {
            QByteArray cut = bytes.first(length);
            QBuffer damaged(&cut);
            QVERIFY(damaged.open(QIODevice::ReadOnly));
            QVERIFY(PictureStrip::times(damaged).isEmpty());
        }
        QByteArray huge = bytes;
        huge[8] = '\x7f'; // claims two billion pictures
        QBuffer damaged(&huge);
        QVERIFY(damaged.open(QIODevice::ReadOnly));
        QVERIFY(PictureStrip::times(damaged).isEmpty());
        QCOMPARE(PictureStrip::intervalMs(41000), 3416);
        QCOMPARE(PictureStrip::intervalMs(600000), 10000);
        QVERIFY(3 * 3600 * 1000 / PictureStrip::intervalMs(3 * 3600 * 1000) <= 360);
    }

    void soundOnlyHasNoPoster()
    {
        const QString file =
            make(QStringLiteral("sound.mp4"),
                 QStringLiteral("-f lavfi -i sine=duration=3 -c:a aac").split(u' '));
        QVERIFY(!file.isEmpty());
        QVERIFY(!hasPoster(file));
    }
};

QTEST_GUILESS_MAIN(TestMediaProbe)
#include "TestMediaProbe.moc"
