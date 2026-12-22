// SPDX-License-Identifier: MIT
#pragma once

#include <QByteArray>

#include <cstdint>

namespace fezbeky
{

// A video's identity: its size plus a hash of its first, middle and last megabyte. Moved,
// renamed and copied files keep the same identity.
class FileIdentifier
{
public:
    static constexpr std::int64_t kBlock = 1024 * 1024;

    // Returns an empty array if the file can't be read.
    static QByteArray hash(int fd, std::int64_t size);
};

} // namespace fezbeky
