// SPDX-License-Identifier: MIT
#include "TreeSnapshot.hpp"
#include "library/FileIdentifier.hpp"
#include "library/FolderScanner.hpp"
#include "library/SourceFile.hpp"

#include <QTemporaryDir>
#include <QTest>

#include <chrono>
#include <ctime>
#include <fcntl.h>
#include <fstream>
#include <sys/stat.h>
#include <unistd.h>

using namespace fezbeky;

class TestFolderScanner : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir dir_;
    std::filesystem::path root_;

    void write(const std::filesystem::path& rel, std::size_t size, char fill = 'x')
    {
        std::filesystem::create_directories((root_ / rel).parent_path());
        std::ofstream(root_ / rel, std::ios::binary) << std::string(size, fill);
        // Old enough to count as settled, and last read before its last change, so that any
        // ordinary read would move its access time even under relatime.
        const timespec now = {std::time(nullptr), 0};
        const timespec times[2] = {{now.tv_sec - 600, 0}, {now.tv_sec - 300, 0}};
        ::utimensat(AT_FDCWD, (root_ / rel).c_str(), times, 0);
    }

    static std::int64_t now()
    {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(
                   std::chrono::system_clock::now().time_since_epoch())
            .count();
    }

    QStringList scanNames(FolderScanner::Result* result = nullptr)
    {
        QStringList names;
        const auto outcome = FolderScanner::scan(
            root_, now(),
            [&](const FolderScanner::Found& found)
            {
                names.append(QString::fromStdString(found.path.lexically_relative(root_).native() +
                                                    (found.settling ? " (settling)" : "")));
            });
        if (result != nullptr)
        {
            *result = outcome;
        }
        names.sort();
        return names;
    }

private slots:
    void initTestCase()
    {
        root_ = dir_.path().toStdString();
        write("a.mp4", 10);
        write("Show/S01/ep1.MKV", 10);
        write("notes.txt", 10);
        write(".hidden/x.mp4", 10);
        write(".trash.mp4", 10);
        write("noext", 10);
        std::filesystem::create_directory_symlink(root_ / "Show", root_ / "loop");
        std::filesystem::create_symlink(root_ / "a.mp4", root_ / "link.mp4");
    }

    void findsVideosByExtension()
    {
        QCOMPARE(scanNames(), (QStringList{"Show/S01/ep1.MKV", "a.mp4", "link.mp4"}));
    }

    void reportsFreshFilesAsSettling()
    {
        std::ofstream(root_ / "copying.mp4") << "partial";
        QVERIFY(scanNames().contains(QStringLiteral("copying.mp4 (settling)")));
        std::filesystem::remove(root_ / "copying.mp4");
    }

    void skipsUnreadableFoldersAndSaysSo()
    {
        if (::geteuid() == 0)
        {
            QSKIP("root can read any folder");
        }
        write("Locked/secret.mp4", 10);
        std::filesystem::permissions(root_ / "Locked", std::filesystem::perms::none);
        FolderScanner::Result result;
        const QStringList names = scanNames(&result);
        std::filesystem::permissions(root_ / "Locked", std::filesystem::perms::owner_all);
        QVERIFY(!names.contains(QStringLiteral("Locked/secret.mp4")));
        QCOMPARE(result.unreadable.size(), 1u);
        QCOMPARE(result.unreadable.front(), root_ / "Locked");
        std::filesystem::remove_all(root_ / "Locked");
    }

    void missingRootIsReported()
    {
        FolderScanner::Result result = FolderScanner::scan(root_ / "nope", now(),
                                                           [](const FolderScanner::Found&)
                                                           {
                                                           });
        QVERIFY(result.rootMissing);
    }

    void identityIgnoresNameButNotContent()
    {
        write("one.mp4", 5 * 1024 * 1024, 'a');
        write("two.mp4", 5 * 1024 * 1024, 'a');
        write("three.mp4", 5 * 1024 * 1024, 'b');
        auto hashOf = [this](const char* name)
        {
            const UniqueFd fd = SourceFile::openForReading(root_ / name);
            return FileIdentifier::hash(fd.get(), 5 * 1024 * 1024);
        };
        QCOMPARE(hashOf("one.mp4"), hashOf("two.mp4"));
        QVERIFY(hashOf("one.mp4") != hashOf("three.mp4"));
        QCOMPARE(hashOf("one.mp4").size(), 32);
        for (const char* name : {"one.mp4", "two.mp4", "three.mp4"})
        {
            std::filesystem::remove(root_ / name);
        }
    }

    void refusesToOpenFoldersAndFifos()
    {
        QVERIFY(!SourceFile::openForReading(root_ / "Show").isValid());
        ::mkfifo((root_ / "pipe.mp4").c_str(), 0600);
        QVERIFY(!SourceFile::openForReading(root_ / "pipe.mp4").isValid()); // and did not block
        std::filesystem::remove(root_ / "pipe.mp4");
    }

    void scanningAndHashingChangeNothing()
    {
        // Access times only move when a file is read after its last change.
        write("watch.mp4", 2 * 1024 * 1024);
        const QStringList before = TreeSnapshot::take(root_);
        scanNames();
        const UniqueFd fd = SourceFile::openForReading(root_ / "watch.mp4");
        FileIdentifier::hash(fd.get(), 2 * 1024 * 1024);
        QCOMPARE(TreeSnapshot::take(root_), before);
    }
};

QTEST_GUILESS_MAIN(TestFolderScanner)
#include "TestFolderScanner.moc"
