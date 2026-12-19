// SPDX-License-Identifier: MIT
#pragma once

#include <QByteArray>
#include <QIODevice>

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

namespace fezbeky
{

// Compares videos by the pictures of their strips, to find the same video in different files:
// converted, resized or cut shorter.
class StripComparer
{
public:
    static constexpr int kSide = 16;
    // Raise this when percent would give other results, so that saved ones aren't used any more.
    static constexpr int kRevision = 3;

    using Grid = std::array<float, kSide * kSide>;

    struct Picture
    {
        std::int64_t timeMs = 0;
        std::uint64_t outline = 0; // which parts are brighter than the next, for a quick look
        // Brightness on a small grid, scaled so that multiplying two gives their likeness. This
        // ignores overall brightness and contrast.
        Grid grid{};
    };

    struct Video
    {
        std::vector<Picture> pictures; // without plain ones, such as black
        std::int64_t stepMs = 0;       // the usual time between pictures
        std::int64_t lengthMs = 0;
        Grid average{}; // of the pictures
    };

    // Nothing if no picture has anything in it.
    static std::optional<Video> read(QIODevice& strip);

    // Reads pictures of the longer video at exactly these times, in ms and in rising order. Empty
    // ones could not be read.
    using Look = std::function<std::vector<QByteArray>(const std::vector<std::int64_t>&)>;

    // How much of the shorter video is also in the longer one, in the same order, from 0 to 100.
    // The strips alone can't tell: each has its pictures at whatever keyframes its file has. They
    // only show whether it is worth looking, and roughly how far one video is shifted against the
    // other. The result comes from looking at the same moments of both. look is for the longer
    // one, see isLonger.
    // Below 0 if they look alike, but too little changes in them to tell whether they are the same:
    // then minus the share of pictures that look alike. That is for the user to judge.
    static int percent(const Video& part, const Video& whole, const Look& look);
    static bool isLonger(const Video& a, const Video& b);

private:
    // A way one video could line up with the other, and pictures that suggest it.
    struct Shift
    {
        std::int64_t offsetMs = 0;
        std::vector<std::size_t> pictures; // of the shorter video
    };

    // What two videos show all the time, such as bars at the sides or a light middle, makes any of
    // their pictures look alike. So only what differs from that counts.
    static Grid common(const Video& a, const Video& b);
    // How alike two pictures are apart from what is common, up to 1. Nothing if they are not the
    // same picture.
    static std::optional<float> match(const Picture& a, const Picture& b, const Grid& common);
    // Whether a picture differs enough from what is common to be evidence.
    static bool isTelling(const Picture& picture, const Grid& common);

    static std::size_t countTelling(const Video& video, const Grid& common);
    static int sure(const Video& part, const Video& whole, const Look& look);

    static std::vector<Shift> shifts(const Video& part, const Video& whole);
    // Finds the exact shift near this one, and returns the share of pictures that fit it.
    static int align(const Video& part, const Video& whole, const Shift& shift, const Look& look);
    static int share(const Video& part, const Video& whole, std::int64_t offsetMs,
                     const Look& look);
    static float likeness(const Picture& a, const Picture& b);
    static std::optional<Picture> picture(const QByteArray& webp);
};

} // namespace fezbeky
