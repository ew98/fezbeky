// SPDX-License-Identifier: MIT
#include "library/VolumeResolver.hpp"

#include <QDBusConnection>
#include <QDBusInterface>
#include <QDBusReply>
#include <QFile>

#include <algorithm>
#include <array>
#include <string_view>
#include <sys/sysmacros.h>

namespace fezbeky
{

namespace
{

class MountText
{
public:
    // mountinfo escapes space, tab, newline and backslash as \ooo.
    static std::string unescape(std::string_view field)
    {
        std::string out;
        for (std::size_t i = 0; i < field.size(); ++i)
        {
            if (field[i] == '\\' && i + 3 < field.size())
            {
                const std::string_view digits = field.substr(i + 1, 3);
                if (digits.size() == 3 && std::all_of(digits.begin(), digits.end(),
                                                      [](char c)
                                                      {
                                                          return c >= '0' && c <= '7';
                                                      }))
                {
                    out += static_cast<char>((digits[0] - '0') * 64 + (digits[1] - '0') * 8 +
                                             (digits[2] - '0'));
                    i += 3;
                    continue;
                }
            }
            out += field[i];
        }
        return out;
    }

    static std::vector<std::string_view> split(std::string_view line)
    {
        std::vector<std::string_view> fields;
        std::size_t start = 0;
        while (start < line.size())
        {
            const std::size_t end = std::min(line.find(' ', start), line.size());
            if (end > start)
            {
                fields.push_back(line.substr(start, end - start));
            }
            start = end + 1;
        }
        return fields;
    }
};

class NetworkFilesystem
{
public:
    static bool is(const std::string& type)
    {
        static constexpr std::array<std::string_view, 9> kTypes = {
            "nfs", "nfs4", "cifs", "smb3", "smbfs", "9p", "fuse.sshfs", "fuse.rclone", "afs"};
        return std::find(kTypes.begin(), kTypes.end(), type) != kTypes.end();
    }
};

class SystemFilesystem
{
public:
    // Filesystems that never hold the user's videos, so they are not looked up.
    static bool is(const std::string& type)
    {
        static constexpr std::array<std::string_view, 19> kTypes = {
            "autofs", "binfmt_misc", "bpf",      "cgroup",    "cgroup2", "configfs", "debugfs",
            "devpts", "efivarfs",    "fusectl",  "hugetlbfs", "mqueue",  "nsfs",     "proc",
            "pstore", "securityfs",  "squashfs", "sysfs",     "tracefs"};
        return std::find(kTypes.begin(), kTypes.end(), type) != kTypes.end();
    }
};

class PathPrefix
{
public:
    // True if path is folder or inside it, comparing whole components.
    static bool contains(const std::filesystem::path& folder, const std::filesystem::path& path)
    {
        auto f = folder.begin();
        auto p = path.begin();
        for (; f != folder.end(); ++f, ++p)
        {
            if (f->empty())
            {
                continue; // trailing slash
            }
            if (p == path.end() || *f != *p)
            {
                return false;
            }
        }
        return true;
    }
};

} // namespace

std::optional<BlockIdentity::Identity> UdisksIdentity::lookup(dev_t device)
{
    QFile uevent(
        QStringLiteral("/sys/dev/block/%1:%2/uevent").arg(major(device)).arg(minor(device)));
    if (!uevent.open(QIODevice::ReadOnly))
    {
        return std::nullopt;
    }
    QByteArray name;
    for (const QByteArray& line : uevent.readAll().split('\n'))
    {
        if (line.startsWith("DEVNAME="))
        {
            name = line.mid(8);
        }
    }
    if (name.isEmpty())
    {
        return std::nullopt;
    }
    // UDisks escapes every character that is not a letter or digit as _xx.
    QString escaped;
    for (const char c : name)
    {
        const bool plain =
            (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        escaped +=
            plain ? QString(QChar(c))
                  : QStringLiteral("_%1").arg(static_cast<unsigned char>(c), 2, 16, QChar('0'));
    }
    QDBusInterface block(QStringLiteral("org.freedesktop.UDisks2"),
                         QStringLiteral("/org/freedesktop/UDisks2/block_devices/") + escaped,
                         QStringLiteral("org.freedesktop.UDisks2.Block"),
                         QDBusConnection::systemBus());
    if (!block.isValid())
    {
        return std::nullopt;
    }
    const QString uuid = block.property("IdUUID").toString();
    if (uuid.isEmpty())
    {
        return std::nullopt;
    }
    return Identity{uuid, block.property("IdLabel").toString()};
}

VolumeResolver::VolumeResolver(std::shared_ptr<BlockIdentity> identity)
    : identity_(std::move(identity))
{
    refresh();
}

void VolumeResolver::refresh()
{
    QFile file(QStringLiteral("/proc/self/mountinfo"));
    if (file.open(QIODevice::ReadOnly))
    {
        mounts_ = parse(file.readAll());
    }
    cache_.clear();
}

void VolumeResolver::setMountInfo(const QByteArray& text)
{
    mounts_ = parse(text);
    cache_.clear();
}

std::vector<VolumeResolver::Mount> VolumeResolver::parse(const QByteArray& text)
{
    std::vector<Mount> mounts;
    for (const QByteArray& line : text.split('\n'))
    {
        const auto fields = MountText::split(std::string_view(line.constData(), line.size()));
        // id parent major:minor root mountpoint options [optional...] - type source super
        const auto dash = std::find(fields.begin(), fields.end(), std::string_view("-"));
        if (fields.size() < 7 || dash == fields.end() || fields.end() - dash < 3)
        {
            continue;
        }
        Mount mount;
        const std::string_view numbers = fields[2];
        const auto colon = numbers.find(':');
        if (colon == std::string_view::npos)
        {
            continue;
        }
        mount.device = makedev(std::stoul(std::string(numbers.substr(0, colon))),
                               std::stoul(std::string(numbers.substr(colon + 1))));
        mount.root = MountText::unescape(fields[3]);
        mount.mountPoint = MountText::unescape(fields[4]);
        mount.type = MountText::unescape(*(dash + 1));
        mount.source = MountText::unescape(*(dash + 2));
        mounts.push_back(std::move(mount));
    }
    return mounts;
}

Volume VolumeResolver::volumeOf(const Mount& mount)
{
    const auto cached = std::find_if(cache_.begin(), cache_.end(),
                                     [&mount](const auto& entry)
                                     {
                                         return entry.first == mount.mountPoint;
                                     });
    if (cached != cache_.end())
    {
        return cached->second;
    }
    Volume volume = identify(mount);
    cache_.emplace_back(mount.mountPoint, volume);
    return volume;
}

Volume VolumeResolver::identify(const Mount& mount)
{
    Volume volume;
    volume.mountPoint = mount.mountPoint;
    const QString mountName = QFile::decodeName(mount.mountPoint.filename().c_str());
    if (NetworkFilesystem::is(mount.type))
    {
        volume.key =
            QStringLiteral("net:%1:%2")
                .arg(QString::fromStdString(mount.type), QFile::decodeName(mount.source.c_str()));
        volume.label = mountName;
    }
    else if (auto id = major(mount.device) != 0 && identity_ ? identity_->lookup(mount.device)
                                                             : std::nullopt)
    {
        volume.key = QStringLiteral("uuid:") + id->uuid;
        volume.label = id->label.isEmpty() ? mountName : id->label;
    }
    else
    {
        volume.key =
            QStringLiteral("dev:%1:%2")
                .arg(QString::fromStdString(mount.type), QFile::decodeName(mount.source.c_str()));
        volume.label = mountName;
    }
    // Bind mounts and btrfs subvolumes share a UUID, so the mounted part is part of the name.
    if (mount.root != "/")
    {
        volume.key += QStringLiteral("|") + QFile::decodeName(mount.root.c_str());
    }
    if (volume.label.isEmpty())
    {
        volume.label = QStringLiteral("/");
    }
    return volume;
}

std::optional<ResolvedPath> VolumeResolver::resolve(const std::filesystem::path& path)
{
    const std::filesystem::path normal = path.lexically_normal();
    const Mount* best = nullptr;
    std::size_t bestLength = 0;
    // A later mount on the same point hides earlier ones, so ties go to the last.
    for (const Mount& mount : mounts_)
    {
        const std::size_t length = mount.mountPoint.native().size();
        if (PathPrefix::contains(mount.mountPoint, normal) &&
            (best == nullptr || length >= bestLength))
        {
            best = &mount;
            bestLength = length;
        }
    }
    if (best == nullptr)
    {
        return std::nullopt;
    }
    ResolvedPath result;
    result.volume = volumeOf(*best);
    const std::filesystem::path relative = normal.lexically_relative(best->mountPoint);
    const std::string rel = relative == "." ? std::string() : relative.native();
    result.relPath = QByteArray::fromStdString(rel);
    while (result.relPath.endsWith('/'))
    {
        result.relPath.chop(1);
    }
    return result;
}

std::optional<std::filesystem::path> VolumeResolver::mountPointOf(const QString& key)
{
    for (auto mount = mounts_.rbegin(); mount != mounts_.rend(); ++mount)
    {
        if (!SystemFilesystem::is(mount->type) && volumeOf(*mount).key == key)
        {
            return mount->mountPoint;
        }
    }
    return std::nullopt;
}

} // namespace fezbeky
