// SPDX-License-Identifier: MIT
#include "media/MediaProbe.h"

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
