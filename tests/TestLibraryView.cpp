// SPDX-License-Identifier: MIT
#include "core/PictureStrip.h"
#include "ui/AppSettings.h"
#include "ui/LibraryModel.h"
#include "ui/LibraryService.h"
#include "ui/PosterProvider.h"

#include <QProcess>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickView>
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
    std::unique_ptr<QQuickView> view_;
    QQuickItem* grid_ = nullptr;

    static QUrl qml(const char* name)
    {
        return QUrl::fromLocalFile(QStringLiteral(QML_FOLDER "/") + QLatin1String(name));
    }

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
            snapshot->videos.push_back(tile);
        }
        model_->setSnapshot(snapshot);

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
        view_->setSource(qml("LibraryView.qml"));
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
