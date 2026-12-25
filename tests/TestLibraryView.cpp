// SPDX-License-Identifier: MIT
#include "catalog/LibraryService.hpp"
#include "core/AppSettings.hpp"
#include "core/PictureStrip.hpp"
#include "db/LibraryStore.hpp"
#include "ui/LibraryModel.hpp"
#include "ui/PosterProvider.hpp"

#include <QProcess>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickView>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

using namespace fezbeky;

// The real library screen, with the mouse moved and the wheel turned as a person would.
class TestLibraryView : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir dir_;
    std::unique_ptr<AppSettings> settings_;
    std::unique_ptr<LibraryService> library_;
    std::unique_ptr<LibraryModel> model_;
    std::shared_ptr<LibrarySnapshot> snapshot_;
    std::unique_ptr<QQuickView> view_;
    QQuickItem* grid_ = nullptr;

    static QQuickItem* findGrid(QQuickItem* item)
    {
        if (item->inherits("QQuickListView") && item->width() > 600)
        {
            return item;
        }
        for (QQuickItem* child : item->childItems())
        {
            if (QQuickItem* found = findGrid(child))
            {
                return found;
            }
        }
        return nullptr;
    }

    // Whether exactly this text is drawn somewhere in the item.
    static bool drawn(const QQuickItem* item, const QString& text)
    {
        if (!item->isVisible())
        {
            return false;
        }
        // Qt's label for buttons and check boxes doesn't draw every "&" that its text has.
        if (item->inherits("QQuickText") && !item->inherits("QQuickMnemonicLabel") &&
            item->property("text").toString() == text)
        {
            return true;
        }
        const QList<QQuickItem*> children = item->childItems();
        return std::any_of(children.begin(), children.end(),
                           [&](const QQuickItem* child)
                           {
                               return drawn(child, text);
                           });
    }

    // The shown item with this object name, if there is one.
    static QQuickItem* shown(QQuickItem* item, QStringView name)
    {
        if (item->objectName() == name && item->isVisible())
        {
            return item;
        }
        for (QQuickItem* child : item->childItems())
        {
            if (QQuickItem* found = shown(child, name))
            {
                return found;
            }
        }
        return nullptr;
    }

    static void collectShown(QQuickItem* item, QStringView name, QList<QQuickItem*>& found)
    {
        if (item->objectName() == name && item->isVisible())
        {
            found.append(item);
        }
        for (QQuickItem* child : item->childItems())
        {
            collectShown(child, name, found);
        }
    }

    static bool titleShown(const QQuickItem* item)
    {
        if (item->objectName() == u"fullTitle" && item->isVisible())
        {
            return true;
        }
        const QList<QQuickItem*> children = item->childItems();
        return std::any_of(children.begin(), children.end(), titleShown);
    }

    // The preview being shown, if there is one.
    static QQuickItem* shownPreview(QQuickItem* item)
    {
        if (item->objectName() == u"preview" && item->isVisible())
        {
            return item;
        }
        for (QQuickItem* child : item->childItems())
        {
            if (QQuickItem* found = shownPreview(child))
            {
                return found;
            }
        }
        return nullptr;
    }

    // The first video has 4 pictures and the third has 100; the second has none. So do those in
    // the rows below that the wheel test scrolls to: every video from 4 on has 4.
    void makeStrips()
    {
        const std::filesystem::path folder =
            std::filesystem::path(dir_.path().toStdString()) / "thumbnails";
        std::filesystem::create_directories(folder);
        std::vector<PictureStrip::Picture> pictures;
        for (int i = 0; i < 4; ++i)
        {
            const QString file = dir_.filePath(QStringLiteral("%1.webp").arg(i));
            QCOMPARE(QProcess::execute(
                         QStringLiteral("ffmpeg"),
                         QStringLiteral("-v error -f lavfi -i testsrc=size=192x108:duration=40 "
                                        "-ss %1 -frames:v 1")
                                 .arg(i * 10)
                                 .split(u' ')
                             << file),
                     0);
            QFile image(file);
            QVERIFY(image.open(QIODevice::ReadOnly));
            pictures.push_back(PictureStrip::Picture{i * 10000, image.readAll()});
        }
        const auto save = [&](int id, const std::vector<PictureStrip::Picture>& strip)
        {
            QFile file(QFile::decodeName(PictureStrip::file(folder, id).c_str()));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(PictureStrip::pack(strip));
        };
        save(1, pictures);
        for (int id = 4; id <= 80; ++id)
        {
            save(id, pictures);
        }
        std::vector<PictureStrip::Picture> many;
        for (int i = 0; i < 100; ++i)
        {
            many.push_back(PictureStrip::Picture{i * 10000, pictures[0].image});
        }
        save(3, many);
    }

    void moveTo(const QPointF& at)
    {
        QTest::mouseMove(view_.get(), at.toPoint() + QPoint(3, 0));
        QTest::mouseMove(view_.get(), at.toPoint());
    }

    double position() const
    {
        return grid_->property("contentY").toDouble();
    }

    void wheel(const QPointF& at, int notches)
    {
        QTest::wheelEvent(view_.get(), at, QPoint(0, notches * 120));
    }

    // Every tile the grid shows, with the video it shows.
    static void collectTiles(QQuickItem* item, QList<QQuickItem*>& found)
    {
        if (item->property("video").isValid() && item->property("previewAllowed").isValid())
        {
            if (item->isVisible())
            {
                found.append(item);
            }
            return;
        }
        for (QQuickItem* child : item->childItems())
        {
            collectTiles(child, found);
        }
    }

    // Each shown tile's badge has as many categories as its video has in the model's snapshot.
    QString badgeMismatch(const LibrarySnapshot& snapshot) const
    {
        QList<QQuickItem*> tiles;
        collectTiles(grid_, tiles);
        QString wrong;
        for (QQuickItem* tile : tiles)
        {
            const QVariantMap video = tile->property("video").toMap();
            const qint64 id = video.value(QStringLiteral("id")).toLongLong();
            int expected = 0;
            for (const TileData& data : snapshot.videos)
            {
                if (data.id == id)
                {
                    for (const std::int64_t label : data.labelIds)
                    {
                        for (const LabelData& known : snapshot.labels)
                        {
                            expected += known.id == label && known.kind == LabelKind::Category;
                        }
                    }
                }
            }
            QQuickItem* badge = shown(tile, u"labelsBadge");
            const int got =
                badge ? static_cast<int>(badge->property("categories").toList().size()) : 0;
            if (got != expected)
            {
                wrong +=
                    QStringLiteral("video %1 shows %2, has %3; ").arg(id).arg(got).arg(expected);
            }
        }
        return tiles.isEmpty() ? QStringLiteral("no tiles") : wrong;
    }

