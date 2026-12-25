// SPDX-License-Identifier: MIT
#include "TreeSnapshot.hpp"
#include "catalog/LibraryService.hpp"
#include "core/AppSettings.hpp"
#include "db/Database.hpp"
#include "db/LibraryStore.hpp"
#include "db/UserDataBackup.hpp"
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
#include <QUrl>

#include <ctime>
#include <fcntl.h>
#include <sys/stat.h>

using namespace fezbeky;

// The whole library pipeline as the app runs it, without a window: settings, the library thread
// and the real indexer process.
class TestLibraryService : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir data_;
    QTemporaryDir media_;
    static constexpr int kClips = 12;

    std::filesystem::path dataPath(const char* name) const
    {
        return std::filesystem::path(data_.path().toStdString()) / name;
    }

    static bool allIndexed(const LibraryService& service, std::size_t count)
    {
        const auto snapshot = service.snapshot();
        if (!snapshot || snapshot->videos.size() != count)
        {
            return false;
        }
        return std::all_of(snapshot->videos.begin(), snapshot->videos.end(),
                           [](const TileData& tile)
                           {
                               return tile.hasPoster && tile.durationMs > 0 && !tile.path.empty();
                           });
    }

    // Every shown item whose class name contains this, in tree order.
    static void collect(QQuickItem* item, const char* className, QList<QQuickItem*>& found)
    {
        if (item->isVisible() && QByteArray(item->metaObject()->className()).contains(className))
        {
            found.append(item);
        }
        for (QQuickItem* child : item->childItems())
        {
            collect(child, className, found);
        }
    }

    // Checks a backup and waits for the answer.
    static QVariantMap inspect(LibraryService& service, const QString& file)
    {
        QSignalSpy inspected(service.backup(), &LibraryBackup::inspected);
        service.backup()->inspect(file);
        return inspected.count() == 1 || inspected.wait(20000) ? inspected[0][0].toMap()
                                                               : QVariantMap();
    }

    static QStringList copiesOfBackups(const std::filesystem::path& folder)
    {
        return QDir(QFile::decodeName(folder.c_str())).entryList({QStringLiteral("restore-*")});
    }

    static void click(QQuickView& view, QQuickItem* item, Qt::MouseButton button = Qt::LeftButton)
    {
        const QPoint at =
            item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
        QTest::mouseMove(&view, at);
        QTest::mouseClick(&view, button, {}, at);
    }

