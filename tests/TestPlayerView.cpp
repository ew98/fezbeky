// SPDX-License-Identifier: MIT
#include "ui/AppSettings.h"
#include "ui/PlayerController.h"
#include "ui/VideoItem.h"

#include <QProcess>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickView>
#include <QTemporaryDir>
#include <QTest>

using namespace fezbeky;

// The real player screen, with its play button clicked as a person would.
class TestPlayerView : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir dir_;

    static QUrl qml(const char* name)
    {
        return QUrl::fromLocalFile(QStringLiteral(QML_FOLDER "/") + QLatin1String(name));
    }

private slots:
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
        QQuickStyle::setStyle(QStringLiteral("Basic"));
        qmlRegisterSingletonType(qml("Theme.qml"), "Fezbeky", 1, 0, "Theme");
        qmlRegisterType<VideoItem>("Fezbeky", 1, 0, "VideoItem");
        qmlRegisterUncreatableType<PlayerController>("Fezbeky", 1, 0, "PlayerController", {});

        AppSettings settings(
            std::filesystem::path(dir_.filePath(QStringLiteral("settings.ini")).toStdString()));
        PlayerController player(QStringLiteral(PLAYER_PROGRAM), &settings);
        QQuickView view;
        view.setResizeMode(QQuickView::SizeRootObjectToView);
        view.resize(900, 500);
        view.setInitialProperties({{QStringLiteral("controller"), QVariant::fromValue(&player)}});
        view.setSource(qml("PlayerView.qml"));
        QCOMPARE(view.status(), QQuickView::Ready);
        view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));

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

        player.open(clip.toStdString(), 1, 0);
        QTRY_COMPARE_WITH_TIMEOUT(action(), QStringLiteral("Pause"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(player.duration() > 19, 10000);
        player.seekPercent(100);
        QTRY_COMPARE_WITH_TIMEOUT(action(), QStringLiteral("Replay"), 10000);
        QTRY_VERIFY(!player.isPlaying());
        const QString picture = qEnvironmentVariable("FEZBEKY_SCREENSHOT");
        if (!picture.isEmpty())
        {
            QVERIFY(view.grabWindow().save(picture));
        }

        click();
        QTRY_COMPARE_WITH_TIMEOUT(action(), QStringLiteral("Pause"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(player.position() > 0.2 && player.position() < 5, 10000);
        click();
        QTRY_COMPARE_WITH_TIMEOUT(action(), QStringLiteral("Play"), 10000);
    }
};

QTEST_MAIN(TestPlayerView)
#include "TestPlayerView.moc"