private slots:
    void initTestCase()
    {
        QQuickStyle::setStyle(QStringLiteral("Basic"));
        makeStrips();
    }

    void init()
    {
        const std::filesystem::path folder(dir_.path().toStdString());
        settings_ = std::make_unique<AppSettings>(folder / "settings.ini");
        library_ = std::make_unique<LibraryService>(
            settings_.get(),
            LibraryWriter::Paths{folder / "library.db", folder / "derived.db",
                                 folder / "thumbnails"},
            QStringLiteral("/nonexistent/worker")); // never started
        model_ = std::make_unique<LibraryModel>();
        auto snapshot = std::make_shared<LibrarySnapshot>();
        for (int i = 1; i <= 80; ++i)
        {
            TileData tile;
            tile.id = i;
            tile.title =
                QStringLiteral("A video with a name far too long to fit under its picture %1")
                    .arg(i);
            tile.state = LocationState::Present;
            tile.durationMs = 60000;
            if (i == 1)
            {
                tile.labelIds = {1, 2, 3};
            }
            snapshot->videos.push_back(tile);
        }
        snapshot->labels = {{1, LabelKind::Category, QStringLiteral("Travel"), 1},
                            {2, LabelKind::Tag, QStringLiteral("beach"), 1},
                            {3, LabelKind::Tag, QStringLiteral("sunset"), 1}};
        model_->setSnapshot(snapshot);
        snapshot_ = snapshot;

        view_ = std::make_unique<QQuickView>();
        view_->engine()->addImageProvider(
            QStringLiteral("strip"),
            new PosterProvider(folder / "thumbnails", PosterProvider::Kind::Strip));
        view_->setResizeMode(QQuickView::SizeRootObjectToView);
        view_->resize(1280, 800);
        view_->setInitialProperties(
            {{QStringLiteral("library"), QVariant::fromValue(library_.get())},
             {QStringLiteral("model"), QVariant::fromValue(model_.get())},
             {QStringLiteral("settings"), QVariant::fromValue(settings_.get())}});
        view_->loadFromModule("Fezbeky", "LibraryView");
        QCOMPARE(view_->status(), QQuickView::Ready);
        view_->show();
        QVERIFY(QTest::qWaitForWindowExposed(view_.get()));
        grid_ = findGrid(view_->rootObject());
        QVERIFY(grid_);
        QTRY_VERIFY(grid_->property("contentHeight").toDouble() > 2000);
    }

    void cleanup()
    {
        view_.reset();
        model_.reset();
        library_.reset();
        settings_.reset();
    }

    void previewCoversTheWholeVideo()
    {
        const QVariantList few = library_->preview(1);
        QCOMPARE(few.size(), 4);
        QCOMPARE(few[0].toMap()[QStringLiteral("position")].toDouble(), 0.0);
        QCOMPARE(few[3].toMap()[QStringLiteral("position")].toDouble(), 0.75);
        QVERIFY(library_->preview(2).isEmpty());
        const QVariantList many = library_->preview(3);
        QCOMPARE(many.size(), LibraryService::kPreviewPictures);
        QVERIFY(many.first().toMap()[QStringLiteral("source")].toString().startsWith(
            QStringLiteral("image://strip/3/0?")));
        QVERIFY(many.last().toMap()[QStringLiteral("source")].toString().startsWith(
            QStringLiteral("image://strip/3/99?")));
    }

    void restingFlipsThroughTheVideo()
    {
        moveTo(grid_->mapToScene(QPointF(120, 60)));
        QVERIFY(!shownPreview(grid_)); // not before resting
        QTRY_VERIFY(shownPreview(grid_));
        QQuickItem* preview = shownPreview(grid_);
        for (const int index : {1, 2, 3, 0, 1}) // and round again
        {
            QTRY_COMPARE_WITH_TIMEOUT(preview->property("index").toInt(), index, 3000);
            QVERIFY(preview->isVisible()); // never blank between pictures
        }
        const QString picture = qEnvironmentVariable("FEZBEKY_SCREENSHOT");
        if (!picture.isEmpty())
        {
            QTRY_COMPARE(preview->property("index").toInt(), 2);
            QTRY_COMPARE(preview->property("status").toInt(), 1);
            QVERIFY(view_->grabWindow().save(picture));
        }
        // The second video has no pictures, so it keeps its thumbnail.
        moveTo(grid_->mapToScene(QPointF(120 + 232, 60)));
        QTRY_VERIFY(!shownPreview(grid_));
        QTest::qWait(900);
        QVERIFY(!shownPreview(grid_));
    }

    void scrollingDoesNotStartPreviews()
    {
        const QPointF at = grid_->mapToScene(QPointF(120, 60));
        moveTo(at);
        QTRY_VERIFY(shownPreview(grid_));
        wheel(at, -2); // the same place on the next row, which has pictures too
        QTRY_VERIFY(!shownPreview(grid_));
        QTest::qWait(900);
        QVERIFY(!shownPreview(grid_));
        moveTo(at + QPointF(8, 8)); // until the mouse itself moves
        QTRY_VERIFY(shownPreview(grid_));
    }

    void fullTitleAppearsAfterResting()
    {
        const QPointF at = grid_->mapToScene(QPointF(120, 60));
        QTest::mouseMove(view_.get(), at.toPoint() + QPoint(3, 0));
        QTest::mouseMove(view_.get(), at.toPoint());
        QTRY_VERIFY(titleShown(grid_));
        QTest::mouseMove(view_.get(), QPoint(100, 780)); // the sidebar
        QTRY_VERIFY(!titleShown(grid_));
    }

    // Only the first video has labels, so its badge is the only one shown.
    void theBadgeListsCategoriesAndTags()
    {
        QQuickItem* badge = nullptr;
        QTRY_VERIFY((badge = shown(grid_, u"labelsBadge")) != nullptr);
        QVERIFY(!shown(grid_, u"labelsPanel"));
        const QPoint at =
            badge->mapToScene(QPointF(badge->width() / 2, badge->height() / 2)).toPoint();
        QTest::mouseMove(view_.get(), at + QPoint(3, 0));
        QTest::mouseMove(view_.get(), at);
        QTRY_VERIFY(shown(grid_, u"labelsPanel"));
        QQuickItem* panel = shown(grid_, u"labelsPanel");
        // The list stays while the mouse moves onto it.
        QTest::mouseMove(view_.get(), panel->mapToScene(QPointF(20, 20)).toPoint());
        QTest::qWait(100);
        QVERIFY(shown(grid_, u"labelsPanel"));
        QTest::mouseMove(view_.get(), QPoint(100, 780)); // the sidebar
        QTRY_VERIFY(!shown(grid_, u"labelsPanel"));
    }

    // The dialog of a video's categories ticks the ones it has.
    void labelDialogShowsTheVideosLabels()
    {
        QTest::mouseClick(view_.get(), Qt::LeftButton, {},
                          grid_->mapToScene(QPointF(120, 60)).toPoint());
        QCOMPARE(model_->targetIds(), QVariantList{qint64(1)});
        QMetaObject::invokeMethod(view_->rootObject(), "editLabels", Q_ARG(QVariant, 1));
        QObject* editor = view_->rootObject()->findChild<QObject*>(QStringLiteral("labelEditor"));
        QVERIFY(editor);
        QTRY_VERIFY(editor->property("opened").toBool());
        const QVariantList choices = editor->property("choices").toList();
        QCOMPARE(choices.size(), 1);
        QCOMPARE(choices[0].toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("Travel"));
        QCOMPARE(choices[0].toMap().value(QStringLiteral("having")).toInt(), 1);
    }

    // Found on 2026-12-24: the dialog took "&" for the mark of a shortcut key and left it out, and
    // the heading of a group took "<live>" for formatting.
    void namesAreShownAsWritten()
    {
        const QString both = QStringLiteral("Rock&Roll <live>");
        auto snapshot = std::make_shared<LibrarySnapshot>(*snapshot_);
        snapshot->labels.push_back({4, LabelKind::Tag, both, 1});
        snapshot->videos[0].labelIds = {4};
        model_->setSnapshot(snapshot);
        model_->setGroupBy(QStringLiteral("tag"));
        QTRY_VERIFY(shown(grid_, u"heading") && drawn(shown(grid_, u"heading"), both));

        QTest::mouseClick(view_.get(), Qt::LeftButton, {},
                          grid_->mapToScene(QPointF(120, 100)).toPoint());
        QMetaObject::invokeMethod(view_->rootObject(), "editLabels", Q_ARG(QVariant, 0));
        QTRY_VERIFY(shown(view_->contentItem(), u"labelChoices"));
        QTRY_VERIFY(drawn(shown(view_->contentItem(), u"labelChoices"), both));
    }

    void everythingIsHiddenAndShownWithOneClick()
    {
        {
            // The sidebar gets its list from the library itself.
            LibraryStore store(std::filesystem::path(dir_.path().toStdString()) / "library.db");
            QCOMPARE(store.createLabel(LabelKind::Category, QStringLiteral("Travel")), 1);
            QCOMPARE(store.createLabel(LabelKind::Tag, QStringLiteral("beach")), 2);
            QCOMPARE(store.createLabel(LabelKind::Tag, QStringLiteral("sunset")), 3);
        }
        library_->start();
        QQuickItem* hide = nullptr;
        QTRY_VERIFY((hide = shown(view_->contentItem(), u"hideAll")) != nullptr);
        QQuickItem* show = shown(view_->contentItem(), u"showAll");
        QVERIFY(show);
        const auto click = [this](const QQuickItem* button)
        {
            QTest::mouseClick(view_.get(), Qt::LeftButton, {},
                              button->mapToScene(button->boundingRect().center()).toPoint());
        };
        QTest::qWait(200); // laid out
        QVERIFY(hide->isEnabled());
        QVERIFY(!show->isEnabled());
        const double before = hide->mapToScene(QPointF()).y();
        const QQuickItem* below = shown(view_->contentItem(), u"duplicatesEntry");
        QVERIFY(below);
        const double belowBefore = below->mapToScene(QPointF()).y();

        // One by one first: then there is something for both to do.
        model_->setLabelHidden(3, true);
        QTRY_VERIFY(show->isEnabled());
        QVERIFY(hide->isEnabled());

        click(hide);
        QCOMPARE(model_->hiddenLabels(), (QVariantList{qint64(1), qint64(2), qint64(3)}));
        QVERIFY(!hide->isEnabled());
        const QQuickItem* count = shown(view_->contentItem(), u"hiddenCount");
        QVERIFY(count);
        QCOMPARE(count->property("text").toString(), QStringLiteral("1 hidden"));
        QTRY_VERIFY(!count->property("truncated").toBool());
        QCOMPARE(hide->mapToScene(QPointF()).y(), before);
        // Found on 2026-12-25: a row grew when its eye appeared, and moved everything below it.
        QTest::qWait(200); // laid out
        QCOMPARE(below->mapToScene(QPointF()).y(), belowBefore);

        click(show);
        QVERIFY(model_->hiddenLabels().isEmpty());
        QVERIFY(hide->isEnabled());
        QVERIFY(!show->isEnabled());
    }

    // The counts end at one line, with the eyes in a column of their own to the right of them.
    void countsAndEyesAreInStraightColumns()
    {
        {
            LibraryStore store(std::filesystem::path(dir_.path().toStdString()) / "library.db");
            store.createLabel(LabelKind::Category, QStringLiteral("Columns"));
            store.createLabel(LabelKind::Tag,
                              QStringLiteral("a tag with a name far too long for it"));
        }
        library_->start();
        QTRY_VERIFY(shown(view_->contentItem(), u"hideAll"));
        QTest::qWait(200); // laid out
        const auto rightEdges = [this]
        {
            QList<QQuickItem*> counts;
            collectShown(view_->contentItem(), u"count", counts);
            QList<double> edges;
            for (const QQuickItem* count : counts)
            {
                edges.append(count->mapToScene(QPointF(count->width(), 0)).x());
            }
            return edges;
        };
        const QList<double> before = rightEdges();
        QVERIFY(before.size() >= 3); // "All videos" with 80, the others with 0
        QCOMPARE(before.count(before[0]), before.size());

        const auto labels = library_->property("labels").toList();
        QList<qint64> ids;
        for (const QVariant& label : labels)
        {
            ids.append(label.toMap().value(QStringLiteral("id")).toLongLong());
        }
        model_->setHiddenLabels(ids);
        QTest::qWait(200);
        QCOMPARE(rightEdges(), before);
        QList<QQuickItem*> eyes;
        collectShown(view_->contentItem(), u"eye", eyes);
        QCOMPARE(eyes.size(), before.size() - 1);
        for (const QQuickItem* eye : eyes)
        {
            QCOMPARE(eye->mapToScene(QPointF()).x(), eyes[0]->mapToScene(QPointF()).x());
            QVERIFY(eye->mapToScene(QPointF()).x() >= before[0]);
        }
    }

    // Taking a category off a video updates its badge.
    void theBadgeFollowsLabelChanges()
    {
        QQuickItem* badge = nullptr;
        QTRY_VERIFY((badge = shown(grid_, u"labelsBadge")) != nullptr);
        QCOMPARE(badge->property("categories").toList().size(), 1);
        auto changed = std::make_shared<LibrarySnapshot>(*snapshot_);
        changed->videos[0].labelIds = {2, 3};
        model_->setSnapshot(changed);
        QTRY_VERIFY((badge = shown(grid_, u"labelsBadge")) != nullptr);
        QTRY_COMPARE(badge->property("categories").toList().size(), 0);
        QCOMPARE(badge->property("tags").toList().size(), 2);
    }

    // Grouped by category, giving one video a second category and then another video one too
    // updates every tile of both, in every section they are in.
    void groupedBadgesFollowEachEdit()
    {
        auto snapshot = std::make_shared<LibrarySnapshot>(*snapshot_);
        snapshot->labels.push_back({4, LabelKind::Category, QStringLiteral("Family"), 3});
        snapshot->labels.push_back({5, LabelKind::Category, QStringLiteral("Pets"), 0});
        for (const int i : {5, 6, 7})
        {
            snapshot->videos[static_cast<std::size_t>(i - 1)].labelIds = {4};
        }
        model_->setSnapshot(snapshot);
        model_->setGroupBy(QStringLiteral("category"));
        QTRY_COMPARE(badgeMismatch(*snapshot), QString());

        for (const int i : {5, 6, 7})
        {
            auto next = std::make_shared<LibrarySnapshot>(*snapshot);
            next->videos[static_cast<std::size_t>(i - 1)].labelIds = {4, 5};
            model_->setSnapshot(next);
            snapshot = next;
            QTest::qWait(200);
            QCOMPARE(badgeMismatch(*snapshot), QString());
        }
    }

    void theGridFollowsTheKeyboard()
    {
        QQuickItem* root = view_->rootObject();
        QSignalSpy play(root, SIGNAL(playRequested(QVariant)));
        const auto press = [this](Qt::Key key, Qt::KeyboardModifiers modifiers = {})
        {
            QTest::keyClick(view_.get(), key, modifiers);
        };
        grid_->forceActiveFocus();
        press(Qt::Key_Right);
        QCOMPARE(model_->currentId(), 1);
        press(Qt::Key_Right);
        QCOMPARE(model_->currentId(), 2);
        press(Qt::Key_Down);
        const qint64 below = model_->currentId();
        QVERIFY(below > 3); // as many further on as there are in a row
        press(Qt::Key_Up);
        press(Qt::Key_Left);
        QCOMPARE(model_->currentId(), 1);
        press(Qt::Key_Return);
        QCOMPARE(play.count(), 1);
        QCOMPARE(play[0][0].toLongLong(), 1);

        // The grid scrolls along with the current video.
        const double top = position();
        for (int i = 0; i < 6; ++i)
        {
            press(Qt::Key_Down);
        }
        QTRY_VERIFY(position() > top + 300);

        press(Qt::Key_A, Qt::ControlModifier);
        QCOMPARE(model_->selectionCount(), 80);
        press(Qt::Key_Escape);
        QCOMPARE(model_->selectionCount(), 0);

        // T and C open the dialog, which gives the keyboard back when it closes.
        auto* editor = root->findChild<QObject*>(QStringLiteral("labelEditor"));
        QVERIFY(editor);
        for (const auto& [key, kind] :
             {std::pair{Qt::Key_T, LabelKind::Tag}, std::pair{Qt::Key_C, LabelKind::Category}})
        {
            press(key);
            QTRY_VERIFY(editor->property("opened").toBool());
            QCOMPARE(editor->property("kind").toInt(), static_cast<int>(kind));
            QMetaObject::invokeMethod(editor, "close");
            QTRY_VERIFY(!editor->property("visible").toBool());
            QTRY_VERIFY(grid_->hasActiveFocus());
        }
    }

    // A click selects, Ctrl adds, a double click plays.
    void theGridFollowsTheMouse()
    {
        QSignalSpy play(view_->rootObject(), SIGNAL(playRequested(QVariant)));
        QList<QQuickItem*> tiles;
        collectTiles(grid_, tiles);
        QVERIFY(tiles.size() > 2);
        const auto at = [&](int tile)
        {
            return tiles[tile]->mapToScene(QPointF(40, 60)).toPoint();
        };
        const QPoint first = at(0);
        const QPoint second = at(1);
        const QPoint third = at(2);
        QTest::mouseClick(view_.get(), Qt::LeftButton, {}, first);
        QCOMPARE(model_->targetIds(), QVariantList{qint64(1)});
        QVERIFY(grid_->hasActiveFocus());
        QTest::mouseClick(view_.get(), Qt::LeftButton, Qt::ControlModifier, second);
        QCOMPARE(model_->selectionCount(), 2);
        // A double click, though the first click rebuilds the row with the tile. Without a delay of
        // its own, mouseClick would leave too much time between the two.
        QTest::mouseClick(view_.get(), Qt::LeftButton, {}, third, 10);
        QTest::mouseClick(view_.get(), Qt::LeftButton, {}, third, 10);
        QTRY_COMPARE(play.count(), 1);
        QCOMPARE(play[0][0].toLongLong(), 3);
    }

    // The toolbar and the grid pass the keyboard to each other.
    void theToolbarWorksWithTheGrid()
    {
        QQuickItem* root = view_->rootObject();
        grid_->forceActiveFocus();
        QTest::keyClick(view_.get(), Qt::Key_F, Qt::ControlModifier);
        QVERIFY(!grid_->hasActiveFocus());
        for (const char key : {'p', 'i', 'c', 't', 'u', 'r', 'e', ' ', '7'})
        {
            QTest::keyClick(view_.get(), key);
        }
        QTRY_COMPARE(model_->videoCount(), 11); // 7 and 70 to 79
        QTest::keyClick(view_.get(), Qt::Key_Down);
        QVERIFY(grid_->hasActiveFocus());
        QCOMPARE(model_->videoCount(), 11);
        QTest::keyClick(view_.get(), Qt::Key_F, Qt::ControlModifier);
        QTest::keyClick(view_.get(), Qt::Key_Escape);
        QVERIFY(grid_->hasActiveFocus());
        QTRY_COMPARE(model_->videoCount(), 80);

        // The button for work elsewhere is there only while there is some.
        QVERIFY(!shown(root, u"activity"));
        root->setProperty("activity", QStringLiteral("Finding duplicates: 5%"));
        QTRY_VERIFY(shown(root, u"activity"));
        QSignalSpy duplicates(root, SIGNAL(duplicatesRequested()));
        QSignalSpy settings(root, SIGNAL(settingsRequested()));
        for (const char* name : {"activity", "settingsButton"})
        {
            QTRY_VERIFY(shown(root, QString::fromLatin1(name)));
            QQuickItem* button = shown(root, QString::fromLatin1(name));
            QTest::qWait(50); // for its place in the row
            QTest::mouseClick(
                view_.get(), Qt::LeftButton, {},
                button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint());
        }
        QCOMPARE(duplicates.count(), 1);
        QCOMPARE(settings.count(), 1);
        QVERIFY(grid_->hasActiveFocus());
    }

    // Right-clicking a tile that isn't selected selects it and opens the menu.
    void rightClickOpensTheMenu()
    {
        QObject* menu = view_->rootObject()->findChild<QObject*>(QStringLiteral("tileMenu"));
        QVERIFY(menu);
        QTest::mouseClick(view_.get(), Qt::RightButton, {},
                          grid_->mapToScene(QPointF(120, 60)).toPoint());
        QTRY_VERIFY(menu->property("opened").toBool());
        QCOMPARE(model_->targetIds(), QVariantList{qint64(1)});
    }

    void wheelWorksWhileRestingOnATile_data()
    {
        QTest::addColumn<int>("y");
        for (int y = 10; y < 190; y += 20)
        {
            QTest::newRow(qPrintable(QStringLiteral("%1 px down").arg(y))) << y;
        }
    }

    void wheelWorksWhileRestingOnATile()
    {
        QFETCH(int, y);
        const QPointF at = grid_->mapToScene(QPointF(120, 12 + y));
        QTest::mouseMove(view_.get(), at.toPoint() + QPoint(3, 0));
        QTest::mouseMove(view_.get(), at.toPoint());
        QTest::qWait(900); // long enough for the full-title tooltip to appear
        for (int notch = 0; notch < 4; ++notch)
        {
            const double before = position();
            wheel(at, -1);
            QVERIFY2(position() > before + 50,
                     qPrintable(QStringLiteral("notch %1: stayed at %2").arg(notch).arg(before)));
            QTest::qWait(notch == 1 ? 900 : 30); // also after resting again in the middle
        }
    }
};

QTEST_MAIN(TestLibraryView)
#include "TestLibraryView.moc"
