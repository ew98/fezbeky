// SPDX-License-Identifier: MIT
#include "core/NaturalOrder.hpp"
#include "ui/LibraryModel.hpp"

#include <QSignalSpy>
#include <QTest>

using namespace fezbeky;

class TestLibraryModel : public QObject
{
    Q_OBJECT

private:
    enum : std::int64_t
    {
        kTravel = 100,
        kFamily = 101,
        kBeach = 200
    };

    static std::shared_ptr<LibrarySnapshot> library()
    {
        auto snapshot = std::make_shared<LibrarySnapshot>();
        auto add = [&](std::int64_t id, const char* title, const char* folder,
                       QList<std::int64_t> labels, LocationState state = LocationState::Present)
        {
            TileData tile;
            tile.id = id;
            tile.title = QString::fromUtf8(title);
            tile.folder = QString::fromUtf8(folder);
            tile.labelIds = labels;
            tile.state = state;
            tile.path = std::string("/videos/") + title + ".mp4";
            tile.durationMs = 95000;
            snapshot->videos.push_back(tile);
        };
        add(1, "Lesson 10", "Disk/Tutorials", {});
        add(2, "Lesson 2", "Disk/Tutorials", {});
        add(3, "beach day", "Disk/Holiday", {kTravel, kFamily, kBeach});
        add(4, "Alps", "Disk/Holiday", {kTravel});
        add(5, "fog", "Disk/Old", {});
        snapshot->labels = {{kTravel, LabelKind::Category, QStringLiteral("Travel"), 2},
                            {kFamily, LabelKind::Category, QStringLiteral("Family"), 1},
                            {kBeach, LabelKind::Tag, QStringLiteral("beach"), 1}};
        return snapshot;
    }

    // Every row as text: "# Heading (n)" or the tile titles joined by " | ".
    static QStringList layout(const LibraryModel& model)
    {
        QStringList rows;
        for (int r = 0; r < model.rowCount(); ++r)
        {
            const QModelIndex index = model.index(r);
            if (model.data(index, LibraryModel::HeaderRole).toBool())
            {
                rows.append(QStringLiteral("# %1 (%2)")
                                .arg(model.data(index, LibraryModel::HeadingRole).toString())
                                .arg(model.data(index, LibraryModel::HeadingCountRole).toInt()));
                continue;
            }
            QStringList titles;
            for (const QVariant& tile : model.data(index, LibraryModel::TilesRole).toList())
            {
                titles.append(tile.toMap().value(QStringLiteral("title")).toString());
            }
            rows.append(titles.join(QStringLiteral(" | ")));
        }
        return rows;
    }

    static QVariantMap tile(const LibraryModel& model, int row, int column)
    {
        return model.data(model.index(row), LibraryModel::TilesRole).toList().value(column).toMap();
    }

private slots:
    void naturalOrder()
    {
        QVERIFY(NaturalOrder::less(QStringLiteral("Lesson 2"), QStringLiteral("Lesson 10")));
        QVERIFY(NaturalOrder::less(QStringLiteral("alps"), QStringLiteral("Beach")));
        QVERIFY(NaturalOrder::less(QStringLiteral("x9"), QStringLiteral("x0010")));
        QVERIFY(NaturalOrder::less(QStringLiteral("ab"), QStringLiteral("abc")));
        QCOMPARE(NaturalOrder::compare(QStringLiteral("a"), QStringLiteral("a")), 0);
    }

    void flatGridIsTheDefault()
    {
        LibraryModel model;
        model.setColumns(3);
        model.setSnapshot(library());
        QCOMPARE(layout(model), (QStringList{"Alps | beach day | fog", "Lesson 2 | Lesson 10"}));
        QCOMPARE(model.videoCount(), 5);
    }

    void groupsByCategoryWithVideoInEachOne()
    {
        LibraryModel model;
        model.setColumns(4);
        model.setGroupBy(QStringLiteral("category"));
        model.setSnapshot(library());
        QCOMPARE(layout(model),
                 (QStringList{"# Family (1)", "beach day", "# Travel (2)", "Alps | beach day",
                              "# Uncategorized (3)", "fog | Lesson 2 | Lesson 10"}));
    }

    void groupsByTagAndFolder()
    {
        LibraryModel model;
        model.setColumns(4);
        model.setSnapshot(library());
        model.setGroupBy(QStringLiteral("tag"));
        QCOMPARE(layout(model).first(), QStringLiteral("# beach (1)"));
        QCOMPARE(layout(model).at(2), QStringLiteral("# Untagged (4)"));
        model.setGroupBy(QStringLiteral("folder"));
        QCOMPARE(layout(model),
                 (QStringList{"# Disk/Holiday (2)", "Alps | beach day", "# Disk/Old (1)", "fog",
                              "# Disk/Tutorials (2)", "Lesson 2 | Lesson 10"}));
    }

