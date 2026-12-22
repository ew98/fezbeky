// SPDX-License-Identifier: MIT
#include "library/VolumeResolver.hpp"

#include <QTest>

#include <sys/sysmacros.h>

using namespace fezbeky;

class FakeIdentity : public BlockIdentity
{
public:
    std::optional<Identity> lookup(dev_t device) override
    {
        if (major(device) == 8 && minor(device) == 1)
        {
            return Identity{QStringLiteral("1111-AAAA"), QStringLiteral("Holiday")};
        }
        if (major(device) == 259)
        {
            return Identity{QStringLiteral("root-uuid"), QString()};
        }
        return std::nullopt;
    }
};

class TestVolumeResolver : public QObject
{
    Q_OBJECT

private:
    static QByteArray mounts(const char* usbPlace)
    {
        return QByteArray("22 1 259:2 / / rw,relatime shared:1 - ext4 /dev/nvme0n1p2 rw\n"
                          "23 22 0:21 / /proc rw - proc proc rw\n"
                          "30 22 259:2 /srv/films /films rw - ext4 /dev/nvme0n1p2 rw\n"
                          "40 22 0:50 / /mnt/nas rw - nfs4 server:/export/video rw\n"
                          "41 22 0:51 / /tmp rw - tmpfs tmpfs rw\n") +
               "50 22 8:1 / " + usbPlace + " rw,nosuid shared:5 - exfat /dev/sdb1 rw\n";
    }

    VolumeResolver resolver_{std::make_shared<FakeIdentity>()};

private slots:
    void init()
    {
        resolver_.setMountInfo(mounts("/media/ed/Holiday\\040Pics"));
    }

    void usbDriveIsNamedByUuid()
    {
        const auto path = resolver_.resolve("/media/ed/Holiday Pics/2024/beach.mp4");
        QVERIFY(path);
        QCOMPARE(path->volume.key, QStringLiteral("uuid:1111-AAAA"));
        QCOMPARE(path->volume.label, QStringLiteral("Holiday"));
        QCOMPARE(path->relPath, QByteArray("2024/beach.mp4"));
    }

    void sameDriveMountedElsewhereIsFound()
    {
        resolver_.setMountInfo(mounts("/run/media/ed/HOLIDAY"));
        QCOMPARE(resolver_.mountPointOf(QStringLiteral("uuid:1111-AAAA")),
                 std::filesystem::path("/run/media/ed/HOLIDAY"));
    }

    void unpluggedDriveHasNoMountPoint()
    {
        resolver_.setMountInfo(mounts("/media/ed/Other").replace("8:1", "8:9"));
        QVERIFY(!resolver_.mountPointOf(QStringLiteral("uuid:1111-AAAA")));
    }

    void bindMountIncludesItsRoot()
    {
        const auto path = resolver_.resolve("/films/a.mkv");
        QCOMPARE(path->volume.key, QStringLiteral("uuid:root-uuid|/srv/films"));
        QCOMPARE(path->relPath, QByteArray("a.mkv"));
    }

    void networkShareIsNamedByServer()
    {
        QCOMPARE(resolver_.resolve("/mnt/nas/x")->volume.key,
                 QStringLiteral("net:nfs4:server:/export/video"));
    }

    void folderAtMountPointHasEmptyRelativePath()
    {
        QCOMPARE(resolver_.resolve("/mnt/nas/")->relPath, QByteArray());
    }

    void prefixMustMatchWholeNames()
    {
        // /mnt/nasty is on the root filesystem, not the NAS.
        QCOMPARE(resolver_.resolve("/mnt/nasty/x")->volume.key, QStringLiteral("uuid:root-uuid"));
    }

    void unknownDeviceFallsBackToSource()
    {
        QCOMPARE(resolver_.resolve("/tmp/v.mp4")->volume.key, QStringLiteral("dev:tmpfs:tmpfs"));
    }
};

QTEST_GUILESS_MAIN(TestVolumeResolver)
#include "TestVolumeResolver.moc"
