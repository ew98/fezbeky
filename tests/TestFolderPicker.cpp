// SPDX-License-Identifier: MIT
#include "ui/PathCompleter.hpp"

#include <QDir>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickView>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

// The folder picker in Settings, used with the mouse and keyboard.
class TestFolderPicker : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir dir_;
    std::unique_ptr<QQuickView> view_;
    QObject* picker_ = nullptr;

    QUrl folder(const QString& path) const
    {
        return QUrl::fromLocalFile(dir_.filePath(path));
    }

    static QQuickItem* find(QQuickItem* item, const QString& name, const QString& text = {})
    {
        if (item->objectName() == name && item->isVisible() &&
            (text.isEmpty() || item->property("fileName").toString() == text))
        {
            return item;
        }
        for (QQuickItem* child : item->childItems())
        {
            if (QQuickItem* found = find(child, name, text))
            {
                return found;
            }
        }
        return nullptr;
    }

    QQuickItem* entry(const QString& name) const
    {
        return find(view_->contentItem(), QStringLiteral("pickerEntry"), name);
    }

    static QPoint centre(const QQuickItem* item)
    {
        return item->mapToScene(QPointF(item->width() / 2, item->height() / 2)).toPoint();
    }

    void click(const QString& button)
    {
        QQuickItem* item = find(view_->contentItem(), button);
        QVERIFY(item);
        QVERIFY(item->isEnabled());
        QTest::mouseClick(view_.get(), Qt::LeftButton, {}, centre(item));
    }

    void enter(const QString& name)
    {
        QTRY_VERIFY(entry(name));
        QTest::mouseDClick(view_.get(), Qt::LeftButton, {}, centre(entry(name)));
    }

    QUrl shown() const
    {
        return picker_->property("folder").toUrl();
    }

