// SPDX-License-Identifier: MIT
#include "core/NetworkGuard.hpp"

#include <QLocalServer>
#include <QLocalSocket>
#include <QTemporaryDir>
#include <QTest>

#include <cerrno>
#include <linux/io_uring.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace fezbeky;

class TestNetworkGuard : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QVERIFY(NetworkGuard::install());
    }

    void refusesNetworkSockets_data()
    {
        QTest::addColumn<int>("family");
        QTest::addColumn<int>("type");
        QTest::newRow("tcp4") << AF_INET << int(SOCK_STREAM);
        QTest::newRow("udp4") << AF_INET << int(SOCK_DGRAM);
        QTest::newRow("tcp6") << AF_INET6 << int(SOCK_STREAM);
        QTest::newRow("udp6") << AF_INET6 << int(SOCK_DGRAM);
        QTest::newRow("bluetooth") << AF_BLUETOOTH << int(SOCK_STREAM);
    }

    void refusesNetworkSockets()
    {
        QFETCH(int, family);
        QFETCH(int, type);
        errno = 0;
        QCOMPARE(::socket(family, type, 0), -1);
        QCOMPARE(errno, EACCES);
    }

    void refusesIoUring()
    {
        io_uring_params params{};
        errno = 0;
        QCOMPARE(::syscall(SYS_io_uring_setup, 4, &params), -1L);
        QCOMPARE(errno, EACCES);
    }

    void allowsLocalSockets()
    {
        QTemporaryDir dir;
        QLocalServer server;
        QVERIFY(server.listen(dir.filePath(QStringLiteral("s"))));
        QLocalSocket client;
        client.connectToServer(server.fullServerName());
        QVERIFY(client.waitForConnected(1000));
    }

    void appliesToChildProcesses()
    {
        const pid_t child = ::fork();
        if (child == 0)
        {
            ::_exit(::socket(AF_INET, SOCK_STREAM, 0) == -1 && errno == EACCES ? 0 : 1);
        }
        int status = -1;
        QCOMPARE(::waitpid(child, &status, 0), child);
        QCOMPARE(status, 0);
    }
};

QTEST_GUILESS_MAIN(TestNetworkGuard)
#include "TestNetworkGuard.moc"
