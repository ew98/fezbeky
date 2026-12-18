// SPDX-License-Identifier: MIT
#include "ui/AppSettings.h"
#include "ui/LibraryModel.h"
#include "ui/LibraryService.h"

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
