// SPDX-License-Identifier: MIT
#include "core/AppSettings.hpp"
#include "core/PictureStrip.hpp"
#include "ui/PlayerController.hpp"
#include "ui/PosterProvider.hpp"
#include "ui/VideoItem.hpp"

#include <QDir>
#include <QProcess>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickView>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <limits>

using namespace fezbeky;

// The real player screen, with its play button clicked as a person would.
class TestPlayerView : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir dir_;

    static void show(QQuickView& view, PlayerController& player)
    {
        view.setResizeMode(QQuickView::SizeRootObjectToView);
        view.resize(900, 500);
        view.setInitialProperties({{QStringLiteral("controller"), QVariant::fromValue(&player)}});
        view.loadFromModule("Fezbeky", "PlayerView");
        QCOMPARE(view.status(), QQuickView::Ready);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
    }

private slots:
    void initTestCase()
    {
        QQuickStyle::setStyle(QStringLiteral("Basic"));

        // The video driver library built for this app only looks for drivers in its own folder.
        if (!qEnvironmentVariableIsSet("LIBVA_DRIVERS_PATH"))
        {
            qputenv("LIBVA_DRIVERS_PATH", "/usr/lib/x86_64-linux-gnu/dri");
        }
    }

    void windowThatCannotOpenTheCardsPictures_data()
    {
        QTest::addColumn<QString>("node");
        const QDir devices(QStringLiteral("/dev/dri"));
        const QStringList names = devices.entryList({QStringLiteral("renderD*")}, QDir::System);
        for (const QString& name : names)
        {
            QTest::newRow(qPrintable(name)) << devices.filePath(name);
        }
        if (names.isEmpty())
        {
            QTest::newRow("none") << QString();
        }
    }

    // This window is drawn without the graphics card, so it can't open pictures from there.
    void windowThatCannotOpenTheCardsPictures()
    {
        QFETCH(QString, node);
        if (node.isEmpty())
        {
            QSKIP("no graphics device");
        }
        const QString clip = dir_.filePath(QStringLiteral("red.mkv"));
        QCOMPARE(QProcess::execute(
                     QStringLiteral("ffmpeg"),
                     QStringLiteral("-y -v error -f lavfi -i color=red:size=320x180:rate=25:"
                                    "duration=20 -c:v libx264 -pix_fmt yuv420p")
                             .split(u' ')
                         << clip),
                 0);
        PlayerSupervisor player(QStringLiteral(PLAYER_PROGRAM));
        player.setRenderNode(node.toLocal8Bit());
        QSignalSpy chosen(&player, &PlayerSupervisor::rendererChosen);
        QSignalSpy failed(&player, &PlayerSupervisor::failed);
        QQuickWindow window;
        window.resize(320, 180);
        VideoItem video(window.contentItem());
        video.setSize({320, 180});
        video.setPlayer(&player);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        player.load(clip.toStdString());
        QTRY_VERIFY(!chosen.isEmpty());
        if (!chosen[0][0].toBool())
        {
            QSKIP(qPrintable(chosen[0][1].toString()));
        }
        const auto showsRed = [&window]
        {
            const QImage picture = window.grabWindow();
            const QColor middle = picture.pixelColor(picture.width() / 2, picture.height() / 2);
            return middle.red() > 200 && middle.green() < 40 && middle.blue() < 40;
        };
        QTRY_VERIFY(showsRed());
        QCOMPARE(chosen.count(), 2);
        QVERIFY(!chosen[1][0].toBool());
        QCOMPARE(failed.count(), 0);
    }

    void memoryOfTheWrongSizeIsRefused_data()
    {
        QTest::addColumn<QSize>("size");
        QTest::addColumn<qint64>("stride");
        QTest::addColumn<qint64>("bytes");
        QTest::addColumn<bool>("locked");
        QTest::addColumn<bool>("shown");
        const QSize size(320, 180);
        const qint64 stride = 320 * 4;
        const qint64 bytes = stride * 180;
        QTest::newRow("right") << size << stride << bytes << true << true;
        QTest::newRow("one byte short") << size << stride << bytes - 1 << true << false;
        QTest::newRow("empty") << size << stride << qint64{0} << true << false;
        QTest::newRow("can still shrink") << size << stride << bytes << false << false;
        QTest::newRow("negative height") << QSize(320, -180) << stride << bytes << true << false;
        QTest::newRow("rows overlap") << size << stride - 4 << bytes << true << false;
        QTest::newRow("too large to calculate")
            << size << std::numeric_limits<qint64>::max() / 4 << bytes << true << false;
    }

    // Found on 2026-12-24: the window believed the size the player gave, and crashed (SIGBUS) when
    // the memory was smaller. The player is a process of its own so that it can't do that.
    void memoryOfTheWrongSizeIsRefused()
    {
        QFETCH(const QSize, size);
        QFETCH(const qint64, stride);
        QFETCH(const qint64, bytes);
        QFETCH(const bool, locked);
        QFETCH(const bool, shown);
        PlayerSupervisor player(QStringLiteral(PLAYER_PROGRAM)); // never started
        QQuickWindow window;
        window.resize(320, 180);
        VideoItem video(window.contentItem());
        video.setSize({320, 180});
        video.setPlayer(&player);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));

        UniqueFd memory(::memfd_create("picture", MFD_CLOEXEC | MFD_ALLOW_SEALING));
        const QByteArray white(bytes, '\xff');
        QCOMPARE(::write(memory.get(), white.constData(), static_cast<size_t>(bytes)), bytes);
        if (locked)
        {
            QCOMPARE(::fcntl(memory.get(), F_ADD_SEALS, F_SEAL_SHRINK), 0);
        }
        const auto buffer = std::make_shared<VideoBuffer>();
        buffer->generation = 1;
        buffer->size = size;
        buffer->layout = SharedMemoryLayout{stride};
        buffer->fds.push_back(std::move(memory));
        window.setColor(Qt::black);
        if (!shown)
        {
            QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("^No picture:")));
        }
        emit player.bufferAdded(buffer);
        emit player.frameReady(1, 0);
        QCOMPARE(window.grabWindow().pixelColor(160, 90), QColor(shown ? Qt::white : Qt::black));
    }

    void withoutPicturesTheFileIsNotBlamed_data()
    {
        QTest::addColumn<bool>("refused");
        QTest::newRow("the player gets no memory") << false;
        QTest::newRow("the window refuses the memory") << true;
    }

    // Found on 2026-12-24: without memory for pictures the app called the file damaged, and when
    // the window refused the memory, the sound played on with a black picture and no message.
    void withoutPicturesTheFileIsNotBlamed()
    {
        QFETCH(const bool, refused);
        const QString clip = dir_.filePath(QStringLiteral("fine.mkv"));
        QCOMPARE(
            QProcess::execute(QStringLiteral("ffmpeg"),
                              QStringLiteral("-y -v error -f lavfi -i testsrc=size=160x90:rate=25:"
                                             "duration=20 -c:v libx264 -pix_fmt yuv420p")
                                      .split(u' ')
                                  << clip),
            0);
        AppSettings settings(
            std::filesystem::path(dir_.filePath(QStringLiteral("settings.ini")).toStdString()));
        if (!refused)
        {
            qputenv("FEZBEKY_MEMORY_FAILS", "1");
        }
        const auto restoreMemory = qScopeGuard(
            []
            {
                qunsetenv("FEZBEKY_MEMORY_FAILS");
            });
        PlayerController player(QStringLiteral(PLAYER_PROGRAM), &settings);
        auto* supervisor = player.property("player").value<PlayerSupervisor*>();
        QVERIFY(supervisor);
        // The window sees a buffer without its memory, but only the first time.
        QMetaObject::Connection connection;
        if (refused)
        {
            connection = connect(supervisor, &PlayerSupervisor::bufferAdded, this,
                                 [](const std::shared_ptr<VideoBuffer>& buffer)
                                 {
                                     buffer->fds.clear();
                                 });
        }
        std::shared_ptr<VideoBuffer> last;
        connect(supervisor, &PlayerSupervisor::bufferAdded, this,
                [&last](const std::shared_ptr<VideoBuffer>& buffer)
                {
                    last = buffer;
                });
        QSignalSpy failed(supervisor, &PlayerSupervisor::failed);
        QQuickView view;
        show(view, player);
        player.open(clip.toStdString(), 1, 0);
        QTRY_VERIFY_WITH_TIMEOUT(!player.problem().isEmpty(), 10000);
        QCOMPARE(failed.count(), 1);
        QCOMPARE(failed[0][0].value<PlayerSupervisor::Failure>(),
                 PlayerSupervisor::Failure::NoPictures);
        QVERIFY2(player.problem().contains(QStringLiteral("system resources")),
                 qPrintable(player.problem()));

        if (refused)
        {
            // Found on 2026-12-24: a picture of the old player that wasn't drawn yet was refused
            // only after Try again, and the new player could take that for its own.
            QVERIFY(last);
            QTest::failOnWarning(QRegularExpression(QStringLiteral("^No picture:")));
            emit supervisor->frameReady(last->generation, last->index);
        }

        // Try again plays it once there is memory.
        disconnect(connection);
        qunsetenv("FEZBEKY_MEMORY_FAILS");
        player.retry();
        QTRY_VERIFY_WITH_TIMEOUT(player.isPlaying() && player.position() > 0.2, 10000);
        QVERIFY(player.problem().isEmpty());
    }

    // Found on 2026-12-24: the first click of a double-click paused the video, and it stayed paused
    // in full screen.
    void doubleClickKeepsPlaying()
    {
        const QString clip = dir_.filePath(QStringLiteral("double.mkv"));
        QCOMPARE(
            QProcess::execute(QStringLiteral("ffmpeg"),
                              QStringLiteral("-y -v error -f lavfi -i testsrc=size=160x90:rate=25:"
                                             "duration=20 -g 25 -c:v libx264 -pix_fmt yuv420p")
                                      .split(u' ')
                                  << clip),
            0);
        AppSettings settings(
            std::filesystem::path(dir_.filePath(QStringLiteral("settings.ini")).toStdString()));
        PlayerController player(QStringLiteral(PLAYER_PROGRAM), &settings);
        QQuickView view;
        show(view, player);
        QSignalSpy fullScreen(view.rootObject(), SIGNAL(fullScreenToggled()));
        const QPoint middle(view.width() / 2, view.height() / 2);
        const auto click = [&]
        {
            // The simulated mouse has a clock of its own. Without this the click could count as the
            // second one of a double-click.
            QTest::mouseMove(&view, middle, 1000);
            QTest::mouseClick(&view, Qt::LeftButton, {}, middle, 10);
        };
        const auto doubleClick = [&]
        {
            click();
            QTest::mouseClick(&view, Qt::LeftButton, {}, middle, 60);
        };
        player.open(clip.toStdString(), 1, 0);
        QTRY_VERIFY_WITH_TIMEOUT(player.isPlaying() && player.position() > 0.2, 10000);

        doubleClick();
        QCOMPARE(fullScreen.count(), 1);
        QTest::qWait(500); // the player answers later
        QVERIFY(player.isPlaying());

        // A single click still pauses, and a double-click then leaves it paused.
        click();
        QTRY_VERIFY(!player.isPlaying());
        doubleClick();
        QCOMPARE(fullScreen.count(), 2);
        QTest::qWait(500);
        QVERIFY(!player.isPlaying());

        // At the end it plays from the start.
        player.seekPercent(100);
        player.togglePause();
        QTRY_VERIFY_WITH_TIMEOUT(player.hasEnded(), 10000);
        doubleClick();
        QCOMPARE(fullScreen.count(), 3);
        QTest::qWait(500);
        QVERIFY(player.isPlaying());
        QVERIFY(player.position() < 5);
    }

    // Found on 2026-12-24: Esc did nothing while this message was showing, and a "<b>" in the
    // file's name was taken for formatting.
    void escapeLeavesAVideoThatCannotBePlayed()
    {
        const QString name = QStringLiteral("a <b>b<i> & c.mkv");
        QFile file(dir_.filePath(name));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("not a video");
        file.close();
        AppSettings settings(
            std::filesystem::path(dir_.filePath(QStringLiteral("settings.ini")).toStdString()));
        PlayerController player(QStringLiteral(PLAYER_PROGRAM), &settings);
        QQuickView view;
        show(view, player);
        QSignalSpy closed(view.rootObject(), SIGNAL(closed()));
        auto* dialog = view.rootObject()->findChild<QObject*>(QStringLiteral("problemDialog"));
        QVERIFY(dialog);

        // Twice, because the message must come again for the next one.
        for (int time = 1; time <= 2; ++time)
        {
            player.open(file.fileName().toStdString(), 1, 0);
            QTRY_VERIFY_WITH_TIMEOUT(dialog->property("opened").toBool(), 10000);
            const auto* title = dialog->property("header").value<QQuickItem*>();
            QVERIFY(title);
            QCOMPARE(title->property("text").toString(), name);
            QCOMPARE(title->property("textFormat").toInt(), static_cast<int>(Qt::PlainText));
            const QString picture = qEnvironmentVariable("FEZBEKY_SCREENSHOT_PROBLEM");
            if (!picture.isEmpty())
            {
                QVERIFY(view.grabWindow().save(picture));
            }
            QTest::keyClick(&view, Qt::Key_Escape);
            QTRY_COMPARE(closed.count(), time);
            player.close(); // as the window does then
            QTRY_VERIFY(!dialog->property("visible").toBool());
        }
    }

    // The controls hide while a video plays, but not while someone is using them.
    void controlsHideUnlessTheyAreUsed()
    {
        const QString clip = dir_.filePath(QStringLiteral("hide.mkv"));
        QCOMPARE(
            QProcess::execute(QStringLiteral("ffmpeg"),
                              QStringLiteral("-y -v error -f lavfi -i testsrc=size=160x90:rate=25:"
                                             "duration=60 -g 25 -c:v libx264 -pix_fmt yuv420p")
                                      .split(u' ')
                                  << clip),
            0);
        AppSettings settings(
            std::filesystem::path(dir_.filePath(QStringLiteral("settings.ini")).toStdString()));
        PlayerController player(QStringLiteral(PLAYER_PROGRAM), &settings);
        QQuickView view;
        show(view, player);
        const auto* button =
            view.rootObject()->findChild<QQuickItem*>(QStringLiteral("playButton"));
        QVERIFY(button);
        const QPoint onTheVideo(view.width() / 2, 150);
        const QPoint onTheBar =
            button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint();
        // Hiding them by mistake puts the mouse over the video, which shows them again at once. So
        // it isn't enough to look at the end.
        QSignalSpy changed(view.rootObject(), SIGNAL(controlsShownChanged()));
        const auto stay = [&]
        {
            changed.clear();
            QTest::qWait(3000); // they hide after 2.5 seconds
            return changed.isEmpty() && button->isVisible();
        };
        player.open(clip.toStdString(), 1, 0);
        QTRY_VERIFY_WITH_TIMEOUT(player.isPlaying() && player.position() > 0.2, 10000);

        QTest::mouseMove(&view, onTheVideo);
        QVERIFY(button->isVisible());
        QTRY_VERIFY_WITH_TIMEOUT(!button->isVisible(), 5000);

        QTest::mouseMove(&view, onTheVideo + QPoint(20, 0));
        QTRY_VERIFY(button->isVisible());
        QTest::mouseMove(&view, onTheBar);
        QVERIFY(stay());

        // Held down, the position bar keeps them, wherever the mouse goes.
        const QPoint onThePosition(view.width() / 2, onTheBar.y() - 44);
        QTest::mousePress(&view, Qt::LeftButton, {}, onThePosition);
        QTRY_VERIFY(qAbs(player.position() - 30) < 2); // the middle of the video
        QTest::mouseMove(&view, onTheVideo);
        QVERIFY(stay());
        QTest::mouseRelease(&view, Qt::LeftButton, {}, onTheVideo);
        QTRY_VERIFY_WITH_TIMEOUT(player.isPlaying() && !button->isVisible(), 10000);

        // Paused, they stay.
        player.togglePause();
        QTRY_VERIFY(button->isVisible());
        QVERIFY(stay());
    }

    // Found on 2026-12-24: the list of keys never got the keyboard. Esc closed the video behind it
    // and left the list on the screen.
    void listOfKeysHasTheKeyboard()
    {
        const QString clip = dir_.filePath(QStringLiteral("keys.mkv"));
        QCOMPARE(
            QProcess::execute(QStringLiteral("ffmpeg"),
                              QStringLiteral("-y -v error -f lavfi -i testsrc=size=160x90:rate=25:"
                                             "duration=20 -g 25 -c:v libx264 -pix_fmt yuv420p")
                                      .split(u' ')
                                  << clip),
            0);
        AppSettings settings(
            std::filesystem::path(dir_.filePath(QStringLiteral("settings.ini")).toStdString()));
        PlayerController player(QStringLiteral(PLAYER_PROGRAM), &settings);
        QQuickView view;
        show(view, player);
        QSignalSpy closed(view.rootObject(), SIGNAL(closed()));
        const auto* help = view.rootObject()->findChild<QObject*>(QStringLiteral("shortcutHelp"));
        QVERIFY(help);
        player.open(clip.toStdString(), 1, 0);
        QTRY_VERIFY_WITH_TIMEOUT(player.isPlaying() && player.position() > 0.2, 10000);

        for (const Qt::Key closing : {Qt::Key_Escape, Qt::Key_Question})
        {
            QTest::keyClick(&view, Qt::Key_Question);
            QTRY_VERIFY(help->property("opened").toBool());
            QTest::keyClick(&view, Qt::Key_Space);
            QTest::qWait(300); // the player answers later
            QVERIFY(player.isPlaying());
            QVERIFY(help->property("opened").toBool());
            QTest::keyClick(&view, closing);
            QTRY_VERIFY(!help->property("visible").toBool());
            QCOMPARE(closed.count(), 0);
        }

        // The video has the keyboard again.
        QTest::keyClick(&view, Qt::Key_Space);
        QTRY_VERIFY(!player.isPlaying());
        QTest::keyClick(&view, Qt::Key_Escape);
        QCOMPARE(closed.count(), 1);
    }

    void mouseBackButtonIsTheBackArrow()
    {
        const QString clip = dir_.filePath(QStringLiteral("back.mkv"));
        QCOMPARE(
            QProcess::execute(QStringLiteral("ffmpeg"),
                              QStringLiteral("-y -v error -f lavfi -i testsrc=size=160x90:rate=25:"
                                             "duration=20 -g 25 -c:v libx264 -pix_fmt yuv420p")
                                      .split(u' ')
                                  << clip),
            0);
        AppSettings settings(
            std::filesystem::path(dir_.filePath(QStringLiteral("settings.ini")).toStdString()));
        PlayerController player(QStringLiteral(PLAYER_PROGRAM), &settings);
        QQuickView view;
        show(view, player);
        QSignalSpy closed(view.rootObject(), SIGNAL(closed()));
        QSignalSpy toggled(view.rootObject(), SIGNAL(fullScreenToggled()));
        const auto* help = view.rootObject()->findChild<QObject*>(QStringLiteral("shortcutHelp"));
        QVERIFY(help);
        player.open(clip.toStdString(), 1, 0);
        QTRY_VERIFY_WITH_TIMEOUT(player.isPlaying() && player.position() > 0.2, 10000);
        const QPoint onVideo(450, 200);
        const QPoint onControls(450, 485);

        // The list of keys covers the arrow, so nothing goes back behind it.
        QTest::keyClick(&view, Qt::Key_Question);
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::mouseClick(&view, Qt::BackButton, {}, onVideo);
        QCOMPARE(closed.count(), 0);
        QTest::keyClick(&view, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        QTest::mouseClick(&view, Qt::BackButton, {}, onVideo);
        QCOMPARE(closed.count(), 1);
        QTest::mouseClick(&view, Qt::BackButton, {}, onControls);
        QCOMPARE(closed.count(), 2);
        // Out of full screen at once, like the arrow, and not in two steps, like Esc.
        view.rootObject()->setProperty("fullScreen", true);
        QTest::mouseClick(&view, Qt::BackButton, {}, onVideo);
        QCOMPARE(closed.count(), 3);
        QCOMPARE(toggled.count(), 0);
        QTest::qWait(300); // the player answers later
        QVERIFY(player.isPlaying());

        // The other buttons still reach what is below.
        QTest::mouseClick(&view, Qt::LeftButton, {}, onVideo);
        QTRY_VERIFY(!player.isPlaying());
        QCOMPARE(closed.count(), 3);
    }

    void speedIsChosenFromAList()
    {
        const QString clip = dir_.filePath(QStringLiteral("speed.mkv"));
        QCOMPARE(QProcess::execute(
                     QStringLiteral("ffmpeg"),
                     QStringLiteral("-v error -f lavfi -i testsrc=size=640x360:rate=25:duration=60 "
                                    "-c:v libx264 -pix_fmt yuv420p")
                             .split(u' ')
                         << clip),
                 0);
        AppSettings settings(
            std::filesystem::path(dir_.filePath(QStringLiteral("settings.ini")).toStdString()));
        PlayerController player(QStringLiteral(PLAYER_PROGRAM), &settings);
        QQuickView view;
        show(view, player);
        player.open(clip.toStdString(), 1, 0);
        QTRY_VERIFY_WITH_TIMEOUT(player.isPlaying() && player.position() > 0.2, 10000);

        auto* button = view.rootObject()->findChild<QQuickItem*>(QStringLiteral("speedButton"));
        auto* menu = view.rootObject()->findChild<QObject*>(QStringLiteral("speedMenu"));
        QVERIFY(button && menu);
        const auto click = [&view](const QQuickItem* item)
        {
            const QPointF middle(item->width() / 2, item->height() / 2);
            QTest::mouseClick(&view, Qt::LeftButton, {}, item->mapToScene(middle).toPoint());
        };
        const auto entry = [menu](int index)
        {
            QQuickItem* item = nullptr;
            QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem*, item),
                                      Q_ARG(int, index));
            return item;
        };
        const double width = button->width();
        QCOMPARE(button->property("text").toString(), QStringLiteral("1×"));
        QCOMPARE(menu->property("count").toInt(), 9);

        click(button);
        QTRY_VERIFY(menu->property("opened").toBool());
        QTest::qWait(3000); // longer than the controls stay without the list
        QVERIFY(button->isVisible());
        const QString picture = qEnvironmentVariable("FEZBEKY_SCREENSHOT_SPEED");
        if (!picture.isEmpty())
        {
            QVERIFY(view.grabWindow().save(picture));
        }
        QVERIFY(entry(3)->property("checked").toBool());
        QCOMPARE(entry(5)->property("text").toString(), QStringLiteral("1.5×"));
        click(entry(5));
        QTRY_COMPARE(player.speed(), 1.5);
        QCOMPARE(button->property("text").toString(), QStringLiteral("1.5×"));
        QTRY_VERIFY(!menu->property("visible").toBool());

        // The keys work again, and the list follows them.
        QTest::keyClick(&view, Qt::Key_BracketRight);
        QTRY_COMPARE(player.speed(), 2.0);
        QTest::keyClick(&view, Qt::Key_BracketLeft);
        QTest::qWait(300);
        QTest::keyClick(&view, Qt::Key_BracketLeft);
        QTRY_COMPARE(player.speed(), 1.25);
        QCOMPARE(button->width(), width);
        view.rootObject()->metaObject()->invokeMethod(view.rootObject(), "poke");
        QTRY_VERIFY(button->isVisible());
        click(button);
        QTRY_VERIFY(menu->property("opened").toBool());
        for (int i = 0; i < 9; ++i)
        {
            QCOMPARE(entry(i)->property("checked").toBool(), i == 4);
        }

        // A click beside it closes it, and the video plays on.
        QTest::mouseClick(&view, Qt::LeftButton, {}, QPoint(200, 200));
        QTRY_VERIFY(!menu->property("visible").toBool());
        QTest::qWait(300);
        QVERIFY(player.isPlaying());
        QCOMPARE(player.speed(), 1.25);
    }

    void buttonReplaysAfterTheEnd()
    {
        const QString clip = dir_.filePath(QStringLiteral("clip.mkv"));
        QCOMPARE(QProcess::execute(
                     QStringLiteral("ffmpeg"),
                     QStringLiteral("-v error -f lavfi -i testsrc=size=160x90:rate=25:duration=20 "
                                    "-g 25 -c:v libx264 -pix_fmt yuv420p")
                             .split(u' ')
                         << clip),
                 0);
        AppSettings settings(
            std::filesystem::path(dir_.filePath(QStringLiteral("settings.ini")).toStdString()));
        PlayerController player(QStringLiteral(PLAYER_PROGRAM), &settings);
        QQuickView view;
        show(view, player);

        auto* button = view.rootObject()->findChild<QQuickItem*>(QStringLiteral("playButton"));
        QVERIFY(button);
        const auto action = [button]
        {
            return button->property("purpose").toString();
        };
        const auto click = [&]
        {
            const QPointF middle(button->width() / 2, button->height() / 2);
            QTest::mouseClick(&view, Qt::LeftButton, {}, button->mapToScene(middle).toPoint());
        };

        // Real pictures of four moments.
        std::vector<PictureStrip::Picture> pictures;
        for (int i = 0; i < 4; ++i)
        {
            const QString file = dir_.filePath(QStringLiteral("%1.webp").arg(i));
            QCOMPARE(QProcess::execute(QStringLiteral("ffmpeg"),
                                       {QStringLiteral("-v"), QStringLiteral("error"),
                                        QStringLiteral("-ss"), QString::number(i * 5),
                                        QStringLiteral("-i"), clip, QStringLiteral("-frames:v"),
                                        QStringLiteral("1"), file}),
                     0);
            QFile image(file);
            QVERIFY(image.open(QIODevice::ReadOnly));
            pictures.push_back(PictureStrip::Picture{i * 5000, image.readAll()});
        }
        const std::filesystem::path folder(dir_.path().toStdString());
        QFile packed(QFile::decodeName(PictureStrip::file(folder, 1).c_str()));
        QVERIFY(packed.open(QIODevice::WriteOnly));
        packed.write(PictureStrip::pack(pictures));
        packed.close();
        player.setThumbnailFolder(folder);
        view.engine()->addImageProvider(QStringLiteral("strip"),
                                        new PosterProvider(folder, PosterProvider::Kind::Strip));

        player.open(clip.toStdString(), 1, 0);
        QTRY_COMPARE_WITH_TIMEOUT(action(), QStringLiteral("Pause"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(player.duration() > 19, 10000);
        player.seekPercent(100);
        QTRY_COMPARE_WITH_TIMEOUT(action(), QStringLiteral("Replay"), 10000);
        QTRY_VERIFY(!player.isPlaying());

        // The picture strip: shown with the controls, clicked, hidden and shown again.
        auto* strip = view.rootObject()->findChild<QQuickItem*>(QStringLiteral("strip"));
        auto* stripButton =
            view.rootObject()->findChild<QQuickItem*>(QStringLiteral("stripButton"));
        QVERIFY(strip && stripButton);
        QCOMPARE(strip->property("count").toInt(), 4);
        QVERIFY(strip->isVisible());
        const QString picture = qEnvironmentVariable("FEZBEKY_SCREENSHOT");
        if (!picture.isEmpty())
        {
            QTest::qWait(500); // the pictures load in the background
            QVERIFY(view.grabWindow().save(picture));
        }

        const auto clickAt = [&](const QQuickItem* item, double x, double y)
        {
            QTest::mouseClick(&view, Qt::LeftButton, {}, item->mapToScene(QPointF(x, y)).toPoint());
        };
        clickAt(strip, 126 + 60, 30); // the second picture
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(player.position() - 5) < 0.3, 10000);
        QCOMPARE(player.stripIndex(), 1);
        clickAt(stripButton, 5, 5);
        QVERIFY(!strip->isVisible());
        QTest::keyClick(&view, Qt::Key_P);
        QVERIFY(strip->isVisible());
        QTest::keyClick(&view, Qt::Key_PageDown);
        QTRY_VERIFY_WITH_TIMEOUT(qAbs(player.position() - 10) < 0.3, 10000);
        player.seekPercent(100);
        player.togglePause();
        QTRY_COMPARE_WITH_TIMEOUT(action(), QStringLiteral("Replay"), 10000);

        click();
        QTRY_COMPARE_WITH_TIMEOUT(action(), QStringLiteral("Pause"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(player.position() > 0.2 && player.position() < 5, 10000);
        click();
        QTRY_COMPARE_WITH_TIMEOUT(action(), QStringLiteral("Play"), 10000);
    }
};

QTEST_MAIN(TestPlayerView)
#include "TestPlayerView.moc"
