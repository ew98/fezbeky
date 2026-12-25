// SPDX-License-Identifier: MIT
#include "catalog/UnreadableFiles.hpp"

#include <QTest>

using namespace fezbeky;

class TestUnreadableFiles : public QObject
{
    Q_OBJECT

private slots:
    void aScanReplacesOnlyItsOwnFolder()
    {
        UnreadableFiles files;
        files.replace("/films",
                      {QStringLiteral("/films/a.mp4"), QStringLiteral("/films/new/b.mp4")});
        files.replace("/films 2", {QStringLiteral("/films 2/c.mp4")});
        files.replace("/films/new", {QStringLiteral("/films/new")}); // now the folder itself
        QCOMPARE(files.list(),
                 QStringList({QStringLiteral("/films/a.mp4"), QStringLiteral("/films 2/c.mp4"),
                              QStringLiteral("/films/new")}));
        files.replace("/films", {});
        QCOMPARE(files.list(), QStringList{QStringLiteral("/films 2/c.mp4")});
    }

    void foldersNoLongerInTheListAreForgotten()
    {
        UnreadableFiles files;
        files.replace("/", {QStringLiteral("/a.mp4"), QStringLiteral("/films/b.mp4")});
        files.keepOnly({"/"});
        QCOMPARE(files.list().size(), 2);
        files.keepOnly({"/music", "/films"});
        QCOMPARE(files.list(), QStringList{QStringLiteral("/films/b.mp4")});
        files.keepOnly({});
        QCOMPARE(files.list(), QStringList());
    }
};

QTEST_GUILESS_MAIN(TestUnreadableFiles)
#include "TestUnreadableFiles.moc"
