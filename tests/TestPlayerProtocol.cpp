// SPDX-License-Identifier: MIT
#include "player/PlayerProtocol.hpp"

#include <QTest>

#include <set>
#include <vector>

using namespace fezbeky;

class TestPlayerProtocol : public QObject
{
    Q_OBJECT

private:
    // Through the same bytes as between the two processes.
    static QCborMap sent(const QCborMap& map)
    {
        return QCborValue::fromCbor(map.toCborValue().toCbor()).toMap();
    }

private slots:
    void theWindowsMessagesArriveUnchanged()
    {
        const std::vector<PlayerProtocol::ToPlayer> messages = {
            PlayerProtocol::Start{"/dev/dri/renderD128"},
            PlayerProtocol::Load{"/videos/not UTF-8 \xff.mp4", 12.345},
            PlayerProtocol::Resize{{1920, 1080}},
            PlayerProtocol::Command{{QStringLiteral("seek"), QStringLiteral("-5")}},
            PlayerProtocol::SetProperty{QStringLiteral("volume"), QStringLiteral("80")},
            PlayerProtocol::ReleaseBuffer{7, 2},
            PlayerProtocol::BufferUnusable{7, QStringLiteral("EGL error 0x3008")},
            PlayerProtocol::Ping{},
        };
        std::set<std::size_t> kinds;
        for (const PlayerProtocol::ToPlayer& message : messages)
        {
            const auto arrived =
                PlayerProtocol::decodeToPlayer(sent(PlayerProtocol::encode(message)));
            QVERIFY(arrived.has_value());
            QVERIFY2(*arrived == message, qPrintable(QString::number(message.index())));
            kinds.insert(message.index());
        }
        QCOMPARE(kinds.size(), std::variant_size_v<PlayerProtocol::ToPlayer>); // none forgotten
    }

    void thePlayersMessagesArriveUnchanged()
    {
        const std::vector<PlayerProtocol::ToWindow> messages = {
            PlayerProtocol::Hello{1},
            PlayerProtocol::Pong{},
            PlayerProtocol::RendererChosen{true, true, QStringLiteral("too slow")},
            PlayerProtocol::BufferAdded{7, 2, {320, 180}, SharedMemoryLayout{1280}},
            // A modifier uses all 64 bits.
            PlayerProtocol::BufferAdded{
                7,
                2,
                {320, 180},
                CardMemoryLayout{875708993, 0x8300000000606014, {{0, 1280}, {4096, 64}}}},
            PlayerProtocol::FrameReady{7, 2},
            PlayerProtocol::Loaded{},
            PlayerProtocol::Failed{QStringLiteral("damaged")},
            PlayerProtocol::NoPictures{QStringLiteral("no memory")},
            PlayerProtocol::PropertyChanged{QStringLiteral("time-pos"), 1.5},
        };
        std::set<std::size_t> kinds;
        for (const PlayerProtocol::ToWindow& message : messages)
        {
            const auto arrived =
                PlayerProtocol::decodeToWindow(sent(PlayerProtocol::encode(message)));
            QVERIFY(arrived.has_value());
            QVERIFY2(*arrived == message, qPrintable(QString::number(message.index())));
            kinds.insert(message.index());
        }
        QCOMPARE(kinds.size(), std::variant_size_v<PlayerProtocol::ToWindow>);
    }

    void unknownMessagesAreRecognised()
    {
        QVERIFY(!PlayerProtocol::decodeToPlayer({}));
        QVERIFY(!PlayerProtocol::decodeToPlayer({{QStringLiteral("type"), QStringLiteral("x")}}));
        // Meant for the other side.
        QVERIFY(!PlayerProtocol::decodeToWindow(PlayerProtocol::encode(PlayerProtocol::Ping{})));
        QVERIFY(!PlayerProtocol::decodeToPlayer(PlayerProtocol::encode(PlayerProtocol::Pong{})));
    }
};

QTEST_GUILESS_MAIN(TestPlayerProtocol)
#include "TestPlayerProtocol.moc"