    void filtersByLabelAndSearch()
    {
        LibraryModel model;
        model.setColumns(4);
        model.setSnapshot(library());
        model.setFilterLabel(kTravel);
        QCOMPARE(layout(model), QStringList{"Alps | beach day"});
        QCOMPARE(model.totalCount(), 5);
        model.setFilterLabel(0);
        model.setSearch(QStringLiteral("tutorials"));
        QCOMPARE(model.videoCount(), 2);
        model.setSearch(QStringLiteral("LESSON 1"));
        QCOMPARE(layout(model), QStringList{"Lesson 10"});
    }

    void videoShowsWhileAnyOfItsCategoriesDoes()
    {
        // "beach day" is in Travel and Family; Alps is only in Travel.
        LibraryModel model;
        model.setColumns(10);
        model.setSnapshot(library());
        QSignalSpy changed(&model, &LibraryModel::hiddenLabelsChanged);
        model.setLabelHidden(kFamily, true);
        QVERIFY(changed.count() >= 1);
        QCOMPARE(model.hiddenLabels(), QVariantList{qint64(kFamily)});
        QCOMPARE(model.videoCount(), 5); // Travel still shows it
        QCOMPARE(model.hiddenCount(), 0);
        model.setFilterLabel(kTravel);
        QCOMPARE(layout(model), QStringList{QStringLiteral("Alps | beach day")});
        model.setFilterLabel(0);

        // The hidden category has no section of its own.
        model.setGroupBy(QStringLiteral("category"));
        QCOMPARE(layout(model), (QStringList{"# Travel (2)", "Alps | beach day",
                                             "# Uncategorized (3)", "fog | Lesson 2 | Lesson 10"}));
        model.setGroupBy(QStringLiteral("none"));

        // Hidden once all its categories are, in the search too.
        model.setLabelHidden(kTravel, true);
        QCOMPARE(layout(model), QStringList{QStringLiteral("fog | Lesson 2 | Lesson 10")});
        QCOMPARE(model.hiddenCount(), 2);
        model.setSearch(QStringLiteral("beach"));
        QCOMPARE(model.videoCount(), 0);
        model.setSearch({});

        // Showing either one brings it back.
        model.setLabelHidden(kFamily, false);
        QCOMPARE(layout(model),
                 QStringList{QStringLiteral("beach day | fog | Lesson 2 | Lesson 10")});
        QCOMPARE(model.hiddenCount(), 1);
        model.showAllLabels();
        QCOMPARE(model.videoCount(), 5);
        QCOMPARE(model.hiddenCount(), 0);
    }

    void allLabelsAreHiddenAndShownAtOnce()
    {
        LibraryModel model;
        model.hideAllLabels(); // before there is a library
        QVERIFY(model.hiddenLabels().isEmpty());
        const auto snapshot = library();
        model.setSnapshot(snapshot);
        int unlabelled = 0;
        for (const TileData& tile : snapshot->videos)
        {
            unlabelled += tile.labelIds.isEmpty() ? 1 : 0;
        }
        QVERIFY(unlabelled > 0);
        const int all = static_cast<int>(snapshot->videos.size());
        QSignalSpy changed(&model, &LibraryModel::hiddenLabelsChanged);
        model.setLabelHidden(kBeach, true); // one is hidden already
        model.hideAllLabels();
        QCOMPARE(model.hiddenLabels().size(), static_cast<qsizetype>(snapshot->labels.size()));
        QCOMPARE(model.hiddenCount(), all - unlabelled);
        const qsizetype times = changed.count();
        model.hideAllLabels();
        QCOMPARE(changed.count(), times); // nothing left to do
        model.showAllLabels();
        QVERIFY(model.hiddenLabels().isEmpty());
        QCOMPARE(model.hiddenCount(), 0);
    }

    void hiddenTagRemovesItsVideos()
    {
        LibraryModel model;
        model.setColumns(10);
        model.setSnapshot(library());
        model.setLabelHidden(kBeach, true); // although Travel and Family are shown
        QCOMPARE(layout(model), QStringList{QStringLiteral("Alps | fog | Lesson 2 | Lesson 10")});
        QCOMPARE(model.hiddenCount(), 1);
    }

