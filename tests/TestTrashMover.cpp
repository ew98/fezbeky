// SPDX-License-Identifier: MIT
#include "FakeTrash.hpp"
#include "trash/TrashMover.hpp"

#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <fstream>
#include <memory>

using namespace fezbeky;

class TestTrashMover : public QObject
{
    Q_OBJECT

private:
    using Paths = std::vector<std::filesystem::path>;

    std::unique_ptr<QTemporaryDir> dir_;
    std::unique_ptr<FakeTrash> trash_;
    std::unique_ptr<TrashMover> mover_;
    Paths files_;

private slots:
    void init()
    {
        dir_ = std::make_unique<QTemporaryDir>();
        const std::filesystem::path folder(dir_->path().toStdString());
        std::filesystem::create_directory(folder / "trash");
        files_ = {folder / "one.mp4", folder / "two.mp4"};
        for (const std::filesystem::path& file : files_)
        {
            std::ofstream(file) << "video";
        }
        trash_ = std::make_unique<FakeTrash>(folder / "trash");
        mover_ = std::make_unique<TrashMover>(*trash_);
    }

    void cleanup()
    {
        mover_.reset();
        trash_.reset();
        dir_.reset();
    }

    void saysWhenEveryFileHasGone()
    {
        QSignalSpy finished(mover_.get(), &TrashMover::finished);
        QSignalSpy failed(mover_.get(), &TrashMover::failed);
        mover_->move(files_);
        QVERIFY(mover_->isMoving());
        mover_->move(files_); // ignored: still busy with them
        QCOMPARE(trash_->requests.size(), 1u);
        QTRY_COMPARE(finished.count(), 1);
        QCOMPARE(finished[0][0].value<Paths>(), files_);
        QCOMPARE(finished[0][1].toInt(), 0);
        QVERIFY(!mover_->isMoving());
        QTest::qWait(600); // only once
        QCOMPARE(finished.count(), 1);
        QCOMPARE(failed.count(), 0);
    }

    void givesUpOnAFileThatStays()
    {
        trash_->stuck = files_[1];
        mover_->setTimeout(700);
        QSignalSpy finished(mover_.get(), &TrashMover::finished);
        mover_->move(files_);
        QTest::qWait(400);
        QCOMPARE(finished.count(), 0); // it still waits for the second
        QTRY_COMPARE(finished.count(), 1);
        QCOMPARE(finished[0][0].value<Paths>(), Paths{files_[0]});
        QCOMPARE(finished[0][1].toInt(), 1);
        QVERIFY(std::filesystem::exists(files_[1]));
    }

    void saysWhenTheFileManagerCannotBeReached()
    {
        trash_->broken = true;
        QSignalSpy finished(mover_.get(), &TrashMover::finished);
        QSignalSpy failed(mover_.get(), &TrashMover::failed);
        mover_->move(files_);
        QCOMPARE(failed.count(), 1);
        QCOMPARE(failed[0][0].toString(), QStringLiteral("no file manager"));
        QVERIFY(!mover_->isMoving());

        trash_->broken = false; // and it can be tried again
        mover_->move(files_);
        QTRY_COMPARE(finished.count(), 1);
        QCOMPARE(failed.count(), 1);
    }

    void nothingToMoveAsksNobody()
    {
        mover_->move({});
        QVERIFY(!mover_->isMoving());
        QVERIFY(trash_->requests.empty());
    }
};

QTEST_GUILESS_MAIN(TestTrashMover)
#include "TestTrashMover.moc"
