// SPDX-License-Identifier: MIT
#include "FakeTrash.hpp"
#include "catalog/LibraryService.hpp"
#include "core/AppSettings.hpp"
#include "ui/LibraryModel.hpp"
#include "ui/VideoTrash.hpp"

#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickView>
#include <QTemporaryDir>
#include <QTest>

#include <ctime>
#include <fcntl.h>
#include <sys/stat.h>

using namespace fezbeky;

// Moving videos chosen in the library to the Trash, with the real library and a stand-in for the
// file manager.
class TestVideoTrash : public QObject
{
    Q_OBJECT

private:
    std::unique_ptr<QTemporaryDir> dir_;
    std::filesystem::path media_;
    std::unique_ptr<AppSettings> settings_;
    std::unique_ptr<LibraryService> library_;
    std::unique_ptr<LibraryModel> model_;
    std::unique_ptr<VideoTrash> videoTrash_;
    FakeTrash* trash_ = nullptr;

    static QUrl qml(const char* name)
    {
        return QUrl::fromLocalFile(QStringLiteral(QML_FOLDER "/") + QLatin1String(name));
    }

    void write(const char* rel, const QByteArray& bytes) const
    {
        const std::filesystem::path path = media_ / rel;
        std::filesystem::create_directories(path.parent_path());
        QFile file(QFile::decodeName(path.c_str()));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(bytes), bytes.size());
        file.close();
        const timespec old = {std::time(nullptr) - 600, 0};
        const timespec times[2] = {old, old};
        ::utimensat(AT_FDCWD, path.c_str(), times, 0);
    }

    // The video whose file has this name, or nothing.
    const TileData* video(const char* name) const
    {
        for (const TileData& tile : library_->snapshot()->videos)
        {
            if (tile.title == QLatin1String(name))
            {
                return &tile;
            }
        }
        return nullptr;
    }

    qint64 idOf(const char* name) const
    {
        const TileData* tile = video(name);
        return tile != nullptr ? tile->id : 0;
    }

    static QQuickItem* find(QQuickItem* item, QStringView name)
    {
        if (item->objectName() == name)
        {
            return item;
        }
        for (QQuickItem* child : item->childItems())
        {
            if (QQuickItem* found = find(child, name))
            {
                return found;
            }
        }
        return nullptr;
    }

