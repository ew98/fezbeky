// SPDX-License-Identifier: MIT
#include "ui/Duration.hpp"

#include <QTest>

using namespace fezbeky;

class TestDuration : public QObject
{
    Q_OBJECT

private slots:
    void timesAreWrittenLikeOnAPlayer_data()
    {
        QTest::addColumn<double>("seconds");
        QTest::addColumn<QString>("written");
        QTest::newRow("before the start") << -3.0 << QStringLiteral("0:00");
        QTest::newRow("the start") << 0.0 << QStringLiteral("0:00");
        QTest::newRow("not rounded up") << 59.99 << QStringLiteral("0:59");
        QTest::newRow("a minute") << 60.0 << QStringLiteral("1:00");
        QTest::newRow("minutes") << 245.0 << QStringLiteral("4:05");
        QTest::newRow("just under an hour") << 3599.0 << QStringLiteral("59:59");
        QTest::newRow("an hour") << 3600.0 << QStringLiteral("1:00:00");
        QTest::newRow("hours") << 3723.0 << QStringLiteral("1:02:03");
    }

    void timesAreWrittenLikeOnAPlayer()
    {
        QFETCH(const double, seconds);
        QFETCH(const QString, written);
        QCOMPARE(Duration::position(seconds), written);
    }

    void anUnknownLengthIsEmpty()
    {
        QCOMPARE(Duration::text(0), QString());
        QCOMPARE(Duration::text(-1), QString());
        QCOMPARE(Duration::text(245'999), QStringLiteral("4:05"));
        QCOMPARE(Duration::text(3'723'000), QStringLiteral("1:02:03"));
    }
};

QTEST_GUILESS_MAIN(TestDuration)
#include "TestDuration.moc"
