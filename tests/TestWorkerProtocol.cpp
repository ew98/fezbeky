// SPDX-License-Identifier: MIT
#include "index/WorkerProtocol.hpp"

#include <QTest>

#include <set>

using namespace fezbeky;

class TestWorkerProtocol : public QObject
{
    Q_OBJECT

private:
    // Through the same bytes as between the two processes.
    static QCborMap sent(const QCborMap& map)
    {
        return QCborValue::fromCbor(map.toCborValue().toCbor()).toMap();
    }

    // Every number is different, so that one read in place of another is noticed. The largest needs
    // all 63 bits.
    static constexpr std::int64_t kLarge = 0x7ffffffffffffff0;

private slots:
    void theAppsMessagesArriveUnchanged()
    {
        const std::vector<WorkerProtocol::ToWorker> messages = {
            WorkerProtocol::Configure{"/data/library.db", "/data/derived.db", "/data/thumbs", true},
            WorkerProtocol::Scan{kLarge, 2, "/media/usb", "/media/usb/not UTF-8 \xff"},
            WorkerProtocol::Index{{{1, "/"}, {kLarge, "/media/not UTF-8 \xff"}}},
            WorkerProtocol::Pause{true},
            WorkerProtocol::Watch{{"/videos", "/media/usb/not UTF-8 \xff"}},
            WorkerProtocol::Look{3, "/videos/a.mp4", {0, 1500, kLarge}},
            WorkerProtocol::Ping{},
        };
        std::set<std::size_t> kinds;
        for (const WorkerProtocol::ToWorker& message : messages)
        {
            const auto arrived =
                WorkerProtocol::decodeToWorker(sent(WorkerProtocol::encode(message)));
            QVERIFY(arrived.has_value());
            QVERIFY2(*arrived == message, qPrintable(QString::number(message.index())));
            kinds.insert(message.index());
        }
        QCOMPARE(kinds.size(), std::variant_size_v<WorkerProtocol::ToWorker>); // none forgotten
    }

    void theWorkersMessagesArriveUnchanged()
    {
        const std::vector<WorkerProtocol::ToApp> messages = {
            WorkerProtocol::Hello{},
            WorkerProtocol::Pong{},
            WorkerProtocol::Found{
                1, 2, {{"Videos/\xff.mp4", kLarge, 4, "hash", false}, {"b.mp4", 5, 6, "", true}}},
            WorkerProtocol::Scanned{1, 2, "Videos", {"/a", "/b"}, 300, true, false, 4},
            WorkerProtocol::Scanned{1, 2, "", {}, 0, false, true, 0},
            WorkerProtocol::Changed{{"/videos/a", "/videos/b"}},
            WorkerProtocol::Indexing{1, "/videos/a.mp4"},
            WorkerProtocol::Indexed{1, "/videos/a.mp4", false, QStringLiteral("damaged")},
            WorkerProtocol::Stripping{1, "/videos/a.mp4", 2},
            WorkerProtocol::Stripped{1, "/videos/a.mp4", true, QString()},
            WorkerProtocol::IndexIdle{1, 2, 3},
            WorkerProtocol::Looked{1, {"picture", "", "another"}},
        };
        std::set<std::size_t> kinds;
        for (const WorkerProtocol::ToApp& message : messages)
        {
            const auto arrived = WorkerProtocol::decodeToApp(sent(WorkerProtocol::encode(message)));
            QVERIFY(arrived.has_value());
            QVERIFY2(*arrived == message, qPrintable(QString::number(message.index())));
            kinds.insert(message.index());
        }
        QCOMPARE(kinds.size(), std::variant_size_v<WorkerProtocol::ToApp>);
    }

    void unknownMessagesAreRecognised()
    {
        QVERIFY(!WorkerProtocol::decodeToWorker({}));
        QVERIFY(!WorkerProtocol::decodeToWorker({{QStringLiteral("type"), QStringLiteral("x")}}));
        // Meant for the other side.
        QVERIFY(!WorkerProtocol::decodeToApp(WorkerProtocol::encode(WorkerProtocol::Ping{})));
        QVERIFY(!WorkerProtocol::decodeToWorker(WorkerProtocol::encode(WorkerProtocol::Pong{})));
    }
};

QTEST_GUILESS_MAIN(TestWorkerProtocol)
#include "TestWorkerProtocol.moc"
