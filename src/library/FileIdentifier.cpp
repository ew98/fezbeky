// SPDX-License-Identifier: MIT
#include "library/FileIdentifier.hpp"

#include "library/SourceFile.hpp"

#include <QCryptographicHash>
#include <QtEndian>

#include <array>
#include <vector>

namespace fezbeky
{

QByteArray FileIdentifier::hash(int fd, std::int64_t size)
{
    QCryptographicHash hasher(QCryptographicHash::Blake2b_256);
    std::array<char, 8> sizeBytes{};
    qToLittleEndian<std::int64_t>(size, sizeBytes.data());
    hasher.addData(QByteArrayView(sizeBytes.data(), sizeBytes.size()));

    std::vector<std::int64_t> offsets;
    if (size <= 3 * kBlock)
    {
        offsets = {0};
    }
    else
    {
        offsets = {0, (size - kBlock) / 2, size - kBlock};
    }
    const std::int64_t length = size <= 3 * kBlock ? size : kBlock;
    QByteArray buffer(static_cast<qsizetype>(length), Qt::Uninitialized);
    for (const std::int64_t offset : offsets)
    {
        if (SourceFile::readAt(fd, buffer.data(), length, offset) != length)
        {
            return {};
        }
        hasher.addData(buffer);
    }
    return hasher.result();
}

} // namespace fezbeky
