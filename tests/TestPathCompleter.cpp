// SPDX-License-Identifier: MIT
#include "ui/PathCompleter.hpp"

#include <QDir>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace fezbeky;

class TestPathCompleter : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir dir_;

    QString at(const QString& rel) const
    {
        return dir_.filePath(rel);
    }

private slots:
    void initTestCase()
    {
        for (const char* folder :
             {"Videos", "My Videos", "music", "Movies 2", "Movies 10", ".hidden", "Camera/2024"})
        {
            QVERIFY(QDir(dir_.path()).mkpath(QString::fromUtf8(folder)));
        }
        QFile file(at(QStringLiteral("video.txt"))); // files are never suggested
        QVERIFY(file.open(QIODevice::WriteOnly));
    }

    void namesMatchLoosely()
    {
        QVERIFY(PathCompleter::score(QStringLiteral("Videos"), QStringLiteral("vid")) >= 0);
        QVERIFY(PathCompleter::score(QStringLiteral("My Videos"), QStringLiteral("mvs")) >= 0);
        QVERIFY(PathCompleter::score(QStringLiteral("Videos"), QStringLiteral("vx")) < 0);
        QVERIFY(PathCompleter::score(QStringLiteral("Videos"), QStringLiteral("sv")) < 0);
        // The start of a name beats the middle, the start of a word a letter inside one.
        QCOMPARE(PathCompleter::best({QStringLiteral("My Videos"), QStringLiteral("Videos")},
                                     QStringLiteral("vi")),
                 QStringList({QStringLiteral("Videos"), QStringLiteral("My Videos")}));
        QCOMPARE(PathCompleter::best({QStringLiteral("Archive"), QStringLiteral("My Videos")},
                                     QStringLiteral("v")),
                 QStringList({QStringLiteral("My Videos"), QStringLiteral("Archive")}));
        // Equal matches in the order people expect.
        QCOMPARE(PathCompleter::best({QStringLiteral("Movies 10"), QStringLiteral("Movies 2")},
                                     QStringLiteral("mov")),
                 QStringList({QStringLiteral("Movies 2"), QStringLiteral("Movies 10")}));
    }

    void suggestsFoldersOnDisk_data()
    {
        QTest::addColumn<QString>("typed");
        QTest::addColumn<QStringList>("expected");
        QTest::newRow("loose") << QStringLiteral("mvs")
                               << QStringList{QStringLiteral("My Videos/"),
                                              QStringLiteral("Movies 2/"),
                                              QStringLiteral("Movies 10/")};
        QTest::newRow("case ignored")
            << QStringLiteral("MUS") << QStringList{QStringLiteral("music/")};
        QTest::newRow("hidden only when asked")
            << QStringLiteral(".h") << QStringList{QStringLiteral(".hidden/")};
        QTest::newRow("inside") << QStringLiteral("Camera/")
                                << QStringList{QStringLiteral("Camera/2024/")};
        QTest::newRow("no match") << QStringLiteral("zzz") << QStringList{};
    }

    void suggestsFoldersOnDisk()
    {
        QFETCH(QString, typed);
        QFETCH(QStringList, expected);
        PathCompleter completer;
        QStringList full;
        for (const QString& rel : expected)
        {
            full.append(dir_.path() + u'/' + rel);
        }
        completer.complete(dir_.path() + u'/' + typed);
        if (full.isEmpty())
        {
            QTest::qWait(300);
            QVERIFY(completer.suggestions().isEmpty());
            return;
        }
        QTRY_COMPARE(completer.suggestions(), full);
    }

    void everythingWhenNothingIsTyped()
    {
        PathCompleter completer;
        completer.complete(dir_.path() + u'/');
        QTRY_COMPARE(completer.suggestions().size(), 6); // not the hidden one, nor the file
        QVERIFY(!completer.suggestions().contains(dir_.path() + QStringLiteral("/video.txt/")));
    }

    void homeIsTilde()
    {
        qputenv("HOME", dir_.path().toUtf8());
        PathCompleter completer;
        completer.complete(QStringLiteral("~/Cam"));
        QTRY_COMPARE(completer.suggestions(), QStringList{QStringLiteral("~/Camera/")});
        QCOMPARE(completer.folder(QStringLiteral("~/Camera/")), at(QStringLiteral("Camera")));
        QCOMPARE(completer.folder(QStringLiteral("~/Nothing")), QString());
        QCOMPARE(completer.folder(QStringLiteral("relative")), QString());
    }

    void onlyTheLatestCounts()
    {
        PathCompleter completer;
        completer.complete(dir_.path() + QStringLiteral("/vid"));
        completer.complete(dir_.path() + QStringLiteral("/mus"));
        QTRY_COMPARE(completer.suggestions(), QStringList{dir_.path() + QStringLiteral("/music/")});
        completer.complete(dir_.path() + QStringLiteral("/vid"));
        completer.clear();
        QTest::qWait(300);
        QVERIFY(completer.suggestions().isEmpty());
        // Not a path: nothing.
        completer.complete(QStringLiteral("vid"));
        QTest::qWait(300);
        QVERIFY(completer.suggestions().isEmpty());
    }
};

QTEST_GUILESS_MAIN(TestPathCompleter)
#include "TestPathCompleter.moc"
