// SPDX-License-Identifier: MIT
#include "catalog/LibraryService.hpp"
#include "core/AppSettings.hpp"
#include "db/LibraryStore.hpp"
#include "db/UserDataBackup.hpp"
#include "ui/LicenceNotices.hpp"
#include "ui/LogFolder.hpp"
#include "ui/PathCompleter.hpp"

#include <QDir>
#include <QFile>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickView>
#include <QSignalSpy>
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

    // Rows of a list are only reachable through the items they are shown in.
    static QQuickItem* findShown(QQuickItem* parent, const QString& name)
    {
        for (QQuickItem* child : parent->childItems())
        {
            if (child->objectName() == name && child->isVisible())
            {
                return child;
            }
            if (QQuickItem* found = findShown(child, name))
            {
                return found;
            }
        }
        return nullptr;
    }

    static QQuickItem* rowOf(QQuickItem* parent, const QString& folder)
    {
        for (QQuickItem* child : parent->childItems())
        {
            if (child->objectName() == u"folderRow" && child->property("modelData") == folder)
            {
                return child;
            }
            if (QQuickItem* found = rowOf(child, folder))
            {
                return found;
            }
        }
        return nullptr;
    }

    void click(QQuickItem* item)
    {
        QTest::mouseClick(
            view_.get(), Qt::LeftButton, {},
            item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint());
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
        view_->loadFromModule("Fezbeky", "SettingsView");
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

    void aFolderIsChangedInPlace()
    {
        const QString first = dir_.filePath(QStringLiteral("Videos"));
        const QString renamed = dir_.filePath(QStringLiteral("Films"));
        QVERIFY(QDir().mkpath(first));
        QVERIFY(QDir().mkpath(renamed));
        QVERIFY(QDir().mkpath(dir_.filePath(QStringLiteral("Other"))));
        QVERIFY(library_->addFolder(first).isEmpty());
        QVERIFY(library_->addFolder(dir_.filePath(QStringLiteral("Other"))).isEmpty());

        QQuickItem* row = nullptr;
        QTRY_VERIFY((row = rowOf(view_->rootObject(), first)));
        QTest::qWait(200); // until the new rows are laid out, or the click lands elsewhere
        QQuickItem* change = findShown(row, QStringLiteral("changeFolder"));
        QVERIFY(change);
        click(change);
        QQuickItem* field = nullptr;
        QTRY_VERIFY((field = findShown(row, QStringLiteral("changeField"))));
        QCOMPARE(field->property("text").toString(), first);
        QTRY_VERIFY(field->hasActiveFocus());

        // A path that isn't there is explained, and nothing changes.
        QVERIFY(field->setProperty("text", dir_.filePath(QStringLiteral("nowhere"))));
        QTest::keyClick(view_.get(), Qt::Key_Return);
        QQuickItem* error = nullptr;
        QTRY_VERIFY((error = findShown(row, QStringLiteral("changeError"))));
        QVERIFY(error->property("text").toString().contains(QStringLiteral("no folder")));
        QCOMPARE(settings_->videoFolders().first(), first);

        QVERIFY(field->setProperty("text", renamed));
        QTest::keyClick(view_.get(), Qt::Key_Return);
        // The folder keeps its place in the list.
        QTRY_COMPARE(settings_->videoFolders(),
                     QStringList({renamed, dir_.filePath(QStringLiteral("Other"))}));
        QTRY_VERIFY(!findShown(view_->rootObject(), QStringLiteral("changeField")));
        library_->removeFolder(renamed);
        library_->removeFolder(dir_.filePath(QStringLiteral("Other")));
    }

    // Found on 2026-12-24: Esc ended the change instead of only closing the suggestions.
    void escapeClosesTheSuggestionsFirst()
    {
        const QString folder = dir_.filePath(QStringLiteral("Change me/Now"));
        QVERIFY(QDir().mkpath(folder));
        QVERIFY(library_->addFolder(folder).isEmpty());
        QQuickItem* row = nullptr;
        QTRY_VERIFY((row = rowOf(view_->rootObject(), folder)));
        QTest::qWait(200); // laid out
        click(findShown(row, QStringLiteral("changeFolder")));
        QQuickItem* field = nullptr;
        QTRY_VERIFY((field = findShown(row, QStringLiteral("changeField"))));
        QTRY_VERIFY(field->hasActiveFocus());
        const QString typed = dir_.filePath(QStringLiteral("Change me/N"));
        QVERIFY(field->setProperty("text", typed));
        QVERIFY(QMetaObject::invokeMethod(field, "completeNow"));
        QTRY_VERIFY(field->property("suggesting").toBool());
        QTest::keyClick(view_.get(), Qt::Key_Escape);
        QTRY_VERIFY(!field->property("suggesting").toBool());
        QVERIFY(row->property("editing").toBool());
        QCOMPARE(field->property("text").toString(), typed);

        // Browse… starts beside the folder being changed.
        auto* picker = view_->rootObject()->findChild<QObject*>(QStringLiteral("folderPicker"));
        QVERIFY(picker);
        click(findShown(row, QStringLiteral("changeBrowse")));
        QTRY_VERIFY(picker->property("opened").toBool());
        QCOMPARE(picker->property("folder").toUrl(),
                 QUrl::fromLocalFile(dir_.filePath(QStringLiteral("Change me"))));
        QVERIFY(QMetaObject::invokeMethod(picker, "reject"));
        QTRY_VERIFY(!picker->property("visible").toBool());

        field->forceActiveFocus();
        QTest::keyClick(view_.get(), Qt::Key_Escape);
        QVERIFY(!row->property("editing").toBool());
        library_->removeFolder(folder);
    }

    void mouseBackButtonIsTheBackArrow()
    {
        QSignalSpy closed(view_->rootObject(), SIGNAL(closed()));
        const QPoint middle(view_->width() / 2, view_->height() / 2);
        QTest::mouseClick(view_.get(), Qt::BackButton, {}, middle);
        QCOMPARE(closed.count(), 1);

        // A dialog covers the arrow, so nothing goes back behind it.
        auto* picker = view_->rootObject()->findChild<QObject*>(QStringLiteral("folderPicker"));
        QVERIFY(picker);
        QVERIFY(QMetaObject::invokeMethod(picker, "open"));
        QTRY_VERIFY(picker->property("opened").toBool());
        QTest::mouseClick(view_.get(), Qt::BackButton, {}, middle);
        QTest::mouseClick(view_.get(), Qt::BackButton, {}, QPoint(5, 5));
        QCOMPARE(closed.count(), 1);
        QVERIFY(QMetaObject::invokeMethod(picker, "reject"));
        QTRY_VERIFY(!picker->property("visible").toBool());
    }

    // Found on 2026-12-24: with the box low in the window, one of eight suggestions could be seen.
    void suggestionsStayInTheWindow()
    {
        for (int i = 1; i <= 8; ++i)
        {
            QVERIFY(QDir().mkpath(dir_.filePath(QStringLiteral("Many/folder %1").arg(i))));
        }
        QQuickItem* field = nullptr;
        QTRY_VERIFY((field = findShown(view_->rootObject(), QStringLiteral("addPath"))));
        const auto* list = field->findChild<QObject*>(QStringLiteral("pathSuggestions"));
        QVERIFY(list);
        const auto restoreSize = qScopeGuard(
            [this]
            {
                view_->resize(1000, 600);
            });
        const auto top = [&]
        {
            return field->mapToScene({}).y() + list->property("y").toDouble();
        };
        const auto fits = [&]
        {
            return top() >= 0 && top() + list->property("height").toDouble() <= view_->height();
        };
        for (const int height : {1000, qRound(field->mapToScene({}).y() + field->height()) + 30})
        {
            view_->resize(1000, height);
            QTRY_COMPARE(view_->rootObject()->height(), height);
            field->forceActiveFocus();
            QVERIFY(field->setProperty("text", dir_.filePath(QStringLiteral("Many/"))));
            QVERIFY(QMetaObject::invokeMethod(field, "completeNow"));
            QTRY_VERIFY(field->property("suggesting").toBool());
            QTRY_VERIFY(list->property("height").toDouble() > 100);
            QVERIFY(fits());
            const bool above = top() < field->mapToScene({}).y();
            QCOMPARE(above, height != 1000);
            QVERIFY(QMetaObject::invokeMethod(field, "close"));
            QTRY_VERIFY(!field->property("suggesting").toBool());
        }
        QVERIFY(field->setProperty("text", QString()));
    }

    // Found on 2026-12-24: Browse… offered such a folder, and then it was "not there".
    void aNameEndingInASpaceCanBeAdded()
    {
        const QString folder = dir_.filePath(QStringLiteral("ends with a space "));
        QVERIFY(QDir().mkpath(folder));
        QCOMPARE(library_->addFolder(QUrl::fromLocalFile(folder).toString()), QString());
        QCOMPARE(settings_->videoFolders(), QStringList{folder});
        library_->removeFolder(folder);
    }

    void removeWaitsForUndo()
    {
        const QString kept = dir_.filePath(QStringLiteral("Kept"));
        const QString gone = dir_.filePath(QStringLiteral("Gone"));
        QVERIFY(QDir().mkpath(kept));
        QVERIFY(QDir().mkpath(gone));
        QVERIFY(library_->addFolder(kept).isEmpty());
        QVERIFY(library_->addFolder(gone).isEmpty());
        QQuickItem* row = nullptr;
        QTRY_VERIFY((row = rowOf(view_->rootObject(), kept)));
        QTest::qWait(200); // laid out

        // Undone in time: nothing changes.
        click(findShown(row, QStringLiteral("removeFolder")));
        QTRY_VERIFY(row->property("waiting").toBool());
        QTest::qWait(1000);
        QQuickItem* undo = findShown(row, QStringLiteral("undoRemove"));
        QVERIFY(undo);
        click(undo);
        QVERIFY(!row->property("waiting").toBool());
        QTest::qWait(5000);
        QCOMPARE(settings_->videoFolders(), QStringList({kept, gone}));

        // Not undone: removed after 5 seconds, and not before.
        QTRY_VERIFY((row = rowOf(view_->rootObject(), gone)));
        click(findShown(row, QStringLiteral("removeFolder")));
        QTest::qWait(4000);
        QCOMPARE(settings_->videoFolders(), QStringList({kept, gone}));
        QTRY_COMPARE_WITH_TIMEOUT(settings_->videoFolders(), QStringList{kept}, 3000);

        // Leaving Settings removes what waits at once.
        QTRY_VERIFY((row = rowOf(view_->rootObject(), kept)));
        QTest::qWait(200);
        click(findShown(row, QStringLiteral("removeFolder")));
        QTRY_VERIFY(row->property("waiting").toBool());
        view_->rootObject()->setVisible(false);
        QCOMPARE(settings_->videoFolders(), QStringList());
        view_->rootObject()->setVisible(true);
        // Coming back, a path can be typed at once.
        QTRY_VERIFY(findShown(view_->rootObject(), QStringLiteral("addPath"))->hasActiveFocus());
    }

    // Found on 2026-12-24: when the 5 seconds of one folder were over, the list was rebuilt. That
    // ended the change of another folder, and one chosen in the picker was added instead.
    void removingWaitsWhileAnotherFolderIsChanged()
    {
        const QString gone = dir_.filePath(QStringLiteral("Going"));
        const QString old = dir_.filePath(QStringLiteral("Old name"));
        const QString renamed = dir_.filePath(QStringLiteral("New name"));
        for (const QString& folder : {gone, old, renamed})
        {
            QVERIFY(QDir().mkpath(folder));
        }
        QVERIFY(library_->addFolder(gone).isEmpty());
        QVERIFY(library_->addFolder(old).isEmpty());
        QTRY_VERIFY(rowOf(view_->rootObject(), old));
        QTest::qWait(200); // laid out
        click(findShown(rowOf(view_->rootObject(), gone), QStringLiteral("removeFolder")));
        QTest::qWait(100);
        click(findShown(rowOf(view_->rootObject(), old), QStringLiteral("changeFolder")));
        QQuickItem* field = nullptr;
        QTRY_VERIFY((field = findShown(view_->rootObject(), QStringLiteral("changeField"))));
        QVERIFY(field->setProperty("text", renamed));

        QTest::qWait(5500);
        QVERIFY((field = findShown(view_->rootObject(), QStringLiteral("changeField"))));
        QCOMPARE(field->property("text").toString(), renamed);
        QCOMPARE(settings_->videoFolders(), QStringList({gone, old}));

        // Once the change is made, the other folder goes.
        QTest::keyClick(view_.get(), Qt::Key_Return);
        QTRY_COMPARE(settings_->videoFolders(), QStringList{renamed});
        library_->removeFolder(renamed);
    }

    void theAddBoxSuggestsFolders()
    {
        QVERIFY(QDir().mkpath(dir_.filePath(QStringLiteral("Home Videos"))));
        QVERIFY(QDir().mkpath(dir_.filePath(QStringLiteral("Music"))));
        QQuickItem* field = nullptr;
        QTRY_VERIFY((field = findShown(view_->rootObject(), QStringLiteral("addPath"))));
        field->forceActiveFocus();
        QVERIFY(field->setProperty("text", dir_.filePath(QStringLiteral("hv"))));
        QVERIFY(QMetaObject::invokeMethod(field, "completeNow"));
        QTRY_COMPARE(field->property("suggestions").toStringList(),
                     QStringList{dir_.filePath(QStringLiteral("Home Videos/"))});
        QTest::keyClick(view_.get(), Qt::Key_Down);
        QTest::keyClick(view_.get(), Qt::Key_Return); // takes the suggestion
        QCOMPARE(field->property("text").toString(), dir_.filePath(QStringLiteral("Home Videos/")));
        QVERIFY(settings_->videoFolders().isEmpty());
        QTRY_VERIFY(!field->property("suggesting").toBool()); // nothing inside
        QTest::keyClick(view_.get(), Qt::Key_Return);         // adds it
        QTRY_COMPARE(settings_->videoFolders(),
                     QStringList{dir_.filePath(QStringLiteral("Home Videos"))});
        library_->removeFolder(dir_.filePath(QStringLiteral("Home Videos")));
    }

    void aCheckedBackupAsksBeforeReplacing()
    {
        const std::filesystem::path folder(dir_.path().toStdString());
        LibraryStore(folder / "library.db").createLabel(LabelKind::Tag, QStringLiteral("beach"));
        UserDataBackup({folder / "library.db", folder / "derived.db", folder / "thumbnails",
                        folder / "settings.ini"})
            .create(folder / "backup.db", false);
        const QVariant file(dir_.filePath(QStringLiteral("backup.db")));
        const auto copies = [this]
        {
            return QDir(dir_.path()).entryList({QStringLiteral("restore-*")}).size();
        };
        QQuickItem* view = view_->rootObject();
        auto* dialog = view->findChild<QObject*>(QStringLiteral("confirmRestore"));
        QVERIFY(dialog);
        auto* backup = view->findChild<QObject*>(QStringLiteral("backupSettings"));
        QVERIFY(backup);

        QVERIFY(QMetaObject::invokeMethod(backup, "check", Q_ARG(QVariant, file)));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QCOMPARE(copies(), 1);
        QTest::keyClick(view_.get(), Qt::Key_Escape); // as Cancel
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(copies(), 0);

        // Leaving Settings during the check: no question over another screen.
        QSignalSpy inspected(library_->backup(), &LibraryBackup::inspected);
        QVERIFY(QMetaObject::invokeMethod(backup, "check", Q_ARG(QVariant, file)));
        view->setVisible(false);
        QTRY_COMPARE(inspected.count(), 1);
        QVERIFY(!dialog->property("visible").toBool());
        QCOMPARE(copies(), 0);
        view->setVisible(true);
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