private slots:
    void initTestCase()
    {
        QQuickStyle::setStyle(QStringLiteral("Basic"));
        const QString qml = QStringLiteral(QML_FOLDER "/");
        qmlRegisterSingletonType(QUrl::fromLocalFile(qml + u"Theme.qml"), "Fezbeky", 1, 0, "Theme");
        qmlRegisterType(QUrl::fromLocalFile(qml + u"FolderPicker.qml"), "Fezbeky", 1, 0,
                        "FolderPicker");
        qmlRegisterType(QUrl::fromLocalFile(qml + u"PathField.qml"), "Fezbeky", 1, 0, "PathField");
        qmlRegisterType<fezbeky::PathCompleter>("Fezbeky", 1, 0, "PathCompleter");
        QVERIFY(QDir(dir_.path()).mkpath(QStringLiteral("Films/Alps 100% #1/Inside")));
        QVERIFY(QDir(dir_.path()).mkpath(QStringLiteral("Films/Beach")));
        QFile main(dir_.filePath(QStringLiteral("Main.qml")));
        QVERIFY(main.open(QIODevice::WriteOnly));
        main.write(
            "import QtQuick\nimport Fezbeky\nItem { FolderPicker { objectName: \"picker\" } }\n");
    }

    void init()
    {
        view_ = std::make_unique<QQuickView>();
        view_->setResizeMode(QQuickView::SizeRootObjectToView);
        view_->resize(1000, 700);
        view_->setSource(QUrl::fromLocalFile(dir_.filePath(QStringLiteral("Main.qml"))));
        QCOMPARE(view_->status(), QQuickView::Ready);
        view_->show();
        QVERIFY(QTest::qWaitForWindowExposed(view_.get()));
        picker_ = view_->rootObject()->findChild<QObject*>(QStringLiteral("picker"));
        QVERIFY(picker_);
        picker_->setProperty("folder", folder(QStringLiteral("Films")));
        QVERIFY(QMetaObject::invokeMethod(picker_, "open"));
        QTRY_VERIFY(picker_->property("opened").toBool());
        QTRY_VERIFY(entry(QStringLiteral("Beach")));
    }

    void cleanup()
    {
        view_.reset();
    }

    void addsTheFolderItIsIn_data()
    {
        QTest::addColumn<QString>("name");
        QTest::newRow("no folders inside") << QStringLiteral("Beach");
        QTest::newRow("folders inside, odd name") << QStringLiteral("Alps 100% #1");
    }

    void addsTheFolderItIsIn()
    {
        QFETCH(QString, name);
        QSignalSpy chosen(picker_, SIGNAL(chosen(QUrl)));
        enter(name);
        QTRY_COMPARE(shown(), folder(QStringLiteral("Films/") + name));
        QCOMPARE(
            find(view_->contentItem(), QStringLiteral("pickerAdd"))->property("text").toString(),
            QStringLiteral("Add “%1”").arg(name));
        click(QStringLiteral("pickerAdd"));
        QCOMPARE(chosen.count(), 1);
        QCOMPARE(chosen[0][0].toUrl().toLocalFile(),
                 dir_.filePath(QStringLiteral("Films/") + name));
    }

    // Found on 2026-12-24: the button left out the "&" of a folder's name.
    void theButtonShowsTheNameAsWritten()
    {
        QVERIFY(QDir(dir_.path()).mkpath(QStringLiteral("Films/Me & You")));
        QTRY_VERIFY(entry(QStringLiteral("Me & You")));
        QTest::mouseClick(view_.get(), Qt::LeftButton, {},
                          centre(entry(QStringLiteral("Me & You"))));
        // Qt shows "&&" as "&" on a button, and leaves out a single one.
        QCOMPARE(
            find(view_->contentItem(), QStringLiteral("pickerAdd"))->property("text").toString(),
            QStringLiteral("Add “Me && You”"));
    }

    void addsTheFolderClicked()
    {
        QSignalSpy chosen(picker_, SIGNAL(chosen(QUrl)));
        QTest::mouseClick(view_.get(), Qt::LeftButton, {}, centre(entry(QStringLiteral("Beach"))));
        QCOMPARE(shown(), folder(QStringLiteral("Films")));
        click(QStringLiteral("pickerAdd"));
        QCOMPARE(chosen.count(), 1);
        QCOMPARE(chosen[0][0].toUrl(), folder(QStringLiteral("Films/Beach")));
    }

    void goesToATypedPathWithSuggestions()
    {
        QQuickItem* path = find(view_->contentItem(), QStringLiteral("pickerPath"));
        QVERIFY(path);
        QCOMPARE(path->property("text").toString(), dir_.filePath(QStringLiteral("Films/")));
        // "/" in the list starts typing a path, as in the Files app.
        QTest::keyClick(view_.get(), Qt::Key_Slash, {}, 0);
        QTRY_VERIFY(path->hasActiveFocus());
        QVERIFY(path->setProperty("text", dir_.filePath(QStringLiteral("Films/alp"))));
        QVERIFY(QMetaObject::invokeMethod(path, "completeNow"));
        QTRY_COMPARE(path->property("suggestions").toStringList(),
                     QStringList{dir_.filePath(QStringLiteral("Films/Alps 100% #1/"))});
        QTRY_VERIFY(path->property("suggesting").toBool());
        QTest::keyClick(view_.get(), Qt::Key_Tab);
        QCOMPARE(path->property("text").toString(),
                 dir_.filePath(QStringLiteral("Films/Alps 100% #1/")));
        // What is inside follows.
        QTRY_COMPARE(path->property("suggestions").toStringList(),
                     QStringList{dir_.filePath(QStringLiteral("Films/Alps 100% #1/Inside/"))});
        QTest::keyClick(view_.get(), Qt::Key_Escape); // closes the list, not the picker
        QTRY_VERIFY(!path->property("suggesting").toBool());
        QVERIFY(picker_->property("opened").toBool());
        QTest::keyClick(view_.get(), Qt::Key_Return);
        QTRY_COMPARE(shown(), folder(QStringLiteral("Films/Alps 100% #1")));

        // A path that isn't a folder is explained, and the picker stays where it was.
        QVERIFY(path->setProperty("text", dir_.filePath(QStringLiteral("Nowhere"))));
        QTest::keyClick(view_.get(), Qt::Key_Return);
        QCOMPARE(shown(), folder(QStringLiteral("Films/Alps 100% #1")));
    }

    void goesUpAndUsesTheKeyboard()
    {
        click(QStringLiteral("pickerUp"));
        QTRY_COMPARE(shown(), QUrl::fromLocalFile(dir_.path()));
        QTRY_VERIFY(entry(QStringLiteral("Films")));
        QTest::keyClick(view_.get(), Qt::Key_Down);
        QTest::keyClick(view_.get(), Qt::Key_Return);
        QTRY_COMPARE(shown(), folder(QStringLiteral("Films")));
        QTest::keyClick(view_.get(), Qt::Key_Backspace);
        QTRY_COMPARE(shown(), QUrl::fromLocalFile(dir_.path()));
    }
};

QTEST_MAIN(TestFolderPicker)
#include "TestFolderPicker.moc"
