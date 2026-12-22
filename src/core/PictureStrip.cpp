// SPDX-License-Identifier: MIT
#include "core/PictureStrip.hpp"

#include <QDataStream>

#include <algorithm>
#include <string>

namespace fezbeky
{

namespace
{

const QByteArray kMagic = QByteArrayLiteral("FZSTRIP1");
constexpr quint32 kMaxImageBytes = 1 << 20;

} // namespace

std::int64_t PictureStrip::intervalMs(std::int64_t durationMs)
{
    const std::int64_t usual = std::clamp<std::int64_t>(durationMs / 12, 2000, 10000);
    return std::max(usual, durationMs / kMaxPictures + 1);
}

std::filesystem::path PictureStrip::file(const std::filesystem::path& folder, std::int64_t videoId)
{
    return folder / (std::to_string(videoId) + ".strip");
}

QByteArray PictureStrip::pack(const std::vector<Picture>& pictures)
{
    QByteArray out;
    QDataStream stream(&out, QIODevice::WriteOnly);
    stream.writeRawData(kMagic.constData(), static_cast<int>(kMagic.size()));
    stream << static_cast<quint32>(pictures.size());
    for (const Picture& picture : pictures)
    {
        stream << static_cast<qint64>(picture.timeMs) << static_cast<quint32>(picture.image.size());
    }
    for (const Picture& picture : pictures)
    {
        stream.writeRawData(picture.image.constData(), static_cast<int>(picture.image.size()));
    }
    return out;
}

std::vector<PictureStrip::Entry> PictureStrip::entries(QIODevice& file)
{
    if (!file.seek(0) || file.read(kMagic.size()) != kMagic)
    {
        return {};
    }
    QDataStream stream(&file);
    quint32 count = 0;
    stream >> count;
    if (stream.status() != QDataStream::Ok || count > 2 * kMaxPictures)
    {
        return {};
    }
    std::vector<Entry> result(count);
    qint64 offset = kMagic.size() + 4 + static_cast<qint64>(count) * 12;
    for (Entry& entry : result)
    {
        stream >> entry.timeMs >> entry.length;
        entry.offset = offset;
        offset += entry.length;
        if (stream.status() != QDataStream::Ok || entry.length > kMaxImageBytes)
        {
            return {};
        }
    }
    return offset == file.size() ? result : std::vector<Entry>();
}

QList<qint64> PictureStrip::times(QIODevice& file)
{
    QList<qint64> result;
    for (const Entry& entry : entries(file))
    {
        result.append(entry.timeMs);
    }
    return result;
}

QByteArray PictureStrip::image(QIODevice& file, int index)
{
    const std::vector<Entry> all = entries(file);
    if (index < 0 || index >= static_cast<int>(all.size()))
    {
        return {};
    }
    const Entry& entry = all[static_cast<std::size_t>(index)];
    return file.seek(entry.offset) ? file.read(entry.length) : QByteArray();
}

} // namespace fezbeky