private slots:
    void initTestCase()
    {
        QQuickStyle::setStyle(QStringLiteral("Basic"));
        qmlRegisterSingletonType(qml("Theme.qml"), "Fezbeky", 1, 0, "Theme");
        qmlRegisterType(qml("Tile.qml"), "Fezbeky", 1, 0, "Tile");
        qmlRegisterType(qml("Sidebar.qml"), "Fezbeky", 1, 0, "Sidebar");
        qmlRegisterType(qml("LabelEditor.qml"), "Fezbeky", 1, 0, "LabelEditor");
        qmlRegisterUncreatableType<LibraryModel>("Fezbeky", 1, 0, "LibraryModel", {});
        qmlRegisterUncreatableType<LibraryService>("Fezbeky", 1, 0, "LibraryService", {});
        qmlRegisterUncreatableType<AppSettings>("Fezbeky", 1, 0, "AppSettings", {});
        qmlRegisterUncreatableType<VideoTrash>("Fezbeky", 1, 0, "VideoTrash", {});
    }

    void init()
    {
        dir_ = std::make_unique<QTemporaryDir>();
        const std::filesystem::path folder(dir_->path().toStdString());
        media_ = folder / "media";
        std::filesystem::create_directories(folder / "thumbnails");
        std::filesystem::create_directories(folder / "trash");
        write("one/alone.mp4", QByteArray(3000, 'a'));
        // Two copies of one video.
        write("one/twice.mp4", QByteArray(4000, 'b'));
        write("two/twice.mp4", QByteArray(4000, 'b'));
        write("two/other.mp4", QByteArray(5000, 'c'));

        settings_ = std::make_unique<AppSettings>(folder / "settings.ini");
        library_ = std::make_unique<LibraryService>(settings_.get(),
                                                    LibraryWriter::Paths{folder / "library.db",
                                                                         folder / "derived.db",
                                                                         folder / "thumbnails"},
                                                    QStringLiteral(WORKER_PROGRAM));
        model_ = std::make_unique<LibraryModel>();
        connect(library_.get(), &LibraryService::snapshotChanged, model_.get(),
                [this]
                {
                    model_->setSnapshot(library_->snapshot());
                });
        auto trash = std::make_unique<FakeTrash>(folder / "trash");
        trash_ = trash.get();
        videoTrash_ = std::make_unique<VideoTrash>(library_.get(), std::move(trash));
        videoTrash_->setTimes(400, 5000);
        library_->start();
        QVERIFY(library_->addFolder(QString::fromStdString(media_.native())).isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(library_->snapshot() && library_->snapshot()->videos.size() == 3 &&
                                     !library_->busy(),
                                 20000);
    }

    void cleanup()
    {
        videoTrash_.reset();
        model_.reset();
        library_.reset();
        settings_.reset();
        dir_.reset();
    }

    void movesAfterTheWait()
    {
        const qint64 id = idOf("alone");
        videoTrash_->moveLater({id});
        QCOMPARE(videoTrash_->pending(), QVariantList{id});
        QCOMPARE(videoTrash_->waiting(), 1);
        QCOMPARE(videoTrash_->secondsLeft(), 1);
        QVERIFY(std::filesystem::exists(media_ / "one/alone.mp4"));
        QTRY_VERIFY(!std::filesystem::exists(media_ / "one/alone.mp4"));
        // Out of the library at once, not after the next scan.
        QTRY_VERIFY(video("alone") == nullptr);
        QVERIFY(videoTrash_->pending().isEmpty());
        QCOMPARE(videoTrash_->message(), QStringLiteral("1 video was moved to the Trash."));
        QCOMPARE(trash_->requests.size(), std::size_t(1));
    }

    void undoTakesThemBack()
    {
        videoTrash_->moveLater({idOf("alone"), idOf("other")});
        QCOMPARE(videoTrash_->waiting(), 2);
        videoTrash_->undo();
        QVERIFY(videoTrash_->pending().isEmpty());
        QTest::qWait(800);
        QVERIFY(trash_->requests.empty());
        QVERIFY(std::filesystem::exists(media_ / "one/alone.mp4"));
        QVERIFY(std::filesystem::exists(media_ / "two/other.mp4"));
    }

    void onlyTheFileTheTilePlaysIsMoved()
    {
        const TileData* twice = video("twice");
        QVERIFY(twice);
        const std::filesystem::path shown = twice->path;
        const std::filesystem::path other =
            shown == media_ / "one/twice.mp4" ? media_ / "two/twice.mp4" : media_ / "one/twice.mp4";
        const qint64 id = twice->id;
        videoTrash_->moveLater({id});
        QTRY_VERIFY(!std::filesystem::exists(shown));
        QVERIFY(std::filesystem::exists(other));
        // The other copy keeps the video in the library, and is now the one it plays.
        QTRY_VERIFY(video("twice") != nullptr && video("twice")->path == other);
        QCOMPARE(video("twice")->id, id);
    }

    void aFileThatChangedStays()
    {
        videoTrash_->moveLater({idOf("other")});
        write("two/other.mp4", QByteArray(5001, 'c'));
        QTRY_VERIFY(videoTrash_->pending().isEmpty());
        QVERIFY(trash_->requests.empty());
        QVERIFY(std::filesystem::exists(media_ / "two/other.mp4"));
        QVERIFY(videoTrash_->message().contains(QStringLiteral("changed")));
    }

    void aFileThatIsGoneIsSaidToBe()
    {
        const qint64 id = idOf("other");
        std::filesystem::remove(media_ / "two/other.mp4");
        videoTrash_->moveLater({id});
        QVERIFY(videoTrash_->pending().isEmpty());
        QVERIFY(videoTrash_->message().startsWith(QStringLiteral("1 video can't be moved")));
    }

    void noFileManagerMovesNothing()
    {
        trash_->broken = true;
        videoTrash_->moveLater({idOf("alone")});
        QTRY_VERIFY(videoTrash_->message().startsWith(QStringLiteral("Nothing was moved")));
        QVERIFY(videoTrash_->pending().isEmpty());
        QVERIFY(std::filesystem::exists(media_ / "one/alone.mp4"));
    }

    // The Delete key and the menu do nothing until Settings allows it.
    void theLibraryViewAsksSettingsFirst()
    {
        QQuickView view;
        view.setResizeMode(QQuickView::SizeRootObjectToView);
        view.resize(1280, 800);
        view.setInitialProperties(
            {{QStringLiteral("library"), QVariant::fromValue(library_.get())},
             {QStringLiteral("model"), QVariant::fromValue(model_.get())},
             {QStringLiteral("settings"), QVariant::fromValue(settings_.get())},
             {QStringLiteral("trash"), QVariant::fromValue(videoTrash_.get())}});
        view.setSource(qml("LibraryView.qml"));
        QCOMPARE(view.status(), QQuickView::Ready);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QQuickItem* root = view.rootObject();
        QTRY_VERIFY(model_->rowCount() > 0);

        QQuickItem* grid = root->findChild<QQuickItem*>(QStringLiteral("grid"));
        QVERIFY(grid);
        QObject* menu = root->findChild<QObject*>(QStringLiteral("tileMenu"));
        QQuickItem* trashItem = root->findChild<QQuickItem*>(QStringLiteral("trashItem"));
        QVERIFY(menu && trashItem);
        const auto menuOffersTrash = [&]
        {
            // The first tile; a right-click selects it and opens the menu.
            const QPoint at = grid->mapToScene(QPointF(120, 60)).toPoint();
            QTest::mouseClick(&view, Qt::RightButton, {}, at);
            [&]
            {
                QTRY_VERIFY(menu->property("opened").toBool());
            }();
            const bool offered = trashItem->isVisible();
            QTest::keyClick(&view, Qt::Key_Escape);
            [&]
            {
                QTRY_VERIFY(!menu->property("opened").toBool());
            }();
            return offered;
        };

        QVERIFY(!menuOffersTrash());
        model_->selectAll();
        grid->forceActiveFocus();
        QTest::keyClick(&view, Qt::Key_Delete);
        QVERIFY(videoTrash_->pending().isEmpty());

        settings_->setTrashAllowed(true);
        QVERIFY(menuOffersTrash());
        model_->selectAll();
        grid->forceActiveFocus();
        QTest::keyClick(&view, Qt::Key_Delete);
        QCOMPARE(videoTrash_->waiting(), 3);
        QCOMPARE(model_->selectionCount(), 0);
        QQuickItem* bar = find(root, u"trashBar");
        QVERIFY(bar && bar->isVisible());
        QQuickItem* undo = find(root, u"trashUndo");
        QVERIFY(undo && undo->isVisible());
        const QPoint at =
            undo->mapToScene(QPointF(undo->width() / 2, undo->height() / 2)).toPoint();
        QTest::mouseClick(&view, Qt::LeftButton, {}, at);
        QVERIFY(videoTrash_->pending().isEmpty());
        QTest::qWait(800);
        QVERIFY(trash_->requests.empty());
        QCOMPARE(library_->snapshot()->videos.size(), std::size_t(3));
    }

    // The sidebar opens the Trash in the Files app.
    void theSidebarOpensTheTrash()
    {
        QQuickView view;
        view.setResizeMode(QQuickView::SizeRootObjectToView);
        view.resize(1280, 800);
        view.setInitialProperties(
            {{QStringLiteral("library"), QVariant::fromValue(library_.get())},
             {QStringLiteral("model"), QVariant::fromValue(model_.get())},
             {QStringLiteral("settings"), QVariant::fromValue(settings_.get())},
             {QStringLiteral("trash"), QVariant::fromValue(videoTrash_.get())}});
        view.setSource(qml("LibraryView.qml"));
        QCOMPARE(view.status(), QQuickView::Ready);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QQuickItem* entry = find(view.rootObject(), u"trashEntry");
        QVERIFY(entry && entry->isVisible());
        const QPoint at =
            entry->mapToScene(QPointF(entry->width() / 2, entry->height() / 2)).toPoint();
        QTest::mouseClick(&view, Qt::LeftButton, {}, at);
        QCOMPARE(trash_->shows, 1);
        QVERIFY(videoTrash_->message().isEmpty());

        trash_->broken = true;
        QTest::mouseClick(&view, Qt::LeftButton, {}, at);
        QCOMPARE(trash_->shows, 2);
        QVERIFY(videoTrash_->message().startsWith(QStringLiteral("The Trash can't be shown")));
    }
};

QTEST_MAIN(TestVideoTrash)
#include "TestVideoTrash.moc"
