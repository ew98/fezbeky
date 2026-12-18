// SPDX-License-Identifier: MIT
#pragma once

#include <QByteArray>
#include <QIODevice>
#include <QList>

#include <cstdint>
#include <filesystem>
#include <vector>

namespace fezbeky
{

// The pictures the player shows for finding a moment in a video: one every few seconds, with the
// exact time each was taken. A video's pictures are one file in the thumbnail folder.
class PictureStrip
{
public:
    struct Picture
    {
        std::int64_t timeMs = 0;
        QByteArray image; // WebP
    };

    static constexpr int kMaxPictures = 360;

    // About 10 seconds; closer together in short videos, further apart in very long ones.
    static std::int64_t intervalMs(std::int64_t durationMs);

    static std::filesystem::path file(const std::filesystem::path& folder, std::int64_t videoId);
    static QByteArray pack(const std::vector<Picture>& pictures);
    // Empty if the file is missing, damaged or has no pictures.
    static QList<qint64> times(QIODevice& file);
    static QByteArray image(QIODevice& file, int index);

private:
    struct Entry
    {
        qint64 timeMs = 0;
        qint64 offset = 0;
        quint32 length = 0;
    };
    static std::vector<Entry> entries(QIODevice& file);
};

} // namespace fezbeky
