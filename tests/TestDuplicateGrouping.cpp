// SPDX-License-Identifier: MIT
#include "duplicates/DuplicateGrouping.hpp"

#include <QStringList>
#include <QTest>

using namespace fezbeky;

class TestDuplicateGrouping : public QObject
{
    Q_OBJECT

private:
    std::vector<DuplicateGrouping::Set> sets_;
    DuplicateGrouping::Percentages percentages_;
    QHash<std::int64_t, DuplicateGrouping::VideoFacts> facts_;

    // Adds a video with this many identical files. Files get ids 10, 11... for video 1, 20, 21...
    // for video 2.
    void video(std::int64_t id, int seconds, int pixels, std::int64_t size, int files = 1)
    {
        DuplicateGrouping::Set set;
        for (int i = 0; i < files; ++i)
        {
            set.push_back({static_cast<int>(id) * 10 + i, id, sets_.size(), {{}, size, 0}});
        }
        sets_.push_back(set);
        facts_.insert(id, {seconds * 1000, pixels});
    }

    // The file ids of each group, such as "10 11 20"; those that only might belong get a "?".
    QStringList groups(int leastAlike) const
    {
        QStringList result;
        for (const DuplicateGroup& group :
             DuplicateGrouping::group(sets_, percentages_, facts_, leastAlike))
        {
            QStringList ids;
            for (const DuplicateFile& file : group.files)
            {
                ids.append(QString::number(file.id) +
                           (group.unsure.contains(file.set) ? QStringLiteral("?") : QString()));
            }
            result.append(ids.join(u' '));
        }
        return result;
    }

private slots:
    void init()
    {
        sets_.clear();
        percentages_ = {};
        facts_.clear();
    }

    void identicalFilesAreAlwaysListed()
    {
        video(1, 60, 100, 1000, 2);
        video(2, 60, 100, 1000);
        QCOMPARE(groups(100), QStringList{"10 11"});
        QCOMPARE(groups(30), QStringList{"10 11"});
    }

    void onlyVideosAlikeEnoughAreListed()
    {
        video(1, 60, 200, 1000);
        video(2, 60, 100, 500);
        percentages_.set(2, 1, 80); // the order of the two doesn't matter
        QCOMPARE(groups(80), QStringList{"10 20"});
        QCOMPARE(groups(81), QStringList());
        percentages_.set(1, 2, 100); // even then their files differ
        QCOMPARE(groups(100), QStringList());
    }

    void everyVideoIsComparedWithTheLongest()
    {
        video(1, 60, 100, 1000);
        video(2, 50, 100, 900);
        video(3, 40, 100, 800);
        percentages_.set(1, 2, 90);
        percentages_.set(2, 3, 90); // but 3 isn't alike to 1, which 2 is listed with
        QCOMPARE(groups(80), QStringList{"10 20"});
    }

    void theBestOneToKeepComesFirst()
    {
        video(1, 100, 100, 1000);
        video(2, 96, 400, 500);  // nearly as long, and sharper
        video(3, 100, 400, 700); // as sharp, and larger
        video(4, 50, 900, 9000); // the sharpest, but only half of it
        percentages_.set(1, 2, 90);
        percentages_.set(1, 3, 90);
        percentages_.set(1, 4, 90);
        QCOMPARE(groups(80), QStringList{"30 20 10 40"});
    }

    void unsureOnesComeLast()
    {
        video(1, 60, 100, 1000);
        video(2, 60, 900, 9000);
        video(3, 60, 100, 500);
        percentages_.set(1, 2, -70);
        percentages_.set(1, 3, 90);
        QCOMPARE(groups(80), QStringList{"10 30 20?"});
        QCOMPARE(groups(100), QStringList());
    }

    void unsureOnesStayWithTheirOwnGroup()
    {
        video(1, 90, 100, 1000);
        video(2, 80, 100, 1000);
        video(3, 70, 100, 1000);
        percentages_.set(1, 3, -70);
        percentages_.set(2, 3, 90); // 3 surely belongs to 2
        QCOMPARE(groups(80), QStringList{"20 30"});
    }

    void whatFreesTheMostComesFirst()
    {
        video(1, 60, 100, 1000, 2);
        video(2, 60, 100, 700, 3); // two extra files of 700
        video(3, 60, 100, 1200, 2);
        QCOMPARE(groups(100), (QStringList{"20 21 22", "30 31", "10 11"}));
    }

    void videosWithoutFilesLeftAreSkipped()
    {
        video(1, 60, 100, 1000);
        video(2, 60, 100, 1000);
        percentages_.set(1, 2, 90);
        sets_[0].clear(); // moved to the Trash
        QCOMPARE(groups(80), QStringList());
    }
};

QTEST_GUILESS_MAIN(TestDuplicateGrouping)
#include "TestDuplicateGrouping.moc"
