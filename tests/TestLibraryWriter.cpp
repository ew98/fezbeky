// SPDX-License-Identifier: MIT
#include "catalog/LibraryWriter.hpp"
#include "db/Database.hpp"

#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace fezbeky;

class TestLibraryWriter : public QObject
{
    Q_OBJECT

private slots:
    // The window goes on when the library can't be opened, so everything it can ask for has to be
    // safe then, and whoever waits for an answer still has to get one.
    void aLibraryThatCannotOpenIsLeftAlone()
    {
        QTemporaryDir dir;
        const QByteArray damaged(5000, 'x');
        QFile file(dir.filePath(QStringLiteral("library.db")));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(damaged), damaged.size());
        file.close();

        const std::filesystem::path folder(dir.path().toStdString());
        LibraryWriter writer({folder / "library.db", folder / "derived.db", folder / "thumbnails"},
                             std::make_shared<UdisksIdentity>());
        QSignalSpy opened(&writer, &LibraryWriter::opened);
        writer.open();
        QCOMPARE(opened.count(), 1);
        QVERIFY(!opened[0][0].toBool());

        writer.createLabel(0, QStringLiteral("beach"), {1});
        writer.setLabel({1}, 1, true);
        writer.addLabelsOf(1, 2);
        writer.renameLabel(1, QStringLiteral("sea"));
        writer.deleteLabel(1);
        writer.savePosition(1, 1000);
        writer.apply(1, 1, {});
        writer.dropMissing();
        writer.forgetRemoved({1});
        writer.planFolder("/films");
        writer.changeRoot(QStringLiteral("/films"), QStringLiteral("/tmp"));
        writer.snapshot();

        QSignalSpy saved(&writer, &LibraryWriter::scanSaved);
        writer.finish(7, 1, {}, false, false);
        QCOMPARE(saved.count(), 1);
        QCOMPARE(saved[0][0].toLongLong(), 7);
        QSignalSpy planned(&writer, &LibraryWriter::planned);
        writer.sync({QStringLiteral("/films")});
        QCOMPARE(planned.count(), 1);
        QSignalSpy copies(&writer, &LibraryWriter::copiesFound);
        writer.findCopies();
        QCOMPARE(copies.count(), 1);

        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), damaged);
    }

    // Found on 2026-12-25: a search for duplicates first waits for the folders to be checked, and
    // waited forever if the library reported an error then.
    void aSyncThatFailsIsAnswered()
    {
        QTemporaryDir dir;
        const std::filesystem::path folder(dir.path().toStdString());
        LibraryWriter writer({folder / "library.db", folder / "derived.db", folder / "thumbnails"},
                             std::make_shared<UdisksIdentity>());
        writer.open();
        QSignalSpy planned(&writer, &LibraryWriter::planned);
        QSignalSpy syncFailed(&writer, &LibraryWriter::syncFailed);
        writer.sync({});
        QCOMPARE(planned.count(), 1);
        QCOMPARE(syncFailed.count(), 0);

        Database(folder / "library.db", Database::Mode::ReadWrite)
            .exec("ALTER TABLE root_folder RENAME TO gone");
        writer.sync({});
        QCOMPARE(planned.count(), 1);
        QCOMPARE(syncFailed.count(), 1);
    }
};

QTEST_GUILESS_MAIN(TestLibraryWriter)
#include "TestLibraryWriter.moc"
