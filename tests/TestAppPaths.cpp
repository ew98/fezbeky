// SPDX-License-Identifier: MIT
#include "core/AppPaths.hpp"

#include <QTemporaryDir>
#include <QTest>

using namespace fezbeky;

class TestAppPaths : public QObject
{
    Q_OBJECT

private slots:
    void followsXdgFolders()
    {
        QTemporaryDir home;
        const std::filesystem::path root = home.path().toStdString();
        qputenv("XDG_DATA_HOME", home.filePath(QStringLiteral("data")).toUtf8());
        qputenv("XDG_CONFIG_HOME", home.filePath(QStringLiteral("config")).toUtf8());
        qputenv("XDG_CACHE_HOME", home.filePath(QStringLiteral("cache")).toUtf8());
        QCOMPARE(AppPaths::dataDir(), root / "data" / "fezbeky");
        QCOMPARE(AppPaths::configDir(), root / "config" / "fezbeky");
        AppPaths::createAll();
        QVERIFY(std::filesystem::is_directory(root / "data" / "fezbeky" / "thumbnails"));
    }
};

QTEST_GUILESS_MAIN(TestAppPaths)
#include "TestAppPaths.moc"
