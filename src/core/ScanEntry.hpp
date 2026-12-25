// SPDX-License-Identifier: MIT
#pragma once

#include <QByteArray>

#include <cstdint>

namespace fezbeky
{

// One file found by a scan. An empty hash means its size and modification time match what the
// library already knows, so it was not read again. A settling file changed seconds ago and may
// still be written; it keeps its old identity until a later scan.
struct ScanEntry
{
    QByteArray relPath;
    std::int64_t size = 0;
    std::int64_t mtimeNs = 0;
    QByteArray hash;
    bool settling = false;
    bool operator==(const ScanEntry&) const = default;
};

} // namespace fezbeky
