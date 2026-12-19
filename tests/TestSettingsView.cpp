// SPDX-License-Identifier: MIT
#include "ui/AppSettings.h"
#include "ui/LibraryService.h"
#include "ui/LicenceNotices.h"
#include "ui/LogFolder.h"

#include <QFile>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickView>
#include <QTemporaryDir>
#include <QTest>

#include <filesystem>
#include <memory>

using namespace fezbeky;

// The real Settings screen, with the wheel turned as a person would.
class TestSettingsView : public QObject
{
    Q_OBJECT

private:
    static QUrl qml(const char* name)
    {
        return QUrl::fromLocalFile(QStringLiteral(QML_FOLDER "/") + QLatin1String(name));
    }

    void wheel(const QQuickItem* item, int notches)
    {
        const QPointF middle = item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
        QTest::wheelEvent(view_.get(), middle, QPoint(0, notches * 120));
    }

    // Down by at least a given part of its height per notch, to the end, and back to the start.
    void scrolls(QQuickItem* list, double part)
    {
        const double start = list->property("contentY").toDouble();
        wheel(list, -1);
        const double moved = list->property("contentY").toDouble() - start;
        QVERIFY2(moved >= list->height() * part - 1, qPrintable(QString::number(moved)));
        wheel(list, -1000);
        QVERIFY(list->property("atYEnd").toBool());
        wheel(list, 1000);
        QVERIFY(list->property("atYBeginning").toBool());
    }

    QTemporaryDir dir_;
    std::unique_ptr<AppSettings> settings_;
    std::unique_ptr<LibraryService> library_;
    std::unique_ptr<LogFolder> logs_;
    std::unique_ptr<LicenceNotices> notices_;
    std::unique_ptr<QQuickView> view_;

private slots:
    void initTestCase()
    {
        QQuickStyle::setStyle(QStringLiteral("Basic"));
        qmlRegisterSingletonType(qml("Theme.qml"), "Fezbeky", 1, 0, "Theme");
        qmlRegisterUncreatableType<LibraryService>("Fezbeky", 1, 0, "LibraryService", {});
        qmlRegisterUncreatableType<AppSettings>("Fezbeky", 1, 0, "AppSettings", {});
        qmlRegisterUncreatableType<LogFolder>("Fezbeky", 1, 0, "LogFolder", {});
        qmlRegisterUncreatableType<LicenceNotices>("Fezbeky", 1, 0, "LicenceNotices", {});

        const std::filesystem::path folder(dir_.path().toStdString());
        const QString file = dir_.filePath(QStringLiteral("notices.txt"));
        QFile text(file);
        QVERIFY(text.open(QIODevice::WriteOnly));
        for (int i = 0; i < 2000; ++i)
        {
            text.write("One line of a licence\n");
        }
        text.close();
        settings_ = std::make_unique<AppSettings>(folder / "settings.ini");
        library_ = std::make_unique<LibraryService>(
            settings_.get(),
            LibraryWriter::Paths{folder / "library.db", folder / "derived.db",
                                 folder / "thumbnails"},
            QStringLiteral("/nonexistent/worker")); // never started
        logs_ = std::make_unique<LogFolder>(folder / "logs");
        notices_ = std::make_unique<LicenceNotices>(file);

        view_ = std::make_unique<QQuickView>();
        view_->setResizeMode(QQuickView::SizeRootObjectToView);
        view_->resize(1000, 600);
        view_->setInitialProperties(
            {{QStringLiteral("library"), QVariant::fromValue(library_.get())},
             {QStringLiteral("settings"), QVariant::fromValue(settings_.get())},
             {QStringLiteral("about"), QVariantMap{{QStringLiteral("built"), QStringLiteral("now")},
                                                   {QStringLiteral("copyright"), QString()},
                                                   {QStringLiteral("url"), QString()}}},
             {QStringLiteral("logs"), QVariant::fromValue(logs_.get())},
             {QStringLiteral("notices"), QVariant::fromValue(notices_.get())}});
        view_->setSource(qml("SettingsView.qml"));
        QCOMPARE(view_->status(), QQuickView::Ready);
        view_->show();
        QVERIFY(QTest::qWaitForWindowExposed(view_.get()));
    }

    void cleanupTestCase()
    {
        view_.reset();
        library_.reset();
    }

    void thePageScrolls()
    {
        const auto* page =
            view_->rootObject()->findChild<QQuickItem*>(QStringLiteral("settingsPage"));
        QVERIFY(page);
        auto* content = page->property("contentItem").value<QQuickItem*>();
        QVERIFY(content);
        QTRY_VERIFY(content->property("contentHeight").toDouble() > content->height() * 1.5);
        scrolls(content, 0.25);
    }

    void theLicencesScroll()
    {
        auto* dialog = view_->rootObject()->findChild<QObject*>(QStringLiteral("licences"));
        QVERIFY(dialog);
        QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        auto* list = dialog->findChild<QQuickItem*>(QStringLiteral("notices"));
        QVERIFY(list);
        QCOMPARE(list->property("count").toInt(), 2001);
        scrolls(list, 0.5);
    }
};

QTEST_MAIN(TestSettingsView)
#include "TestSettingsView.moc"