private slots:
    void windowSizeIsKeptAndFitsTheScreen()
    {
        const QSize laptop(1366, 768);
        {
            AppSettings settings(dataPath("window.ini"));
            const QSize first = settings.windowSize(laptop);
            // Small enough not to be maximized by the desktop.
            QVERIFY(first.width() * first.height() < laptop.width() * laptop.height() * 0.7);
            QCOMPARE(settings.windowSize({2560, 1440}), QSize(1280, 800));
            QVERIFY(!settings.windowMaximized());
            settings.saveWindowSize(1500, 900);
            settings.saveWindowMaximized(true);
        }
        AppSettings settings(dataPath("window.ini"));
        QVERIFY(settings.windowMaximized());
        QCOMPARE(settings.windowSize({2560, 1440}), QSize(1500, 900));
        QCOMPARE(settings.windowSize(laptop), laptop); // on a smaller screen
        settings.saveWindowSize(10, 10);
        QCOMPARE(settings.windowSize(laptop), AppSettings::kLeastWindow);
    }

    void initTestCase()
    {
        QQuickStyle::setStyle(QStringLiteral("Basic"));
        for (int i = 0; i < kClips; ++i)
        {
            const QString file =
                media_.filePath(QStringLiteral("Folder %1/clip %2.mp4").arg(i % 3).arg(i));
            QDir().mkpath(QFileInfo(file).path());
            QCOMPARE(QProcess::execute(
                         QStringLiteral("ffmpeg"),
                         {QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-f"),
                          QStringLiteral("lavfi"), QStringLiteral("-i"),
                          QStringLiteral("testsrc=size=160x90:rate=10:duration=%1").arg(2 + i),
                          QStringLiteral("-c:v"), QStringLiteral("libx264"),
                          QStringLiteral("-pix_fmt"), QStringLiteral("yuv420p"), file}),
                     0);
            const timespec now = {std::time(nullptr), 0};
            const timespec times[2] = {{now.tv_sec - 600, 0}, {now.tv_sec - 300, 0}};
            ::utimensat(AT_FDCWD, QFile::encodeName(file).constData(), times, 0);
        }
        std::filesystem::create_directories(dataPath("thumbnails"));
    }

    void newFolderGetsPostersAndDurations()
    {
        const QStringList before = TreeSnapshot::take(media_.path().toStdString());
        AppSettings settings(dataPath("settings.ini"));
        LibraryService service(
            &settings, {dataPath("library.db"), dataPath("derived.db"), dataPath("thumbnails")},
            QStringLiteral(WORKER_PROGRAM));
        service.start();
        QVERIFY(service.addFolder(media_.path()).isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(allIndexed(service, kClips), 60000);
        QTRY_VERIFY_WITH_TIMEOUT(!service.busy(), 10000);
        QCOMPARE(TreeSnapshot::take(media_.path().toStdString()), before);
    }

    void restartFindsEverythingAlreadyDone()
    {
        AppSettings settings(dataPath("settings.ini"));
        LibraryService service(
            &settings, {dataPath("library.db"), dataPath("derived.db"), dataPath("thumbnails")},
            QStringLiteral(WORKER_PROGRAM));
        service.start();
        QTRY_VERIFY_WITH_TIMEOUT(allIndexed(service, kClips), 20000);
    }

    // Categories taken off a video leave its tile, as the badge shows them.
    void takingCategoriesOffUpdatesTheTile()
    {
        AppSettings settings(dataPath("settings.ini"));
        LibraryService service(
            &settings, {dataPath("library.db"), dataPath("derived.db"), dataPath("thumbnails")},
            QStringLiteral(WORKER_PROGRAM));
        LibraryModel model;
        connect(&service, &LibraryService::snapshotChanged, &model,
                [&]
                {
                    model.setSnapshot(service.snapshot());
                });
        service.start();
        QTRY_VERIFY_WITH_TIMEOUT(allIndexed(service, kClips), 20000);
        model.setColumns(4);
        model.click(0, 0, 0);
        const QVariantList target = model.targetIds();
        const auto categoriesOfTile = [&]
        {
            return model.data(model.index(0), LibraryModel::TilesRole)
                .toList()
                .value(0)
                .toMap()
                .value(QStringLiteral("categories"))
                .toStringList();
        };
        for (const char* name : {"One", "Two", "Three"})
        {
            service.createLabel(1, QString::fromUtf8(name), target);
        }
        QTRY_COMPARE(categoriesOfTile(), (QStringList{"One", "Three", "Two"}));
        const QVariantList choices = model.labelChoices(1, target);
        for (const QVariant& choice : choices)
        {
            service.setLabel(target, choice.toMap().value(QStringLiteral("id")).toLongLong(),
                             false);
        }
        QTRY_COMPARE(categoriesOfTile(), QStringList{});
        // The tests after this one expect no labels.
        for (const QVariant& choice : choices)
        {
            service.deleteLabel(choice.toMap().value(QStringLiteral("id")).toLongLong());
        }
        QTRY_VERIFY(service.labels().isEmpty());
    }

    // As a user does it: right-click a video, choose Categories…, untick three of five.
    void categoriesAreTakenOffInTheDialog()
    {
        AppSettings settings(dataPath("settings.ini"));
        LibraryService service(
            &settings, {dataPath("library.db"), dataPath("derived.db"), dataPath("thumbnails")},
            QStringLiteral(WORKER_PROGRAM));
        LibraryModel model;
        connect(&service, &LibraryService::snapshotChanged, &model,
                [&]
                {
                    model.setSnapshot(service.snapshot());
                });
        service.start();
        QTRY_VERIFY_WITH_TIMEOUT(allIndexed(service, kClips), 20000);

        QQuickView view;
        view.engine()->addImageProvider(
            QStringLiteral("poster"),
            new PosterProvider(dataPath("thumbnails"), PosterProvider::Kind::Poster));
        view.setResizeMode(QQuickView::SizeRootObjectToView);
        view.resize(1280, 800);
        view.setInitialProperties({{QStringLiteral("library"), QVariant::fromValue(&service)},
                                   {QStringLiteral("model"), QVariant::fromValue(&model)},
                                   {QStringLiteral("settings"), QVariant::fromValue(&settings)}});
        view.loadFromModule("Fezbeky", "LibraryView");
        QCOMPARE(view.status(), QQuickView::Ready);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));

        QList<QQuickItem*> tiles;
        QTRY_VERIFY((tiles.clear(), collect(view.rootObject(), "Tile", tiles), !tiles.isEmpty()));
        const qint64 videoId = tiles[0]->property("video").toMap().value("id").toLongLong();
        for (const char* name : {"A", "B", "C", "D", "E"})
        {
            service.createLabel(1, QString::fromUtf8(name), {videoId});
        }
        const auto categoriesOf = [&]
        {
            for (const TileData& tile : service.snapshot()->videos)
            {
                if (tile.id == videoId)
                {
                    return tile.labelIds.size();
                }
            }
            return qsizetype(-1);
        };
        QTRY_COMPARE(categoriesOf(), 5);

        QList<QQuickItem*> found;
        QTRY_VERIFY((found.clear(), collect(view.rootObject(), "Tile", found), !found.isEmpty()));
        click(view, found[0], Qt::RightButton);
        QObject* menu = view.rootObject()->findChild<QObject*>(QStringLiteral("tileMenu"));
        QTRY_VERIFY(menu->property("opened").toBool());
        QList<QQuickItem*> items;
        collect(qobject_cast<QQuickItem*>(menu->property("contentItem").value<QObject*>())
                    ->window()
                    ->contentItem(),
                "MenuItem", items);
        QQuickItem* categories = nullptr;
        for (QQuickItem* item : items)
        {
            if (item->property("text").toString().startsWith(QStringLiteral("Categories")))
            {
                categories = item;
            }
        }
        QVERIFY(categories);
        click(view, categories);

        QObject* editor = view.rootObject()->findChild<QObject*>(QStringLiteral("labelEditor"));
        QTRY_VERIFY(editor->property("opened").toBool());
        qInfo() << "dialog title" << editor->property("title").toString();
        for (int i = 0; i < 3; ++i)
        {
            QList<QQuickItem*> boxes;
            QTRY_VERIFY((boxes.clear(), collect(view.contentItem(), "CheckDelegate", boxes),
                         boxes.size() == 5));
            QCOMPARE(boxes[i]->property("checkState").toInt(), int(Qt::Checked));
            click(view, boxes[i]);
            QTRY_COMPARE(categoriesOf(), 4 - i);
        }
        // The badge shows the two left. Each change rebuilt the row, so the tile is found again.
        const auto badgeCount = [&]
        {
            QList<QQuickItem*> now;
            collect(view.rootObject(), "Tile", now);
            for (QQuickItem* tile : now)
            {
                const QVariantMap video = tile->property("video").toMap();
                if (video.value("id").toLongLong() == videoId)
                {
                    return video.value("categories").toStringList().size();
                }
            }
            return qsizetype(-1);
        };
        QTRY_COMPARE(badgeCount(), 2);
        // The tests after this one expect no labels.
        for (const QVariant& label : service.labels())
        {
            service.deleteLabel(label.toMap().value(QStringLiteral("id")).toLongLong());
        }
        QTRY_VERIFY(service.labels().isEmpty());
    }

    // Found on 2026-12-24: renaming a tag to the name of another closed the dialog and changed
    // nothing. The reason was only in the log.
    void renamingToATakenNameSaysSo()
    {
        AppSettings settings(dataPath("settings.ini"));
        LibraryService service(
            &settings, {dataPath("library.db"), dataPath("derived.db"), dataPath("thumbnails")},
            QStringLiteral(WORKER_PROGRAM));
        LibraryModel model;
        service.start();
        QTRY_VERIFY_WITH_TIMEOUT(allIndexed(service, kClips), 20000);
        const qint64 video = service.snapshot()->videos.front().id;
        service.createLabel(0, QStringLiteral("beach"), {video});
        service.createLabel(0, QStringLiteral("sea"), {video});
        service.createLabel(1, QStringLiteral("Travel"), {video});
        QTRY_COMPARE(service.labels().size(), 3);
        const auto idOf = [&](const QString& name) -> qint64
        {
            for (const QVariant& label : service.labels())
            {
                if (label.toMap().value(QStringLiteral("name")).toString() == name)
                {
                    return label.toMap().value(QStringLiteral("id")).toLongLong();
                }
            }
            return 0;
        };
        const qint64 sea = idOf(QStringLiteral("sea"));

        QQuickView view;
        view.setResizeMode(QQuickView::SizeRootObjectToView);
        view.resize(1000, 700);
        view.setInitialProperties({{QStringLiteral("library"), QVariant::fromValue(&service)},
                                   {QStringLiteral("model"), QVariant::fromValue(&model)}});
        view.loadFromModule("Fezbeky", "Sidebar");
        QCOMPARE(view.status(), QQuickView::Ready);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QList<QQuickItem*> entries;
        collect(view.rootObject(), "Entry", entries);
        const auto entry = std::find_if(entries.begin(), entries.end(),
                                        [&](const QQuickItem* item)
                                        {
                                            return item->property("labelId").toLongLong() == sea;
                                        });
        QVERIFY(entry != entries.end());
        click(view, *entry, Qt::RightButton);
        auto* menu = view.rootObject()->findChild<QObject*>(QStringLiteral("labelMenu"));
        QVERIFY(menu);
        QTRY_VERIFY(menu->property("opened").toBool());
        QMetaObject::invokeMethod(menu, "close");
        auto* dialog = view.rootObject()->findChild<QObject*>(QStringLiteral("renameDialog"));
        auto* field = view.rootObject()->findChild<QQuickItem*>(QStringLiteral("renameField"));
        auto* taken = view.rootObject()->findChild<QQuickItem*>(QStringLiteral("nameTaken"));
        QVERIFY(dialog && field && taken);
        field->setProperty("text", QStringLiteral("sea"));
        QMetaObject::invokeMethod(dialog, "open");
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(!taken->isVisible()); // its own name

        // The database compares names in the same way.
        for (const QString& name : {QStringLiteral("beach"), QStringLiteral("  BEACH ")})
        {
            field->setProperty("text", name);
            QVERIFY(taken->isVisible());
            QTest::keyClick(&view, Qt::Key_Return);
            QVERIFY(dialog->property("opened").toBool());
        }
        field->setProperty("text", QStringLiteral("  "));
        QVERIFY(!taken->isVisible());
        QTest::keyClick(&view, Qt::Key_Return);
        QVERIFY(dialog->property("opened").toBool());

        // A category may have the name of a tag, and the other way round.
        field->setProperty("text", QStringLiteral("travel"));
        QVERIFY(!taken->isVisible());
        QTest::keyClick(&view, Qt::Key_Return);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QTRY_COMPARE(idOf(QStringLiteral("travel")), sea);

        // The tests after this one expect no labels.
        for (const QVariant& label : service.labels())
        {
            service.deleteLabel(label.toMap().value(QStringLiteral("id")).toLongLong());
        }
        QTRY_VERIFY(service.labels().isEmpty());
    }

    // As on a real library grouped by category: give one video a second category in the dialog,
    // then open the dialog for another video. It lists that video's categories, and every badge
    // matches the library.
    void theDialogFollowsTheVideoRightClicked()
    {
        AppSettings settings(dataPath("settings.ini"));
        LibraryService service(
            &settings, {dataPath("library.db"), dataPath("derived.db"), dataPath("thumbnails")},
            QStringLiteral(WORKER_PROGRAM));
        LibraryModel model;
        connect(&service, &LibraryService::snapshotChanged, &model,
                [&]
                {
                    model.setSnapshot(service.snapshot());
                });
        service.start();
        QTRY_VERIFY_WITH_TIMEOUT(allIndexed(service, kClips), 20000);

        QQuickView view;
        view.engine()->addImageProvider(
            QStringLiteral("poster"),
            new PosterProvider(dataPath("thumbnails"), PosterProvider::Kind::Poster));
        view.setResizeMode(QQuickView::SizeRootObjectToView);
        view.resize(1280, 800);
        view.setInitialProperties({{QStringLiteral("library"), QVariant::fromValue(&service)},
                                   {QStringLiteral("model"), QVariant::fromValue(&model)},
                                   {QStringLiteral("settings"), QVariant::fromValue(&settings)}});
        view.loadFromModule("Fezbeky", "LibraryView");
        QCOMPARE(view.status(), QQuickView::Ready);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));

        QList<QQuickItem*> tiles;
        QTRY_VERIFY((tiles.clear(), collect(view.rootObject(), "Tile", tiles), tiles.size() >= 2));
        const qint64 first = tiles[0]->property("video").toMap().value("id").toLongLong();
        const qint64 second = tiles[1]->property("video").toMap().value("id").toLongLong();
        service.createLabel(1, QStringLiteral("A"), {first, second});
        service.createLabel(1, QStringLiteral("B"), {});
        QTRY_COMPARE(service.labels().size(), 2);
        model.setGroupBy(QStringLiteral("category"));

        const auto labelsOf = [&](qint64 id)
        {
            for (const TileData& tile : service.snapshot()->videos)
            {
                if (tile.id == id)
                {
                    return tile.labelIds.size();
                }
            }
            return qsizetype(-1);
        };
        const auto tileOf = [&](qint64 id) -> QQuickItem*
        {
            QList<QQuickItem*> now;
            collect(view.rootObject(), "Tile", now);
            for (QQuickItem* tile : now)
            {
                if (tile->property("video").toMap().value("id").toLongLong() == id)
                {
                    return tile;
                }
            }
            return nullptr;
        };
        // Every shown tile's badge against the library.
        const auto badgesWrong = [&]
        {
            QString wrong;
            QList<QQuickItem*> now;
            collect(view.rootObject(), "Tile", now);
            for (QQuickItem* tile : now)
            {
                const QVariantMap video = tile->property("video").toMap();
                const qint64 id = video.value("id").toLongLong();
                const qsizetype shown = video.value("categories").toStringList().size();
                if (shown != labelsOf(id))
                {
                    wrong +=
                        QStringLiteral("%1 shows %2 of %3; ").arg(id).arg(shown).arg(labelsOf(id));
                }
            }
            return wrong;
        };
        QObject* menu = view.rootObject()->findChild<QObject*>(QStringLiteral("tileMenu"));
        QObject* editor = view.rootObject()->findChild<QObject*>(QStringLiteral("labelEditor"));
        const auto openCategories = [&](qint64 id)
        {
            QQuickItem* tile = nullptr;
            QTRY_VERIFY((tile = tileOf(id)) != nullptr);
            click(view, tile, Qt::RightButton);
            QTRY_VERIFY(menu->property("opened").toBool());
            QList<QQuickItem*> items;
            collect(qobject_cast<QQuickItem*>(menu->property("contentItem").value<QObject*>())
                        ->window()
                        ->contentItem(),
                    "MenuItem", items);
            for (QQuickItem* item : items)
            {
                if (item->property("text").toString().startsWith(QStringLiteral("Categories")))
                {
                    click(view, item);
                }
            }
            QTRY_VERIFY(editor->property("opened").toBool());
        };
        const auto boxStates = [&]
        {
            QList<QQuickItem*> boxes;
            collect(view.contentItem(), "CheckDelegate", boxes);
            QList<int> states;
            for (QQuickItem* box : boxes)
            {
                states.append(box->property("checkState").toInt());
            }
            return states;
        };
        const auto closeEditor = [&]
        {
            QMetaObject::invokeMethod(editor, "close");
            QTRY_VERIFY(!editor->property("visible").toBool());
        };

        QTRY_COMPARE(badgesWrong(), QString());
        openCategories(first);
        QCOMPARE(editor->property("targets").toList(), QVariantList{first});
        QTRY_COMPARE(boxStates(), (QList<int>{Qt::Checked, Qt::Unchecked}));
        QList<QQuickItem*> boxes;
        collect(view.contentItem(), "CheckDelegate", boxes);
        click(view, boxes[1]);
        // One click ticks it: the dialog shows the change as soon as the library has it.
        QTRY_COMPARE(labelsOf(first), 2);
        QCOMPARE(boxStates(), (QList<int>{Qt::Checked, Qt::Checked}));
        QTest::qWait(300);
        QCOMPARE(boxStates(), (QList<int>{Qt::Checked, Qt::Checked}));
        closeEditor();
        QTRY_COMPARE(badgesWrong(), QString());

        openCategories(second);
        QCOMPARE(editor->property("targets").toList(), QVariantList{second});
        // B was clicked for the first video, not for this one.
        QTRY_COMPARE(boxStates(), (QList<int>{Qt::Checked, Qt::Unchecked}));
        closeEditor();
        QCOMPARE(labelsOf(second), 1);
        QCOMPARE(badgesWrong(), QString());

        // The tests after this one expect no labels.
        model.setGroupBy(QString());
        for (const QVariant& label : service.labels())
        {
            service.deleteLabel(label.toMap().value(QStringLiteral("id")).toLongLong());
        }
        QTRY_VERIFY(service.labels().isEmpty());
    }

    void backUpAndRestoreInTheApp()
    {
        const QStringList before = TreeSnapshot::take(media_.path().toStdString());
        AppSettings settings(dataPath("settings.ini"));
        LibraryService service(
            &settings, {dataPath("library.db"), dataPath("derived.db"), dataPath("thumbnails")},
            QStringLiteral(WORKER_PROGRAM));
        service.start();
        QTRY_VERIFY_WITH_TIMEOUT(allIndexed(service, kClips), 20000);
        QTRY_VERIFY_WITH_TIMEOUT(!service.busy(), 10000);

        QTemporaryDir elsewhere;
        const QString file = elsewhere.filePath(QStringLiteral("backup.db"));
        QSignalSpy backedUp(service.backup(), &LibraryBackup::finished);
        service.backup()->backUp(QUrl::fromLocalFile(file).toString(), true);
        QVERIFY(service.backup()->busy());
        QTRY_COMPARE_WITH_TIMEOUT(backedUp.count(), 1, 20000);
        QVERIFY2(backedUp[0][0].toBool(), qPrintable(backedUp[0][1].toString()));
        QVERIFY(!std::filesystem::exists(dataPath("backup-in-progress.db")));

        // A change made after the backup, which the restore takes back.
        const QVariantList first{static_cast<qint64>(service.snapshot()->videos.front().id)};
        service.createLabel(0, QStringLiteral("after the backup"), first);
        QTRY_COMPARE(service.labels().size(), 1);

        const QVariantMap info = inspect(service, QUrl::fromLocalFile(file).toString());
        QVERIFY2(info.value(QStringLiteral("ok")).toBool(),
                 qPrintable(info.value(QStringLiteral("error")).toString()));
        QCOMPARE(info.value(QStringLiteral("videos")).toInt(), kClips);
        QCOMPARE(info.value(QStringLiteral("thumbnails")).toInt(), kClips);
        QCOMPARE(info.value(QStringLiteral("folders")).toStringList(), QStringList{media_.path()});

        QSignalSpy restored(service.backup(), &LibraryBackup::restoreFinished);
        service.backup()->restore();
        QTRY_COMPARE_WITH_TIMEOUT(restored.count(), 1, 20000);
        QVERIFY2(restored[0][0].toBool(), qPrintable(restored[0][1].toString()));
        QTRY_VERIFY(service.snapshot()->generation == 1 && service.labels().isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(allIndexed(service, kClips), 20000);
        QCOMPARE(settings.videoFolders(), QStringList{media_.path()});

        // The indexer runs again: a new video is found and indexed.
        QTRY_VERIFY_WITH_TIMEOUT(!service.busy(), 10000);
        QCOMPARE(TreeSnapshot::take(media_.path().toStdString()), before);
    }

    void aDamagedBackupIsRefusedBeforeAnythingChanges()
    {
        AppSettings settings(dataPath("settings.ini"));
        LibraryService service(
            &settings, {dataPath("library.db"), dataPath("derived.db"), dataPath("thumbnails")},
            QStringLiteral(WORKER_PROGRAM));
        service.start();
        QTRY_VERIFY_WITH_TIMEOUT(allIndexed(service, kClips), 20000);
        QTemporaryDir elsewhere;
        const QString file = elsewhere.filePath(QStringLiteral("not-a-backup.db"));
        QFile junk(file);
        QVERIFY(junk.open(QIODevice::WriteOnly));
        junk.write(QByteArray(5000, 'x'));
        junk.close();
        const QVariantMap info = inspect(service, file);
        QVERIFY(!info.value(QStringLiteral("ok")).toBool());
        QVERIFY(!info.value(QStringLiteral("error")).toString().isEmpty());
        QSignalSpy restored(service.backup(), &LibraryBackup::restoreFinished);
        service.backup()->restore(); // nothing checked, so nothing to restore
        QTest::qWait(300);
        QCOMPARE(restored.count(), 0);
        QVERIFY(!service.backup()->busy());
    }

    void aRestoreRescuesALibraryThatCantBeOpened_data()
    {
        QTest::addColumn<bool>("damaged");
        QTest::newRow("made by a newer version") << false;
        QTest::newRow("damaged") << true;
    }

    // Found on 2026-12-24: the message that the library can't be opened stayed on the screen after
    // a restore had put a good one in its place. A damaged library couldn't be replaced at all.
    void aRestoreRescuesALibraryThatCantBeOpened()
    {
        QFETCH(const bool, damaged);
        QTemporaryDir folder;
        const std::filesystem::path root(folder.path().toStdString());
        const LibraryWriter::Paths paths{root / "library.db", root / "derived.db",
                                         root / "thumbnails"};
        LibraryStore(paths.libraryDb).createLabel(LabelKind::Tag, QStringLiteral("beach"));
        UserDataBackup({paths.libraryDb, paths.derivedDb, paths.thumbnails, root / "settings.ini"})
            .create(root / "backup.db", false);
        if (damaged)
        {
            QFile library(QFile::decodeName(paths.libraryDb.c_str()));
            QVERIFY(library.open(QIODevice::WriteOnly));
            library.write(QByteArray(9000, 'x'));
        }
        else
        {
            Database(paths.libraryDb, Database::Mode::ReadWrite).exec("PRAGMA user_version = 999");
        }

        AppSettings settings(root / "settings.ini");
        LibraryService service(&settings, paths, QStringLiteral(WORKER_PROGRAM));
        service.start();
        QTRY_VERIFY(!service.problem().isEmpty());
        QSignalSpy problemChanged(&service, &LibraryService::problemChanged);

        const QString backup = folder.filePath(QStringLiteral("backup.db"));
        QVERIFY(inspect(service, backup).value(QStringLiteral("ok")).toBool());
        QSignalSpy restored(service.backup(), &LibraryBackup::restoreFinished);
        service.backup()->restore();
        QTRY_COMPARE_WITH_TIMEOUT(restored.count(), 1, 20000);
        QVERIFY2(restored[0][0].toBool(), qPrintable(restored[0][1].toString()));
        QTRY_COMPARE(service.labels().size(), 1);
        QCOMPARE(service.problem(), QString());
        QCOMPARE(problemChanged.count(), 1);
    }

    // Found on 2026-12-24: the window stood still while a backup was copied and checked, and the
    // copy stayed on disk when the user then chose not to restore it.
    void aBackupIsCheckedInTheBackground()
    {
        QTemporaryDir folder;
        const std::filesystem::path root(folder.path().toStdString());
        const LibraryWriter::Paths paths{root / "library.db", root / "derived.db",
                                         root / "thumbnails"};
        LibraryStore(paths.libraryDb).createLabel(LabelKind::Tag, QStringLiteral("beach"));
        UserDataBackup({paths.libraryDb, paths.derivedDb, paths.thumbnails, root / "settings.ini"})
            .create(root / "backup.db", false);
        AppSettings settings(root / "settings.ini");
        LibraryService service(&settings, paths, QStringLiteral(WORKER_PROGRAM));

        const QString backup = folder.filePath(QStringLiteral("backup.db"));
        QSignalSpy inspected(service.backup(), &LibraryBackup::inspected);
        service.backup()->inspect(backup);
        QCOMPARE(inspected.count(), 0); // it returned before there was an answer
        QVERIFY(service.backup()->busy());
        service.backup()->discard(); // still in use, so it stays
        QCOMPARE(copiesOfBackups(root).size(), 1);
        QVERIFY(inspected.wait(20000));
        const QVariantMap info = inspected[0][0].toMap();
        QVERIFY(info.value(QStringLiteral("ok")).toBool());
        QCOMPARE(info.value(QStringLiteral("tags")).toInt(), 1);
        QVERIFY(!service.backup()->busy());
        QCOMPARE(copiesOfBackups(root).size(), 1);

        service.backup()->discard();
        QCOMPARE(copiesOfBackups(root), QStringList());
        QSignalSpy started(&service, &LibraryService::restoreStarted);
        service.backup()->restore(); // nothing left to restore
        QCOMPARE(started.count(), 0);

        // A file that opens but can't be read.
        const QVariantMap unreadable = inspect(service, QStringLiteral("/proc/self/mem"));
        QVERIFY2(unreadable.value(QStringLiteral("error")).toString().startsWith(u"Cannot read"),
                 qPrintable(unreadable.value(QStringLiteral("error")).toString()));
        QCOMPARE(copiesOfBackups(root), QStringList());
    }

    // Found on 2026-12-25: a file that couldn't be read was listed twice from the start, once more
    // after every change in its folder, and also after the folder was removed.
    void anUnreadableFileIsListedOnce()
    {
        const QTemporaryDir media;
        const QTemporaryDir data;
        const std::filesystem::path root(data.path().toStdString());
        const QString locked = media.filePath(QStringLiteral("locked.mp4"));
        const auto add = [&media](const char* name)
        {
            QFile file(media.filePath(QString::fromLatin1(name)));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(name);
            QVERIFY(file.flush()); // or it would change the time again
            QVERIFY(file.setFileTime(QDateTime::currentDateTime().addSecs(-600),
                                     QFileDevice::FileModificationTime));
        };
        add("locked.mp4");
        QVERIFY(QFile::setPermissions(locked, {}));

        AppSettings settings(root / "settings.ini");
        LibraryService service(&settings,
                               {root / "library.db", root / "derived.db", root / "thumbnails"},
                               QStringLiteral(WORKER_PROGRAM));
        service.start();
        QVERIFY(service.addFolder(media.path()).isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(service.unreadable(), QStringList{locked}, 10000);
        for (const char* name : {"first.mp4", "second.mp4"})
        {
            const std::size_t videos = service.snapshot()->videos.size();
            add(name);
            QTRY_COMPARE_WITH_TIMEOUT(service.snapshot()->videos.size(), videos + 1, 20000);
            QCOMPARE(service.unreadable(), QStringList{locked});
        }

        service.removeFolder(media.path());
        QTRY_COMPARE_WITH_TIMEOUT(service.unreadable(), QStringList(), 10000);
    }

    // Found on 2026-12-25: while a video was being copied, every change to it asked for another
    // complete scan of all folders, and those asked for more. After 50 seconds there were two a
    // second.
    void aLongCopyDoesNotPileUpScans()
    {
        const QTemporaryDir media;
        const QTemporaryDir elsewhere;
        const QTemporaryDir data;
        const std::filesystem::path root(data.path().toStdString());
        AppSettings settings(root / "settings.ini");
        LibraryService service(&settings,
                               {root / "library.db", root / "derived.db", root / "thumbnails"},
                               QStringLiteral(WORKER_PROGRAM));
        service.start();
        QVERIFY(service.addFolder(media.path()).isEmpty());
        QVERIFY(service.addFolder(elsewhere.path()).isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(service.snapshot() && !service.busy(), 10000);

        QFile copy(media.filePath(QStringLiteral("long.mp4")));
        QVERIFY(copy.open(QIODevice::WriteOnly));
        QTimer writing;
        connect(&writing, &QTimer::timeout, this,
                [&copy]
                {
                    copy.write(QByteArray(1000, 'x'));
                    copy.flush();
                });
        writing.start(300);
        QTest::qWait(25000);
        // Every complete scan begins with a new snapshot, and the scans of the changed folder lead
        // to one every 2 seconds.
        QSignalSpy snapshots(&service, &LibraryService::snapshotChanged);
        QTest::qWait(10000);
        QVERIFY2(snapshots.count() >= 1 && snapshots.count() <= 10,
                 qPrintable(QString::number(snapshots.count())));
    }

    // Found on 2026-12-25: what was asked just before closing was dropped nearly every time.
    void theLastChangeIsSavedWhenTheAppCloses()
    {
        const QTemporaryDir data;
        const std::filesystem::path root(data.path().toStdString());
        const LibraryWriter::Paths paths{root / "library.db", root / "derived.db",
                                         root / "thumbnails"};
        std::int64_t video = 0;
        {
            LibraryStore store(paths.libraryDb);
            const std::int64_t volume =
                store.volumeId(QStringLiteral("disk"), QStringLiteral("Disk"));
            store.applyScan(volume, store.beginScan(), {{"a.mp4", 1, 1, "a", false}});
            video = store.videos().front().id;
        }
        AppSettings settings(root / "settings.ini");
        for (int i = 1; i <= 10; ++i)
        {
            {
                LibraryService service(&settings, paths, QStringLiteral(WORKER_PROGRAM));
                service.start();
                QTRY_VERIFY(service.snapshot());
                QTest::qWait(50); // so that its thread has nothing to do
                service.savePosition(video, 100 + i, 1000);
            }
            QCOMPARE(LibraryStore(paths.libraryDb).videos().front().positionMs, (100 + i) * 1000);
        }
    }

    void addingAFolderTwiceIsRefused()
    {
        AppSettings settings(dataPath("settings.ini"));
        LibraryService service(
            &settings, {dataPath("library.db"), dataPath("derived.db"), dataPath("thumbnails")},
            QStringLiteral(WORKER_PROGRAM));
        QVERIFY(!service.addFolder(media_.path()).isEmpty());
        QVERIFY(!service.addFolder(QStringLiteral("relative/path")).isEmpty());
        QVERIFY(!service.addFolder(media_.filePath(QStringLiteral("nope"))).isEmpty());
    }
};

QTEST_MAIN(TestLibraryService)
#include "TestLibraryService.moc"
