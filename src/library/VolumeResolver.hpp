// SPDX-License-Identifier: MIT
#pragma once

#include <QByteArray>
#include <QString>

#include <filesystem>
#include <memory>
#include <optional>
#include <sys/types.h>
#include <utility>
#include <vector>

namespace fezbeky
{

// Looks up a block device's filesystem UUID and label. The real one asks UDisks2.
class BlockIdentity
{
public:
    struct Identity
    {
        QString uuid;
        QString label;
    };

    virtual ~BlockIdentity() = default;
    virtual std::optional<Identity> lookup(dev_t device) = 0;
};

class UdisksIdentity : public BlockIdentity
{
public:
    std::optional<Identity> lookup(dev_t device) override;
};

// A volume is the filesystem a folder lives on, named by something that survives remounting at
// another path: the filesystem UUID for drives, the server and share for network mounts.
struct Volume
{
    QString key;
    QString label;
    std::filesystem::path mountPoint;
};

struct ResolvedPath
{
    Volume volume;
    QByteArray relPath; // from the mount point, no leading slash
};

class VolumeResolver
{
public:
    struct Mount
    {
        dev_t device = 0;
        std::string root; // the part of the filesystem mounted here, "/" for all of it
        std::filesystem::path mountPoint;
        std::string type;
        std::string source;
    };

    explicit VolumeResolver(std::shared_ptr<BlockIdentity> identity);

    // Reads /proc/self/mountinfo again.
    void refresh();
    // For tests.
    void setMountInfo(const QByteArray& text);

    std::optional<ResolvedPath> resolve(const std::filesystem::path& path);
    // Where the volume is mounted now, if it is.
    std::optional<std::filesystem::path> mountPointOf(const QString& key);

    static std::vector<Mount> parse(const QByteArray& text);

private:
    Volume volumeOf(const Mount& mount);
    Volume identify(const Mount& mount);

    std::shared_ptr<BlockIdentity> identity_;
    std::vector<Mount> mounts_;
    // By mount point. Only mounts that were asked about are looked up, because each one can be a
    // D-Bus call.
    std::vector<std::pair<std::filesystem::path, Volume>> cache_;
};

} // namespace fezbeky
