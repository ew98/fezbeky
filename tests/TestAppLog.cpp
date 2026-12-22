// SPDX-License-Identifier: MIT
#include "core/AppLog.hpp"
#include "core/CrashHandler.hpp"
#include "core/SessionMark.hpp"

#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

#include <cstdio>
#include <stdexcept>

#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace fezbeky;

// What the test runs in a process of its own, because a log can't be stopped again.
class Child
{
public:
    static int run(const std::string& action, const char* file)
    {
        if (action == "join" ? !AppLog::startFromParent("joined")
                             : !AppLog::start(file, "child", 20'000))
        {
            return 3;
        }
        CrashHandler::install("child");
        if (action == "messages")
        {
            qInfo("a note");
            qWarning("a warning");
            for (int i = 0; i < 100; ++i)
            {
                qWarning("the same again");
            }
            qCritical("an error");
            std::fputs("straight to stderr\n", stderr);
            std::puts("straight to stdout");
            std::fflush(stdout);
            return ::prctl(PR_GET_DUMPABLE) == 1 ? 0 : 4;
        }
        if (action == "many" || action == "join")
        {
            for (int i = 0; i < 2000; ++i)
            {
                qInfo("%s %d %s", action.c_str(), i, QByteArray(60, 'x').constData());
            }
            return 0;
        }
        if (action == "clear")
        {
            qInfo("before");
            AppLog::clear();
            qInfo("after");
            return 0;
        }
        if (action == "deleted")
        {
            std::filesystem::remove_all(std::filesystem::path(file).parent_path());
            qInfo("still here");
            return 0;
        }
        if (action == "segv")
        {
            ::raise(SIGSEGV);
        }
        if (action == "overflow")
        {
            return static_cast<int>(recurse(1));
        }
        if (action == "exception")
        {
            throw std::runtime_error("something unexpected");
        }
        return 5;
    }

private:
    // Uses up the stack.
    static long recurse(long depth)
    {
        volatile char block[4096];
        block[depth % 4096] = static_cast<char>(depth);
        return depth < 0 ? 0 : recurse(depth + 1) + block[(depth * 7) % 4096];
    }
};

class TestAppLog : public QObject
{
    Q_OBJECT

private:
    // Runs an action and checks that nothing reached its stderr or stdout.
    int run(const QString& action)
    {
        QProcess process;
        process.start(QCoreApplication::applicationFilePath(), {action, file()});
        const bool finished = process.waitForFinished(20'000);
        leaked_ = process.readAllStandardError() + process.readAllStandardOutput();
        if (!finished)
        {
            return -1;
        }
        return process.exitStatus() == QProcess::CrashExit ? 1000 + process.exitCode()
                                                           : process.exitCode();
    }

    QString file() const
    {
        return dir_->filePath(QStringLiteral("logs/test.log"));
    }

    static QByteArray read(const QString& path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

    std::unique_ptr<QTemporaryDir> dir_;
    QByteArray leaked_;

private slots:
    void init()
    {
        dir_ = std::make_unique<QTemporaryDir>();
    }

    void everythingGoesToThePrivateFile()
    {
        QCOMPARE(run(QStringLiteral("messages")), 0);
        QCOMPARE(leaked_, QByteArray());
        const QByteArray log = read(file());
        for (const char* expected :
             {"] INFO  a note\n", "] WARN  a warning\n", "] ERROR an error\n", " child[",
              "came 99 more times\n", "straight to stderr\n", "straight to stdout\n"})
        {
            QVERIFY2(log.contains(expected), expected);
        }
        QCOMPARE(log.count("the same again"), 1);
        struct stat info
        {
        };
        QCOMPARE(::stat(qPrintable(file()), &info), 0);
        QCOMPARE(info.st_mode & 0777, 0600u);
        QCOMPARE(::stat(qPrintable(dir_->filePath(QStringLiteral("logs"))), &info), 0);
        QCOMPARE(info.st_mode & 0777, 0700u);
    }

    void sizeIsLimited()
    {
        QCOMPARE(run(QStringLiteral("many")), 0);
        const QStringList names =
            QDir(dir_->filePath(QStringLiteral("logs"))).entryList(QDir::Files);
        QCOMPARE(names,
                 (QStringList{"test.1.log", "test.2.log", "test.3.log", "test.4.log", "test.log"}));
        for (const QString& name : names)
        {
            QVERIFY(QFile(dir_->filePath(QStringLiteral("logs/") + name)).size() < 20'200);
        }
        QVERIFY(read(file()).contains("many 1999 "));
    }

    void processesShareOneLog()
    {
        // Together they fill it several times over, so each has to notice the other's new files.
        QProcess first;
        QProcess second;
        QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
        environment.insert(QStringLiteral("FEZBEKY_LOG"), file());
        second.setProcessEnvironment(environment);
        first.start(QCoreApplication::applicationFilePath(), {QStringLiteral("many"), file()});
        second.start(QCoreApplication::applicationFilePath(), {QStringLiteral("join"), file()});
        QVERIFY(first.waitForFinished(20'000) && second.waitForFinished(20'000));
        QCOMPARE(first.exitCode(), 0);
        QCOMPARE(second.exitCode(), 0);
        QByteArray all;
        const QDir folder(dir_->filePath(QStringLiteral("logs")));
        QVERIFY(folder.entryList(QDir::Files).size() <= AppLog::kFiles);
        for (const QString& name : folder.entryList(QDir::Files))
        {
            all += read(folder.filePath(name));
        }
        QVERIFY(all.contains("many 1999 ") || all.contains("join 1999 "));
        for (const QByteArray& line : all.split('\n'))
        {
            QVERIFY2(line.isEmpty() || line.endsWith(QByteArray(60, 'x')), line.constData());
        }
    }

    void withoutAParentThereIsNoLog()
    {
        QCOMPARE(run(QStringLiteral("join")), 3);
    }

    void canBeCleared()
    {
        QCOMPARE(run(QStringLiteral("many")), 0);
        QCOMPARE(run(QStringLiteral("clear")), 0);
        QCOMPARE(QDir(dir_->filePath(QStringLiteral("logs"))).entryList(QDir::Files),
                 QStringList{"test.log"});
        const QByteArray log = read(file());
        QVERIFY(log.contains("after") && !log.contains("before"));
    }

    void aDeletedFolderIsMadeAgain()
    {
        QCOMPARE(run(QStringLiteral("deleted")), 0);
        QVERIFY(read(file()).contains("still here"));
    }

    void crashesAreNoted_data()
    {
        QTest::addColumn<int>("signal");
        QTest::addColumn<QByteArray>("text");
        QTest::newRow("segv") << SIGSEGV << QByteArray("*** CRASH: child[");
        QTest::newRow("overflow") << SIGSEGV << QByteArray("*** CRASH: child[");
        QTest::newRow("exception") << SIGABRT << QByteArray("something unexpected");
    }

    void crashesAreNoted()
    {
        QFETCH(int, signal);
        QFETCH(QByteArray, text);
        const QByteArray action = QTest::currentDataTag();
        const QByteArray program = QCoreApplication::applicationFilePath().toLocal8Bit();
        const QByteArray target = file().toLocal8Bit();
        // Not with QProcess, which doesn't tell whether the system dumped the memory.
        const pid_t child = ::fork();
        if (child == 0)
        {
            ::execl(program.constData(), program.constData(), action.constData(),
                    target.constData(), nullptr);
            ::_exit(99);
        }
        int status = 0;
        QCOMPARE(::waitpid(child, &status, 0), child);
        QVERIFY(WIFSIGNALED(status));
        QCOMPARE(WTERMSIG(status), signal);
        QVERIFY(!WCOREDUMP(status));
        const QByteArray log = read(file());
        QVERIFY2(log.contains(text), log.constData());
        QVERIFY(log.contains("signal " + QByteArray::number(signal) + ","));
        QVERIFY(log.contains("TestAppLog(")); // the call stack
        QVERIFY(log.contains("*** END"));
    }

    void unfinishedSessionIsNoticed()
    {
        const std::filesystem::path mark = dir_->filePath(QStringLiteral("running")).toStdString();
        {
            const SessionMark first(mark);
            QVERIFY(!first.lastEndedBadly());
            const SessionMark afterCrash(mark);
            QVERIFY(afterCrash.lastEndedBadly());
        }
        QVERIFY(!SessionMark(mark).lastEndedBadly());
    }
};

int main(int argc, char* argv[])
{
    if (argc == 3 && std::filesystem::path(argv[2]).filename() == "test.log")
    {
        return Child::run(argv[1], argv[2]);
    }
    QCoreApplication app(argc, argv);
    TestAppLog test;
    return QTest::qExec(&test, argc, argv);
}
#include "TestAppLog.moc"
