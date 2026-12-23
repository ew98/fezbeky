// SPDX-License-Identifier: MIT
#include "core/PictureStrip.hpp"
#include "decoder/VideoReader.hpp"
#include "duplicates/StripComparer.hpp"

#include <QBuffer>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

using namespace fezbeky;

// Compares real encodes of the same and of different videos, with the pictures the app makes.
class TestStripComparer : public QObject
{
    Q_OBJECT

private:
    // Another number makes other films, to try the comparison on more than one.
    const int kFirst = qMax(1, qEnvironmentVariableIntValue("FEZBEKY_FILM"));
    QTemporaryDir dir_;
    QString original_;
    int looked_ = 0; // pictures read in full

    static bool ffmpeg(const QStringList& arguments)
    {
        return QProcess::execute(QStringLiteral("ffmpeg"),
                                 QStringList{QStringLiteral("-v"), QStringLiteral("error"),
                                             QStringLiteral("-y")} +
                                     arguments) == 0;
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

    // Two minutes of changing scenes. The first few, as many as shared, are those of the original.
    QString film(const QString& name, int seed, int shared)
    {
        static constexpr int kLengths[] = {7, 13, 4, 11, 9, 6, 15, 5, 12, 8, 10, 3, 9, 8};
        QStringList arguments;
        QString joined;
        int scene = 0;
        for (const int length : kLengths)
        {
            const int own = (scene < shared ? kFirst * 100 : seed * 100) + scene;
            arguments << QStringLiteral("-f") << QStringLiteral("lavfi") << QStringLiteral("-i")
                      << QStringLiteral("gradients=s=320x180:rate=10:speed=0.01:n=%1:seed=%2:"
                                        "duration=%3")
                                 .arg(3 + own % 5)
                                 .arg(own + 1)
                                 .arg(length) +
                             colours(own + 1);
            joined += QStringLiteral("[%1:v]").arg(scene++);
        }
        const QString file = dir_.filePath(name);
        if (QFile::exists(file))
        {
            return file;
        }
        arguments << QStringLiteral("-filter_complex")
                  << joined + QStringLiteral("concat=n=%1:v=1").arg(scene) << QStringLiteral("-c:v")
                  << QStringLiteral("libx264") << QStringLiteral("-preset")
                  << QStringLiteral("ultrafast") << QStringLiteral("-pix_fmt")
                  << QStringLiteral("yuv420p") << file;
        return ffmpeg(arguments) ? file : QString();
    }

    static std::optional<StripComparer::Video> read(const QString& file)
    {
        VideoReader reader(file.toStdString());
        const std::int64_t length = reader.properties().durationMs;
        const auto pictures = reader.strip(192,
                                           []
                                           {
                                               return true;
                                           });
        QByteArray bytes = PictureStrip::pack(*pictures);
        QBuffer strip(&bytes);
        strip.open(QIODevice::ReadOnly);
        auto video = StripComparer::read(strip);
        if (video)
        {
            video->lengthMs = length;
        }
        return video;
    }

    int percent(const QString& a, const QString& b)
    {
        const auto first = read(a);
        const auto second = read(b);
        if (!first || !second)
        {
            return -1;
        }
        const bool longer = StripComparer::isLonger(*first, *second);
        VideoReader whole((longer ? a : b).toStdString());
        looked_ = 0;
        return StripComparer::percent(longer ? *second : *first, longer ? *first : *second,
                                      [&](const std::vector<std::int64_t>& times)
                                      {
                                          looked_ += static_cast<int>(times.size());
                                          return whole.picturesAt(96, times,
                                                                  []
                                                                  {
                                                                      return true;
                                                                  });
                                      });
    }

private slots:
    void initTestCase()
    {
        original_ = film(QStringLiteral("original.mp4"), kFirst, 0);
        QVERIFY(!original_.isEmpty());
    }

    void versionsOfOneVideoAreAlike_data()
    {
        QTest::addColumn<QString>("options");
        QTest::addColumn<QString>("name");
        QTest::newRow("same") << "-c copy" << "same.mp4";
        QTest::newRow("smaller") << "-vf scale=160:90 -c:v libx264 -crf 35" << "small.mp4";
        QTest::newRow("old format") << "-vf scale=240:180 -c:v mpeg4 -b:v 200k -g 120" << "old.avi";
        QTest::newRow("other keyframes") << "-c:v libx264 -g 37 -sc_threshold 0" << "keys.mkv";
        QTest::newRow("brighter") << "-vf eq=brightness=0.1:contrast=0.8 -c:v libx264"
                                  << "bright.mp4";
        QTest::newRow("start cut off") << "-ss 33 -c:v libx264" << "late.mp4";
        QTest::newRow("only the middle") << "-ss 25 -t 50 -c:v libx264" << "middle.mp4";
    }

    void versionsOfOneVideoAreAlike()
    {
        QFETCH(QString, options);
        QFETCH(QString, name);
        const QString file = dir_.filePath(name);
        QVERIFY(ffmpeg(QStringList{QStringLiteral("-i"), original_} + options.split(u' ') +
                       QStringList{file}));
        const int forward = percent(original_, file);
        qInfo("%d%%, looking at %d pictures", forward, looked_);
        QVERIFY2(forward >= 80, qPrintable(QString::number(forward)));
        const int backward = percent(file, original_);
        QVERIFY2(backward >= 80, qPrintable(QString::number(backward)));
    }

    void otherVideosAreNot()
    {
        for (int seed = kFirst + 1; seed <= kFirst + 4; ++seed)
        {
            const int alike =
                percent(original_, film(QStringLiteral("other%1.mp4").arg(seed), seed, 0));
            qInfo("%d%%, looking at %d pictures", alike, looked_);
            QVERIFY2(alike >= 0 && alike <= 20, qPrintable(QString::number(alike)));
        }
    }

    // Different videos that have the same shape or light.
    void lookAlikesAreNot_data()
    {
        QTest::addColumn<QString>("look"); // what is done to both
        QTest::addColumn<int>("seconds");
        const QString sides = QStringLiteral("scale=100:180,pad=320:180:110:0:black");
        const QString head = QStringLiteral(
            "format=yuv420p,geq=lum='16+(lum(X,Y)*0.25+150)*exp(-(pow((X-160)/55,2)+pow((Y-100)/"
            "60,2)))':cb='cb(X,Y)':cr='cr(X,Y)'");
        QTest::newRow("bars at the sides") << sides << 120;
        QTest::newRow("bars above and below")
            << QStringLiteral("scale=320:100,pad=320:180:0:40:black") << 120;
        QTest::newRow("white bars")
            << QStringLiteral("scale=100:180,pad=320:180:110:0:white") << 120;
        QTest::newRow("light in the middle") << head << 120;
        QTest::newRow("bars, short") << sides << 12;
        QTest::newRow("light in the middle, short") << head << 12;
        QTest::newRow("short") << QStringLiteral("null") << 12;
    }

    void lookAlikesAreNot()
    {
        QFETCH(QString, look);
        QFETCH(int, seconds);
        const auto shaped = [&](const QString& from, const QString& name)
        {
            const QString file = dir_.filePath(name);
            return ffmpeg({QStringLiteral("-i"), from, QStringLiteral("-t"),
                           QString::number(seconds), QStringLiteral("-vf"), look,
                           QStringLiteral("-c:v"), QStringLiteral("libx264"),
                           QStringLiteral("-preset"), QStringLiteral("ultrafast"), file})
                       ? file
                       : QString();
        };
        const QString one = shaped(original_, QStringLiteral("shaped.mp4"));
        int worst = 0;
        int unsure = 0;
        for (int seed = kFirst + 1; seed <= kFirst + 4; ++seed)
        {
            const QString two = shaped(film(QStringLiteral("other%1.mp4").arg(seed), seed, 0),
                                       QStringLiteral("shaped-other.mp4"));
            QVERIFY(!one.isEmpty() && !two.isEmpty());
            const int other = percent(one, two);
            worst = std::max(worst, other);
            unsure += other < 0 ? 1 : 0;
        }
        // The same video is still found.
        const QString small = dir_.filePath(QStringLiteral("shaped-small.mp4"));
        QVERIFY(ffmpeg({QStringLiteral("-i"), one, QStringLiteral("-vf"),
                        QStringLiteral("scale=160:90"), QStringLiteral("-crf"),
                        QStringLiteral("33"), small}));
        const int same = percent(one, small);
        qInfo("other videos up to %d%%, %d of 4 unsure, the same one %d%%", worst, unsure, same);
        // Bars must not be enough to mention a long video. Little else than a light may be.
        QVERIFY2(unsure == 0 || seconds < 60 || !look.contains(u"pad="),
                 qPrintable(QString::number(unsure)));
        QVERIFY2(worst <= 20, qPrintable(QString::number(worst)));
        // With little changing in a few seconds there may be nothing to tell it by, but it
        // is mentioned.
        QVERIFY2(same >= 80 || (same <= -50 && seconds < 60 && look != u"null"),
                 qPrintable(QString::number(same)));
    }

    void aSharedStartCountsInPart()
    {
        // 65 of 120 seconds
        const int alike = percent(original_, film(QStringLiteral("half.mp4"), kFirst + 5, 7));
        qInfo("%d%%, looking at %d pictures", alike, looked_);
        QVERIFY2(alike >= 40 && alike <= 70, qPrintable(QString::number(alike)));
    }

    void plainPicturesAreNoEvidence()
    {
        const QString file = dir_.filePath(QStringLiteral("black.mp4"));
        QVERIFY(ffmpeg(
            QStringLiteral("-f lavfi -i color=black:s=320x180:d=60 -c:v libx264").split(u' ') +
            QStringList{file}));
        QVERIFY(!read(file));
        QByteArray damaged("not a strip");
        QBuffer strip(&damaged);
        QVERIFY(strip.open(QIODevice::ReadOnly));
        QVERIFY(!StripComparer::read(strip));
    }
};

QTEST_GUILESS_MAIN(TestStripComparer)
#include "TestStripComparer.moc"