    void hiddenCategoryShowsAllItsVideosWhenChosen()
    {
        LibraryModel model;
        model.setColumns(10);
        model.setSnapshot(library());
        model.setLabelHidden(kTravel, true);
        model.setLabelHidden(kFamily, true);
        model.setFilterLabel(kTravel);
        QCOMPARE(layout(model), QStringList{QStringLiteral("Alps | beach day")});
        QCOMPARE(model.hiddenCount(), 0);
        model.setGroupBy(QStringLiteral("category"));
        QCOMPARE(layout(model),
                 (QStringList{"# Family (1)", "beach day", "# Travel (2)", "Alps | beach day"}));
    }

    void everyMixOfHiddenLabelsAndFilters()
    {
        const auto snapshot = library();
        const QList<qint64> labels{kTravel, kFamily, kBeach};
        LibraryModel model; // one model throughout, so leftovers from earlier steps would show
        model.setColumns(10);
        model.setSnapshot(snapshot);
        for (int step = 0; step < 32; ++step)
        {
            const int combination = step * 11 % 32; // every one, in a mixed order
            const int mix = combination % 8;
            const int choice = combination / 8;
            for (int i = 0; i < 3; ++i)
            {
                model.setLabelHidden(labels[i], (mix >> i & 1) != 0);
            }
            const qint64 chosen = choice == 3 ? 0 : labels[choice];
            model.setFilterLabel(chosen);
            const bool chosenIsHidden = choice != 3 && (mix >> choice & 1) != 0;
            int expected = 0;
            for (const TileData& tile : snapshot->videos)
            {
                const bool travel = tile.labelIds.contains(kTravel);
                const bool family = tile.labelIds.contains(kFamily);
                const bool shown = (travel && (mix & 1) == 0) || (family && (mix & 2) == 0);
                const bool hidden = ((travel || family) && !shown) ||
                                    (tile.labelIds.contains(kBeach) && (mix & 4) != 0);
                const bool matches = chosen == 0 || tile.labelIds.contains(chosen);
                expected += matches && (chosenIsHidden || !hidden) ? 1 : 0;
            }
            QVERIFY2(model.videoCount() == expected,
                     qPrintable(QStringLiteral("mix %1, choice %2: %3 shown, %4 expected")
                                    .arg(mix)
                                    .arg(choice)
                                    .arg(model.videoCount())
                                    .arg(expected)));
        }
    }

    void videosThatAreFilteredOutAreNotLabelled()
    {
        LibraryModel model;
        model.setColumns(10);
        model.setSnapshot(library());
        model.selectAll();
        model.setLabelHidden(kBeach, true);
        QCOMPARE(model.selectionCount(), 4);
        QVERIFY(!model.targetIds().contains(QVariant(qint64(3)))); // beach day
        // An open label editor still describes the videos it was opened for.
        const QVariantMap family = model.labelChoices(1, {qint64(3)}).at(1).toMap();
        QCOMPARE(family.value(QStringLiteral("id")).toLongLong(), qint64(kFamily));
        QCOMPARE(family.value(QStringLiteral("having")).toInt(), 1);
        QCOMPARE(family.value(QStringLiteral("of")).toInt(), 1);
        model.setLabelHidden(kBeach, false);
        QCOMPARE(model.selectionCount(), 4); // showing it again doesn't select it
        model.setSearch(QStringLiteral("Lesson"));
        QCOMPARE(model.selectionCount(), 2);
    }

    void deletedLabelIsNoLongerHidden()
    {
        LibraryModel model;
        model.setHiddenLabels({kFamily, 999});
        model.setSnapshot(library());
        QCOMPARE(model.hiddenLabels(), QVariantList{qint64(kFamily)});
    }

    void tilesShowTagsDurationAndState()
    {
        LibraryModel model;
        model.setColumns(4);
        model.setSnapshot(library());
        const QVariantMap beach = tile(model, 0, 1);
        QCOMPARE(beach.value(QStringLiteral("tags")).toStringList(), QStringList{"beach"});
        QCOMPARE(beach.value(QStringLiteral("allTags")).toStringList(), QStringList{"beach"});
        // All of them, sorted by name, for the labels badge.
        QCOMPARE(beach.value(QStringLiteral("categories")).toStringList(),
                 (QStringList{"Family", "Travel"}));
        QCOMPARE(tile(model, 0, 2).value(QStringLiteral("categories")).toStringList(),
                 QStringList{});
        QCOMPARE(beach.value(QStringLiteral("duration")).toString(), QStringLiteral("1:35"));
        QCOMPARE(beach.value(QStringLiteral("state")).toString(), QStringLiteral("present"));
    }

