// SPDX-License-Identifier: MIT
#include "core/QuitSignals.hpp"

#include <QSignalSpy>
#include <QTest>

#include <csignal>

using namespace fezbeky;

class TestQuitSignals : public QObject
{
    Q_OBJECT

private slots:
    void turnsSignalsIntoQuitRequests_data()
    {
        QTest::addColumn<int>("number");
        QTest::newRow("Ctrl+C") << SIGINT;
        QTest::newRow("terminate") << SIGTERM;
        QTest::newRow("hang up") << SIGHUP;
    }

    void turnsSignalsIntoQuitRequests()
    {
        QFETCH(int, number);
        QuitSignals signals_;
        QSignalSpy spy(&signals_, &QuitSignals::quitRequested);
        QCOMPARE(::raise(number), 0); // would end the test if it were not handled
        QTRY_COMPARE(spy.count(), 1);
        QCOMPARE(spy[0][0].toInt(), number);
    }
};

QTEST_GUILESS_MAIN(TestQuitSignals)
#include "TestQuitSignals.moc"
