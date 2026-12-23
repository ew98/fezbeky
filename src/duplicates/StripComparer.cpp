// SPDX-License-Identifier: MIT
#include "duplicates/StripComparer.hpp"

#include "core/PictureStrip.hpp"

#include <webp/decode.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <memory>
#include <numeric>

namespace fezbeky
{

namespace
{

constexpr std::size_t kFewest = 4;  // matching pictures, below which a match could be chance
constexpr std::size_t kClear = 6;   // telling pictures, from which no match means not the same
constexpr int kLeastLook = 50;      // percent of pictures that must look alike to mention it
constexpr int kOutlineBits = 12;    // of 64 that may differ
constexpr float kAlike = 0.9F;      // of 1 for the same picture
constexpr float kAlikeApart = 0.8F; // the same, apart from what the videos have in common
constexpr float kTelling = 0.15F;   // of 1, the least difference from that; less is noise
constexpr float kPlain = 5.0F;      // brightness spread, of 255, below which there's nothing to see
constexpr std::size_t kShifts = 2;  // the most likely ones, looked at in full
constexpr std::size_t kAnchors = 4;
constexpr std::size_t kMoreAnchors = 8;
constexpr std::int64_t kScanStepMs = 500;
constexpr std::size_t kMoments = 20;
constexpr std::int64_t kSameLengthMs = 2000;
constexpr std::int64_t kExactLengthMs = 250;
constexpr int kEnough = 90; // percent, above which no other shift will be better

} // namespace

std::optional<StripComparer::Picture> StripComparer::picture(const QByteArray& webp)
{
    const auto* data = reinterpret_cast<const std::uint8_t*>(webp.constData());
    const auto length = static_cast<std::size_t>(webp.size());
    int width = 0;
    int height = 0;
    if (WebPGetInfo(data, length, &width, &height) == 0 || width < kSide || height < kSide ||
        width > 1024 || height > 1024)
    {
        return std::nullopt;
    }
    std::uint8_t* u = nullptr;
    std::uint8_t* v = nullptr;
    int stride = 0;
    int chromaStride = 0;
    const std::unique_ptr<std::uint8_t, decltype(&WebPFree)> brightness(
        WebPDecodeYUV(data, length, &width, &height, &u, &v, &stride, &chromaStride), &WebPFree);
    if (!brightness)
    {
        return std::nullopt;
    }
    Picture result;
    for (int row = 0; row < kSide; ++row)
    {
        for (int column = 0; column < kSide; ++column)
        {
            const int top = row * height / kSide;
            const int bottom = (row + 1) * height / kSide;
            const int left = column * width / kSide;
            const int right = (column + 1) * width / kSide;
            int sum = 0;
            for (int y = top; y < bottom; ++y)
            {
                const std::uint8_t* line =
                    brightness.get() + static_cast<std::ptrdiff_t>(y) * stride;
                sum = std::accumulate(line + left, line + right, sum);
            }
            result.grid[static_cast<std::size_t>(row * kSide + column)] =
                static_cast<float>(sum) / static_cast<float>((bottom - top) * (right - left));
        }
    }
    const float mean =
        std::accumulate(result.grid.begin(), result.grid.end(), 0.0F) / (kSide * kSide);
    float squares = 0;
    for (float& value : result.grid)
    {
        value -= mean;
        squares += value * value;
    }
    const float norm = std::sqrt(squares);
    if (norm / kSide < kPlain)
    {
        return std::nullopt;
    }
    for (float& value : result.grid)
    {
        value /= norm;
    }
    const auto cell = [&result](int row, int column)
    {
        const auto at = static_cast<std::size_t>(row * 2 * kSide + column * 2);
        return result.grid[at] + result.grid[at + 1] + result.grid[at + kSide] +
               result.grid[at + kSide + 1];
    };
    for (int row = 0; row < 8; ++row)
    {
        for (int column = 0; column < 8; ++column)
        {
            result.outline =
                result.outline << 1 | (cell(row, column) > cell(row, (column + 1) % 8) ? 1U : 0U);
        }
    }
    return result;
}

std::optional<StripComparer::Video> StripComparer::read(QIODevice& strip)
{
    const QList<qint64> times = PictureStrip::times(strip);
    if (times.isEmpty())
    {
        return std::nullopt;
    }
    Video video;
    video.stepMs =
        std::max<std::int64_t>(1000, times.last() / std::max<qsizetype>(1, times.size() - 1));
    video.lengthMs = times.last() + video.stepMs;
    for (qsizetype i = 0; i < times.size(); ++i)
    {
        if (auto found = picture(PictureStrip::image(strip, static_cast<int>(i))))
        {
            found->timeMs = times[i];
            video.pictures.push_back(*found);
        }
    }
    if (video.pictures.empty())
    {
        return std::nullopt;
    }
    for (const Picture& one : video.pictures)
    {
        for (std::size_t i = 0; i < video.average.size(); ++i)
        {
            video.average[i] += one.grid[i] / static_cast<float>(video.pictures.size());
        }
    }
    return video;
}

float StripComparer::likeness(const Picture& a, const Picture& b)
{
    return std::inner_product(a.grid.begin(), a.grid.end(), b.grid.begin(), 0.0F);
}

StripComparer::Grid StripComparer::common(const Video& a, const Video& b)
{
    Grid result;
    for (std::size_t i = 0; i < result.size(); ++i)
    {
        result[i] = (a.average[i] + b.average[i]) / 2;
    }
    return result;
}

std::optional<float> StripComparer::match(const Picture& a, const Picture& b, const Grid& common)
{
    if (likeness(a, b) < kAlike)
    {
        return std::nullopt;
    }
    float both = 0;
    float ofA = 0;
    float ofB = 0;
    for (std::size_t i = 0; i < common.size(); ++i)
    {
        const float x = a.grid[i] - common[i];
        const float y = b.grid[i] - common[i];
        both += x * y;
        ofA += x * x;
        ofB += y * y;
    }
    if (ofA < kTelling * kTelling || ofB <= 0)
    {
        return std::nullopt;
    }
    const float apart = both / std::sqrt(ofA * ofB);
    return apart >= kAlikeApart ? std::make_optional(apart) : std::nullopt;
}

bool StripComparer::isTelling(const Picture& picture, const Grid& common)
{
    float squares = 0;
    for (std::size_t i = 0; i < common.size(); ++i)
    {
        const float difference = picture.grid[i] - common[i];
        squares += difference * difference;
    }
    return squares >= kTelling * kTelling;
}

bool StripComparer::isLonger(const Video& a, const Video& b)
{
    return a.lengthMs > b.lengthMs;
}

std::size_t StripComparer::countTelling(const Video& video, const Grid& common)
{
    return static_cast<std::size_t>(std::count_if(video.pictures.begin(), video.pictures.end(),
                                                  [&common](const Picture& picture)
                                                  {
                                                      return isTelling(picture, common);
                                                  }));
}

std::vector<StripComparer::Shift> StripComparer::shifts(const Video& part, const Video& whole)
{
    // Pictures are taken at whatever keyframe is near, so the same moment can be a step apart.
    const std::int64_t tolerance = std::max(part.stepMs, whole.stepMs);
    const Grid same = common(part, whole);
    struct Votes
    {
        std::int64_t sum = 0;
        std::int64_t count = 0;
        std::vector<std::size_t> pictures;
    };
    std::map<std::int64_t, Votes> votes;
    for (std::size_t i = 0; i < part.pictures.size(); ++i)
    {
        const Picture& picture = part.pictures[i];
        for (const Picture& other : whole.pictures)
        {
            const std::int64_t offset = other.timeMs - picture.timeMs;
            if (std::popcount(picture.outline ^ other.outline) > kOutlineBits ||
                !match(picture, other, same))
            {
                continue;
            }
            Votes& bin = votes[static_cast<std::int64_t>(
                std::floor(static_cast<double>(offset) / static_cast<double>(tolerance)))];
            ++bin.count;
            bin.sum += offset;
            if (bin.pictures.empty() || bin.pictures.back() != i)
            {
                bin.pictures.push_back(i);
            }
        }
    }
    std::vector<Shift> result;
    for (auto& [key, bin] : votes)
    {
        result.push_back(Shift{bin.sum / bin.count, std::move(bin.pictures)});
    }
    std::stable_sort(result.begin(), result.end(),
                     [](const Shift& x, const Shift& y)
                     {
                         return x.pictures.size() > y.pictures.size();
                     });
    if (result.size() > kShifts)
    {
        result.resize(kShifts);
    }
    return result;
}

int StripComparer::align(const Video& part, const Video& whole, const Shift& shift,
                         const Look& look)
{
    // Looks for a few pictures in all of the longer video around where they should be. In a still
    // scene one picture fits many shifts, but only the right one fits them all, and best.
    const std::int64_t reach = std::max(part.stepMs, whole.stepMs) + kScanStepMs;
    const std::int64_t steps = reach / kScanStepMs;
    const Grid same = common(part, whole);
    std::vector<float> fit(static_cast<std::size_t>(2 * steps + 1), 0.0F);
    const auto scan = [&](std::size_t index)
    {
        const Picture& anchor = part.pictures[index];
        std::vector<std::size_t> tried;
        std::vector<std::int64_t> times;
        for (std::int64_t step = 0; step <= 2 * steps; ++step)
        {
            const std::int64_t time = anchor.timeMs + shift.offsetMs + (step - steps) * kScanStepMs;
            if (time >= 0 && time <= whole.lengthMs)
            {
                tried.push_back(static_cast<std::size_t>(step));
                times.push_back(time);
            }
        }
        const std::vector<QByteArray> seen = look(times);
        for (std::size_t i = 0; i < std::min(seen.size(), tried.size()); ++i)
        {
            if (const auto other = picture(seen[i]))
            {
                // The first part counts fitting at all, the second how well.
                const std::optional<float> alike = match(anchor, *other, same);
                fit[tried[i]] += alike ? 0.1F + (*alike - kAlikeApart) / 2 : 0.0F;
            }
        }
    };
    const auto result = [&]
    {
        const auto best = std::max_element(fit.begin(), fit.end());
        if (*best <= 0)
        {
            return 0;
        }
        // Nothing moving in any of them leaves a stretch of equals: its middle then.
        auto end = best;
        while (end != fit.end() && *end >= *best * 0.995F)
        {
            ++end;
        }
        const std::int64_t step = (best - fit.begin()) + (end - best - 1) / 2;
        return share(part, whole, shift.offsetMs + (step - steps) * kScanStepMs, look);
    };

    std::vector<bool> used(part.pictures.size(), false);
    const std::size_t first = std::min(kAnchors, shift.pictures.size());
    for (std::size_t i = 0; i < first; ++i)
    {
        const std::size_t index = shift.pictures[i * shift.pictures.size() / first];
        used[index] = true;
        scan(index);
    }
    const int found = result();
    if (found == 0 || found >= kEnough)
    {
        return found;
    }
    // Part of it fits. Either only part is the same, or the shift is a little off: other pictures
    // tell.
    const std::size_t more = std::min(kMoreAnchors, part.pictures.size());
    for (std::size_t i = 0; i < more; ++i)
    {
        const std::size_t index = i * part.pictures.size() / more;
        if (!used[index])
        {
            scan(index);
        }
    }
    return std::max(found, result());
}

int StripComparer::share(const Video& part, const Video& whole, std::int64_t offsetMs,
                         const Look& look)
{
    const Grid same = common(part, whole);
    std::vector<const Picture*> telling;
    for (const Picture& picture : part.pictures)
    {
        if (isTelling(picture, same))
        {
            telling.push_back(&picture);
        }
    }
    if (telling.size() < kFewest)
    {
        return 0;
    }
    const std::size_t count = std::min(kMoments, telling.size());
    const auto moment = [&](std::size_t i) -> const Picture&
    {
        return *telling[(2 * i + 1) * telling.size() / (2 * count)];
    };
    // A few first: most pairs that aren't the same video end there.
    std::size_t found = 0;
    for (const bool first : {true, false})
    {
        std::vector<std::size_t> wanted;
        std::vector<std::int64_t> times;
        for (std::size_t i = 0; i < count; ++i)
        {
            const std::int64_t time = moment(i).timeMs + offsetMs;
            if ((i % 4 == 1) == first && time >= 0 && time <= whole.lengthMs)
            {
                wanted.push_back(i);
                times.push_back(time);
            }
        }
        const std::vector<QByteArray> seen = look(times);
        for (std::size_t i = 0; i < std::min(seen.size(), wanted.size()); ++i)
        {
            const auto other = picture(seen[i]);
            found += other && match(moment(wanted[i]), *other, same) ? 1 : 0;
        }
        if (first && found == 0)
        {
            return 0;
        }
    }
    return found < kFewest ? 0 : static_cast<int>(found * 100 / count);
}

int StripComparer::percent(const Video& part, const Video& whole, const Look& look)
{
    const int found = sure(part, whole, look);
    if (found > 0 || countTelling(part, common(part, whole)) >= kClear)
    {
        return found;
    }
    const auto alike =
        std::count_if(part.pictures.begin(), part.pictures.end(),
                      [&whole](const Picture& picture)
                      {
                          return std::any_of(whole.pictures.begin(), whole.pictures.end(),
                                             [&picture](const Picture& other)
                                             {
                                                 return likeness(picture, other) >= kAlike;
                                             });
                      });
    const int share = static_cast<int>(alike * 100 / std::ssize(part.pictures));
    return share >= kLeastLook ? -share : 0;
}

int StripComparer::sure(const Video& part, const Video& whole, const Look& look)
{
    const std::vector<Shift> possible = shifts(part, whole);
    // Versions of one video are equally long, so then it's worth a look in any case.
    if (possible.empty() && whole.lengthMs - part.lengthMs > kExactLengthMs)
    {
        return 0;
    }
    int best = 0;
    if (whole.lengthMs - part.lengthMs <= kSameLengthMs)
    {
        best = share(part, whole, 0, look);
    }
    for (const Shift& shift : possible)
    {
        if (best >= kEnough)
        {
            break;
        }
        // One picture alone is too little reason to read through the video.
        if (shift.pictures.size() < 2)
        {
            continue;
        }
        best = std::max(best, align(part, whole, shift, look));
    }
    return best;
}

} // namespace fezbeky