    void arrowKeysCrossSectionsAndKeepTheColumn()
    {
        LibraryModel model;
        model.setColumns(2);
        model.setGroupBy(QStringLiteral("category"));
        model.setSnapshot(library());
        // # Family / beach day / # Travel / Alps beach day / # Uncategorized / fog Lesson 2 /
        // Lesson 10
        model.moveCurrent(1, 0); // the first key press only picks the first tile
        QCOMPARE(model.currentId(), qint64(3));
        model.moveCurrent(0, 1);
        QCOMPARE(model.currentRow(), 3);
        model.moveCurrent(1, 0);
        QCOMPARE(model.currentId(), qint64(3)); // beach day again, in Travel
        model.moveCurrent(0, 1);
        QCOMPARE(model.currentId(), qint64(2)); // Lesson 2, same column
        model.moveCurrent(0, 1);
        QCOMPARE(model.currentId(), qint64(1)); // the shorter last row
        model.moveCurrent(0, 1);
        QCOMPARE(model.currentId(), qint64(1)); // stays at the end
    }

    void selectionAndLabelChoices()
    {
        LibraryModel model;
        model.setColumns(4);
        model.setSnapshot(library());
        model.click(0, 0, 0);                   // Alps
        model.click(0, 1, Qt::ControlModifier); // + beach day
        QCOMPARE(model.selectionCount(), 2);
        QCOMPARE(model.targetIds().size(), 2);
        int travelHaving = -1;
        int familyHaving = -1;
        for (const QVariant& choice : model.labelChoices(1, model.targetIds()))
        {
            const QVariantMap map = choice.toMap();
            if (map.value(QStringLiteral("id")).toLongLong() == kTravel)
            {
                travelHaving = map.value(QStringLiteral("having")).toInt();
            }
            if (map.value(QStringLiteral("id")).toLongLong() == kFamily)
            {
                familyHaving = map.value(QStringLiteral("having")).toInt();
            }
        }
        QCOMPARE(travelHaving, 2);
        QCOMPARE(familyHaving, 1);

        model.click(1, 0, Qt::ShiftModifier); // from beach day to Lesson 10
        QCOMPARE(model.selectionCount(), 5);
        model.clearSelection();
        QCOMPARE(model.targetIds(), QVariantList{qint64(3)}); // falls back to the current video
    }

    void playRefusesUnreachableVideos()
    {
        LibraryModel model;
        model.setSnapshot(library());
        QSignalSpy play(&model, &LibraryModel::playRequested);
        QVERIFY(!model.play(6));
        QVERIFY(model.play(4));
        QCOMPARE(play.count(), 1);
    }

    void newDetailsUpdateOnlyTheirRow()
    {
        LibraryModel model;
        model.setColumns(3);
        model.setSnapshot(library());
        QSignalSpy resets(&model, &QAbstractItemModel::modelReset);
        QSignalSpy changes(&model, &QAbstractItemModel::dataChanged);
        auto updated = library();
        updated->videos[0].hasPoster = true; // Lesson 10, on the second row
        model.setSnapshot(updated);
        QCOMPARE(resets.count(), 0);
        QCOMPARE(changes.count(), 1);
        QCOMPARE(changes.first().at(0).toModelIndex().row(), 1);

        auto renamed = library();
        renamed->videos[0].title = QStringLiteral("A first");
        model.setSnapshot(renamed); // moves to another place, so the grid is rebuilt
        QCOMPARE(resets.count(), 1);
    }

    void currentVideoSurvivesRefresh()
    {
        LibraryModel model;
        model.setColumns(4);
        model.setSnapshot(library());
        model.click(1, 0, 0);
        const qint64 current = model.currentId();
        model.setColumns(2);
        model.setSnapshot(library());
        QCOMPARE(model.currentId(), current);
    }

    void restoreClearsWhatWasChosen()
    {
        LibraryModel model;
        model.setColumns(5);
        model.setSnapshot(library());
        model.setFilterLabel(kTravel);
        model.setSearch(QStringLiteral("a"));
        model.click(0, 0, 0);
        QCOMPARE(model.selectionCount(), 1);

        // An ordinary update keeps it all.
        model.setSnapshot(library());
        QCOMPARE(model.selectionCount(), 1);
        QVERIFY(model.currentId() != 0);
        QCOMPARE(model.filterLabel(), qint64{kTravel});

        // The same numbers, but in another library.
        const auto restored = library();
        restored->generation = 1;
        model.setSnapshot(restored);
        QCOMPARE(model.selectionCount(), 0);
        QCOMPARE(model.currentId(), qint64{0});
        QVERIFY(model.targetIds().isEmpty());
        QCOMPARE(model.filterLabel(), qint64{0});
        QCOMPARE(model.search(), QStringLiteral("a")); // doesn't depend on numbers
    }
};

QTEST_GUILESS_MAIN(TestLibraryModel)
#include "TestLibraryModel.moc"
