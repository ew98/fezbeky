// SPDX-License-Identifier: MIT
#include "core/AppLock.hpp"

#include <QDir>
#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QTest>

using namespace fezbeky;

// What the user sees when the app is started while it is open.
class TestAlreadyOpen : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QQuickStyle::setStyle(QStringLiteral("Basic"));
    }

    void theMessageIsDismissed_data()
    {
        QTest::addColumn<int>("key"); // 0 for a click on OK
        QTest::newRow("OK") << 0;
        QTest::newRow("Return") << static_cast<int>(Qt::Key_Return);
        QTest::newRow("Enter") << static_cast<int>(Qt::Key_Enter);
        QTest::newRow("Space") << static_cast<int>(Qt::Key_Space);
        QTest::newRow("Escape") << static_cast<int>(Qt::Key_Escape);
    }

    void theMessageIsDismissed()
    {
        QFETCH(const int, key);
        QQmlApplicationEngine engine;
        engine.loadFromModule("Fezbeky", "AlreadyOpen");
        QCOMPARE(engine.rootObjects().size(), 1);
        auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowActive(window));
        const auto* text = window->findChild<QQuickItem*>(QStringLiteral("alreadyOpenText"));
        const auto* ok = window->findChild<QQuickItem*>(QStringLiteral("alreadyOpenOk"));
        QVERIFY(text && ok);
        QVERIFY(text->property("text").toString().endsWith(u" is already open."));
        // All of it fits.
        for (const QQuickItem* item : {text, ok})
        {
            const QRectF shown = item->mapRectToScene(item->boundingRect());
            QVERIFY(QRectF(QPointF(0, 0), window->size()).contains(shown));
        }
        if (key != 0)
        {
            QTest::keyClick(window, static_cast<Qt::Key>(key));
        }
        else
        {
            QTest::mouseClick(window, Qt::LeftButton, {},
                              ok->mapToScene(ok->boundingRect().center()).toPoint());
        }
        QTRY_VERIFY(!window->isVisible());
    }

    // It has to leave everything alone that belongs to the copy that is open.
    void aSecondCopyOnlyShowsTheMessage()
    {
        const QTemporaryDir home;
        const std::filesystem::path data =
            std::filesystem::path(home.path().toStdString()) / "data/fezbeky";
        std::filesystem::create_directories(data);
        const AppLock open(data / "app.lock");
        QVERIFY(open.isHeld());

        QProcess second;
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert(QStringLiteral("XDG_DATA_HOME"), home.filePath(QStringLiteral("data")));
        environment.insert(QStringLiteral("XDG_CONFIG_HOME"),
                           home.filePath(QStringLiteral("config")));
        environment.insert(QStringLiteral("XDG_CACHE_HOME"),
                           home.filePath(QStringLiteral("cache")));
        second.setProcessEnvironment(environment);
        second.start(QStringLiteral(FEZBEKY_PROGRAM), QStringList());
        QVERIFY(second.waitForStarted());
        QVERIFY(!second.waitForFinished(1500)); // it waits for the user
        QCOMPARE(second.readAllStandardError().trimmed(), QByteArray("Fezbeky is already open."));
        QVERIFY(!std::filesystem::exists(data / "library.db"));
        QVERIFY(std::filesystem::is_empty(data / "logs"));
        second.terminate();
        QVERIFY(second.waitForFinished());
    }
};

QTEST_MAIN(TestAlreadyOpen)
#include "TestAlreadyOpen.moc"
