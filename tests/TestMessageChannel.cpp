// SPDX-License-Identifier: MIT
#include "ipc/MessageChannel.hpp"

#include <QSignalSpy>
#include <QTest>

#include <array>

using namespace fezbeky;

class TestMessageChannel : public QObject
{
    Q_OBJECT

private slots:
    void init()
    {
        auto [a, b] = MessageChannel::createPair();
        left_ = std::make_unique<MessageChannel>(std::move(a));
        right_ = std::make_unique<MessageChannel>(std::move(b));
    }

    void keepsOrderWhenTheReaderIsSlow()
    {
        constexpr int kCount = 5000; // far more than the socket buffer holds
        QSignalSpy spy(right_.get(), &MessageChannel::received);
        for (int i = 0; i < kCount; ++i)
        {
            left_->send({{QStringLiteral("n"), i}, {QStringLiteral("pad"), QByteArray(1000, 'x')}});
        }
        QTRY_COMPARE(spy.count(), kCount);
        for (int i = 0; i < kCount; ++i)
        {
            QCOMPARE(spy[i][0].value<QCborMap>()[QStringLiteral("n")].toInteger(), i);
        }
    }

    void passesFileDescriptors()
    {
        std::array<int, 2> pipe{};
        QCOMPARE(::pipe(pipe.data()), 0);
        QSignalSpy spy(right_.get(), &MessageChannel::received);
        MessageChannel::Fds fds;
        fds.emplace_back(pipe[1]);
        left_->send({{QStringLiteral("n"), 1}}, std::move(fds));
        QTRY_COMPARE(spy.count(), 1);
        const auto received = spy[0][1].value<std::shared_ptr<MessageChannel::Fds>>();
        QCOMPARE(received->size(), size_t(1));
        QCOMPARE(::write(received->front().get(), "!", 1), 1);
        char text = 0;
        QCOMPARE(::read(pipe[0], &text, 1), 1);
        QCOMPARE(text, '!');
        ::close(pipe[0]);
    }

    void reportsThatTheOtherSideIsGone()
    {
        QSignalSpy spy(right_.get(), &MessageChannel::closed);
        left_.reset();
        QTRY_COMPARE(spy.count(), 1);
        QVERIFY(!right_->isOpen());
    }

private:
    std::unique_ptr<MessageChannel> left_;
    std::unique_ptr<MessageChannel> right_;
};

QTEST_GUILESS_MAIN(TestMessageChannel)
#include "TestMessageChannel.moc"
