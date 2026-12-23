// SPDX-License-Identifier: MIT
#pragma once

#include "core/PictureStrip.hpp"
#include "decoder/FfmpegLog.hpp"

#include <QByteArray>
#include <QString>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <vector>

struct AVFormatContext;

namespace fezbeky
{

struct MediaInfo
{
    std::int64_t durationMs = 0;
    int width = 0;
    int height = 0;
    QString videoCodec;
    QString audioCodec;
    QString container;
    std::int64_t bitRate = 0;
    QString title;
    QString creationTime;
};

// Opens a video through FFmpeg using only a read-only file descriptor from SourceFile. FFmpeg is
// not allowed to open any other file or URL, so playlists and references inside a video are
// ignored.
class MediaFile
{
public:
    // Throws std::runtime_error with a readable reason.
    explicit MediaFile(const std::filesystem::path& path);
    ~MediaFile();
    MediaFile(const MediaFile&) = delete;
    MediaFile& operator=(const MediaFile&) = delete;

    MediaInfo info() const;
    // A poster frame as a WebP image, its longest side at most maxSide pixels. Empty if the file
    // has no video stream or no frame can be decoded.
    QByteArray poster(int maxSide);
    // The pictures at exactly these times, in ms and in rising order, as WebP. Empty ones could not
    // be read. This decodes everything from the keyframe before each time, so it is much slower
    // than strip for its number of pictures.
    std::vector<QByteArray> picturesAt(int maxSide, const std::vector<std::int64_t>& timesMs,
                                       const std::function<bool()>& keepGoing);
    // Pictures from the whole length of the video, for PictureStrip. They are taken from the
    // keyframes nearest before each wanted time, which needs little reading and decoding. Empty
    // if there is no video stream or its length is unknown. keepGoing is asked after each
    // picture; if it says no, the result is nullopt.
    std::optional<std::vector<PictureStrip::Picture>> strip(int maxSide,
                                                            const std::function<bool()>& keepGoing);

private:
    struct Input;
    FfmpegLog::File log_; // first, so that it ends last
    std::unique_ptr<Input> input_;
};

} // namespace fezbeky
