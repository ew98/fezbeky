// SPDX-License-Identifier: MIT
#include "library/FolderPath.hpp"

#include <QDir>
#include <QTemporaryDir>
#include <QTest>

using namespace fezbeky;

class TestFolderPath : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir home_;

    QString at(const QString& name) const
    {
        return home_.filePath(name);
    }

private slots:
    void initTestCase()
    {
        qputenv("HOME", home_.path().toUtf8());
        for (const char* folder : {"Videos/Alps", "ends with a space ", "both", "both "})
        {
            QVERIFY(QDir(home_.path()).mkpath(QString::fromUtf8(folder)));
        }
        QFile file(at(QStringLiteral("file")));
        QVERIFY(file.open(QIODevice::WriteOnly));
    }

    void homeIsTilde()
    {
        QCOMPARE(FolderPath::existing(QStringLiteral("~")), home_.path());
        QCOMPARE(FolderPath::existing(QStringLiteral(" ~/Videos/ ")), at(QStringLiteral("Videos")));
    }

    // Found on 2026-12-24: "~nobody" became the home folder with "nobody" added to its name.
    void anotherUsersHomeIsNotMine()
    {
        QCOMPARE(FolderPath::expanded(QStringLiteral("~nobody/Videos")),
                 QStringLiteral("~nobody/Videos"));
        QVERIFY(QDir().mkpath(home_.path() + QStringLiteral("nobody")));
        const QString found = FolderPath::existing(QStringLiteral("~nobody"));
        QVERIFY(QDir().rmdir(home_.path() + QStringLiteral("nobody")));
        QCOMPARE(found, QString());
    }

    // Found on 2026-12-24: a folder whose name ends in a space couldn't be added.
    void spacesCountIfTheNameHasThem()
    {
        QCOMPARE(FolderPath::existing(at(QStringLiteral("ends with a space "))),
                 at(QStringLiteral("ends with a space ")));
        QCOMPARE(FolderPath::existing(at(QStringLiteral("both "))), at(QStringLiteral("both ")));
        QCOMPARE(FolderPath::existing(at(QStringLiteral("both"))), at(QStringLiteral("both")));
        QCOMPARE(FolderPath::existing(QStringLiteral("  ") + at(QStringLiteral("Videos  "))),
                 at(QStringLiteral("Videos")));
    }

    void onlyFoldersThatAreThere()
    {
        for (const QString& typed : {QString(), QStringLiteral(" "), QStringLiteral("Videos"),
                                     at(QStringLiteral("file")), at(QStringLiteral("nothing"))})
        {
            QCOMPARE(FolderPath::existing(typed), QString());
        }
    }

    void theNearestParentIsThere()
    {
        QCOMPARE(FolderPath::nearestParent(at(QStringLiteral("Videos/Alps"))),
                 at(QStringLiteral("Videos")));
        QCOMPARE(FolderPath::nearestParent(at(QStringLiteral("Videos/gone/also gone/"))),
                 at(QStringLiteral("Videos")));
        QCOMPARE(FolderPath::nearestParent(QStringLiteral("/nowhere/at all")), QStringLiteral("/"));
        QCOMPARE(FolderPath::nearestParent(QStringLiteral("/")), QStringLiteral("/"));
    }
};

QTEST_GUILESS_MAIN(TestFolderPath)
#include "TestFolderPath.moc"
