// SPDX-License-Identifier: MIT
#include "decoder/VideoReader.hpp"

#include "library/SourceFile.hpp"

extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

#include <webp/encode.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace fezbeky
{

namespace
{

class AvError
{
public:
    static std::string text(int code)
    {
        char buffer[AV_ERROR_MAX_STRING_SIZE] = {};
        av_strerror(code, buffer, sizeof buffer);
        return buffer;
    }
};

class Frames
{
public:
    // Average brightness of the scaled RGBA picture, 0 to 255.
    static int brightness(const std::vector<std::uint8_t>& rgba)
    {
        if (rgba.empty())
        {
            return 0;
        }
        std::uint64_t total = 0;
        for (std::size_t i = 0; i + 3 < rgba.size(); i += 4 * 7)
        {
            total += (rgba[i] * 3u + rgba[i + 1] * 6u + rgba[i + 2]) / 10u;
        }
        return static_cast<int>(total / (rgba.size() / (4 * 7) + 1));
    }
};

// A decoded frame as RGBA, scaled so its longest side is at most maxSide.
struct Scaled
{
    std::vector<std::uint8_t> rgba;
    int width = 0;
    int height = 0;

    QByteArray webp(float quality) const
    {
        std::uint8_t* encoded = nullptr;
        const std::size_t length =
            WebPEncodeRGBA(rgba.data(), width, height, width * 4, quality, &encoded);
        QByteArray result(reinterpret_cast<const char*>(encoded), static_cast<qsizetype>(length));
        WebPFree(encoded);
        return result;
    }
};

// The video stream's decoder, with the buffers for reading one frame at a time.
class Decoder
{
public:
    explicit Decoder(AVFormatContext* format) : format_(format)
    {
        const AVCodec* decoder = nullptr;
        stream_ = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, &decoder, 0);
        if (stream_ < 0 || decoder == nullptr ||
            (format->streams[stream_]->disposition & AV_DISPOSITION_ATTACHED_PIC) != 0)
        {
            return; // no video, or only cover art
        }
        context_ = avcodec_alloc_context3(decoder);
        if (context_ == nullptr ||
            avcodec_parameters_to_context(context_, format->streams[stream_]->codecpar) < 0)
        {
            return;
        }
        context_->thread_count = 2;
        ready_ = avcodec_open2(context_, decoder, nullptr) == 0;
    }

    ~Decoder()
    {
        av_packet_free(&packet_);
        av_frame_free(&frame_);
        av_frame_free(&earlier_);
        sws_freeContext(scaler_);
        avcodec_free_context(&context_);
    }

    Decoder(const Decoder&) = delete;
    Decoder& operator=(const Decoder&) = delete;

    bool isReady() const
    {
        return ready_;
    }

    std::int64_t toStreamTime(std::int64_t us) const
    {
        return av_rescale_q(us, AVRational{1, AV_TIME_BASE}, format_->streams[stream_]->time_base);
    }

    std::int64_t toMs(std::int64_t streamTime) const
    {
        return av_rescale_q(streamTime, format_->streams[stream_]->time_base, AVRational{1, 1000});
    }

    AVFrame* frame()
    {
        return frame_;
    }

    bool seek(std::int64_t streamTime)
    {
        const int code = av_seek_frame(format_, stream_, streamTime, AVSEEK_FLAG_BACKWARD);
        avcodec_flush_buffers(context_);
        return code >= 0;
    }

    // Decodes only the next keyframe. The decoder must be sought again afterwards.
    bool readKeyframe()
    {
        av_frame_unref(frame_);
        for (int packets = 0; packets < 2000; ++packets)
        {
            if (av_read_frame(format_, packet_) < 0)
            {
                return false;
            }
            const bool wanted =
                packet_->stream_index == stream_ && (packet_->flags & AV_PKT_FLAG_KEY) != 0;
            if (wanted)
            {
                avcodec_send_packet(context_, packet_);
            }
            av_packet_unref(packet_);
            if (wanted)
            {
                avcodec_send_packet(context_, nullptr);
                return avcodec_receive_frame(context_, frame_) == 0 && frame_->width > 0;
            }
        }
        return false;
    }

    // Decodes on from where the stream is to the first frame at or after the wanted time, or,
    // with noTime, to the next frame. If that can't be reached, settles for the last frame before
    // it: keyframes can be far apart, and the picture can end before the stated length.
    bool readUntil(std::int64_t wanted, bool noTime, std::chrono::steady_clock::time_point giveUp)
    {
        bool got = false;
        bool ended = false;
        av_frame_unref(frame_);
        av_frame_unref(earlier_);
        int packets = 0; // of the picture, not the sound
        while (packets < 1000 && !got && !ended)
        {
            if (av_read_frame(format_, packet_) < 0)
            {
                avcodec_send_packet(context_, nullptr); // end of file: drain the decoder
            }
            else if (packet_->stream_index != stream_)
            {
                av_packet_unref(packet_);
                continue;
            }
            else
            {
                ++packets;
                avcodec_send_packet(context_, packet_);
                av_packet_unref(packet_);
            }
            int code = 0;
            while ((code = avcodec_receive_frame(context_, frame_)) == 0)
            {
                const std::int64_t pts = frame_->best_effort_timestamp;
                if (!noTime && pts != AV_NOPTS_VALUE && pts < wanted)
                {
                    av_frame_unref(earlier_);
                    av_frame_move_ref(earlier_, frame_);
                    continue;
                }
                got = true;
                break;
            }
            ended = code == AVERROR_EOF ||
                    (earlier_->width > 0 && std::chrono::steady_clock::now() > giveUp);
        }
        if (!got && earlier_->width > 0)
        {
            av_frame_unref(frame_);
            av_frame_move_ref(frame_, earlier_);
            got = true;
        }
        return got && frame_->width > 0 && frame_->height > 0;
    }

    std::optional<Scaled> scaled(int maxSide)
    {
        const int sourceWidth = frame_->width;
        // Non-square pixels are shown at their display shape.
        const AVRational sar = frame_->sample_aspect_ratio;
        const double displayWidth = sar.num > 0 && sar.den > 0 ? sourceWidth * av_q2d(sar)
                                                               : static_cast<double>(sourceWidth);
        const int sourceHeight = frame_->height;
        const double scale =
            std::min(1.0, maxSide / std::max(displayWidth, static_cast<double>(sourceHeight)));
        Scaled result;
        result.width = std::max(2, static_cast<int>(displayWidth * scale) & ~1);
        result.height = std::max(2, static_cast<int>(sourceHeight * scale) & ~1);
        scaler_ = sws_getCachedContext(
            scaler_, sourceWidth, sourceHeight, static_cast<AVPixelFormat>(frame_->format),
            result.width, result.height, AV_PIX_FMT_RGBA, SWS_BICUBIC, nullptr, nullptr, nullptr);
        if (scaler_ == nullptr)
        {
            return std::nullopt;
        }
        // The scaler writes whole blocks of pixels, past the end of a row whose width isn't a
        // multiple of the block, so it gets aligned rows with room to spare.
        constexpr int kAlign = 64;
        constexpr int kSpare = 256;
        const int stride = (result.width * 4 + kSpare + kAlign - 1) / kAlign * kAlign;
        const std::unique_ptr<std::uint8_t, decltype(&av_free)> padded(
            static_cast<std::uint8_t*>(
                av_mallocz(static_cast<std::size_t>(stride) * result.height + kSpare)),
            &av_free);
        if (!padded)
        {
            return std::nullopt;
        }
        std::uint8_t* planes[4] = {padded.get(), nullptr, nullptr, nullptr};
        int strides[4] = {stride, 0, 0, 0};
        sws_scale(scaler_, frame_->data, frame_->linesize, 0, sourceHeight, planes, strides);
        const std::size_t rowBytes = static_cast<std::size_t>(result.width) * 4;
        result.rgba.resize(rowBytes * result.height);
        for (int row = 0; row < result.height; ++row)
        {
            std::memcpy(result.rgba.data() + rowBytes * row,
                        padded.get() + static_cast<std::size_t>(stride) * row, rowBytes);
        }
        return result;
    }

private:
    AVFormatContext* format_;
    int stream_ = -1;
    bool ready_ = false;
    AVCodecContext* context_ = nullptr;
    AVPacket* packet_ = av_packet_alloc();
    AVFrame* frame_ = av_frame_alloc();
    AVFrame* earlier_ = av_frame_alloc(); // the last frame before the wanted time
    SwsContext* scaler_ = nullptr;
};

} // namespace

struct VideoReader::Input
{
    UniqueFd fd;
    std::int64_t size = 0;
    std::int64_t position = 0;
    AVIOContext* io = nullptr;
    AVFormatContext* format = nullptr;

    ~Input()
    {
        avformat_close_input(&format);
        if (io != nullptr)
        {
            av_freep(&io->buffer);
            avio_context_free(&io);
        }
    }

    static int read(void* opaque, std::uint8_t* buffer, int size)
    {
        auto* self = static_cast<Input*>(opaque);
        const std::int64_t got = SourceFile::readAt(self->fd.get(), buffer, size, self->position);
        if (got < 0)
        {
            return AVERROR(EIO);
        }
        if (got == 0)
        {
            return AVERROR_EOF;
        }
        self->position += got;
        return static_cast<int>(got);
    }

    static std::int64_t seek(void* opaque, std::int64_t offset, int whence)
    {
        auto* self = static_cast<Input*>(opaque);
        switch (whence & ~AVSEEK_FORCE)
        {
        case AVSEEK_SIZE:
            return self->size;
        case SEEK_SET:
            self->position = offset;
            break;
        case SEEK_CUR:
            self->position += offset;
            break;
        case SEEK_END:
            self->position = self->size + offset;
            break;
        default:
            return AVERROR(EINVAL);
        }
        return self->position;
    }

    // Any attempt to open a second file or URL from inside a video is refused.
    static int refuseOpen(AVFormatContext*, AVIOContext**, const char*, int, AVDictionary**)
    {
        return AVERROR(EPERM);
    }
};

VideoReader::VideoReader(const std::filesystem::path& path)
    : log_(path), input_(std::make_unique<Input>())
{
    input_->fd = SourceFile::openForReading(path);
    if (!input_->fd.isValid())
    {
        throw std::runtime_error(std::string("cannot open: ") + std::strerror(errno));
    }
    const auto stat = SourceFile::statFd(input_->fd.get());
    input_->size = stat ? stat->size : 0;

    constexpr int kBufferSize = 64 * 1024;
    auto* buffer = static_cast<std::uint8_t*>(av_malloc(kBufferSize));
    input_->io = avio_alloc_context(buffer, kBufferSize, 0, input_.get(), &Input::read, nullptr,
                                    &Input::seek);
    if (input_->io == nullptr)
    {
        av_free(buffer);
        throw std::runtime_error("out of memory");
    }
    input_->format = avformat_alloc_context();
    input_->format->pb = input_->io;
    input_->format->flags |= AVFMT_FLAG_CUSTOM_IO;
    input_->format->io_open = &Input::refuseOpen;
    AVDictionary* options = nullptr;
    av_dict_set(&options, "protocol_whitelist", "none", 0);
    const int opened = avformat_open_input(&input_->format, nullptr, nullptr, &options);
    av_dict_free(&options);
    if (opened < 0)
    {
        input_->format = nullptr; // freed by avformat_open_input
        throw std::runtime_error("not a readable video: " + AvError::text(opened));
    }
    const int found = avformat_find_stream_info(input_->format, nullptr);
    if (found < 0)
    {
        throw std::runtime_error("cannot read streams: " + AvError::text(found));
    }
}

VideoReader::~VideoReader() = default;

VideoProperties VideoReader::properties() const
{
    const AVFormatContext* format = input_->format;
    VideoProperties info;
    if (format->duration > 0)
    {
        info.durationMs = format->duration / (AV_TIME_BASE / 1000);
    }
    info.bitRate = format->bit_rate;
    info.container = QString::fromUtf8(format->iformat->name);
    for (unsigned i = 0; i < format->nb_streams; ++i)
    {
        const AVStream* stream = format->streams[i];
        const AVCodecParameters* codec = stream->codecpar;
        if (codec->codec_type == AVMEDIA_TYPE_VIDEO && info.videoCodec.isEmpty() &&
            (stream->disposition & AV_DISPOSITION_ATTACHED_PIC) == 0)
        {
            info.videoCodec = QString::fromUtf8(avcodec_get_name(codec->codec_id));
            info.width = codec->width;
            info.height = codec->height;
        }
        else if (codec->codec_type == AVMEDIA_TYPE_AUDIO && info.audioCodec.isEmpty())
        {
            info.audioCodec = QString::fromUtf8(avcodec_get_name(codec->codec_id));
        }
    }
    if (const AVDictionaryEntry* title = av_dict_get(format->metadata, "title", nullptr, 0))
    {
        info.title = QString::fromUtf8(title->value).simplified();
    }
    if (const AVDictionaryEntry* created =
            av_dict_get(format->metadata, "creation_time", nullptr, 0))
    {
        info.creationTime = QString::fromUtf8(created->value);
    }
    return info;
}

QByteArray VideoReader::poster(int maxSide)
{
    using Clock = std::chrono::steady_clock;
    Decoder decoder(input_->format);
    if (!decoder.isReady())
    {
        return {};
    }
    const std::int64_t durationUs = input_->format->duration > 0 ? input_->format->duration : 0;
    Scaled best;
    int bestBrightness = -1;
    // A large video with few keyframes can need a lot of decoding: settle for what there is then.
    const auto giveUp = Clock::now() + std::chrono::seconds(20);
    // Try 10%, 25% and 40% in, keeping the first frame that isn't nearly black.
    for (const double fraction : {0.10, 0.25, 0.40})
    {
        const std::int64_t target = decoder.toStreamTime(
            static_cast<std::int64_t>(static_cast<double>(durationUs) * fraction));
        if (durationUs > 0)
        {
            decoder.seek(target);
        }
        if (!decoder.readUntil(target, durationUs == 0, giveUp))
        {
            continue;
        }
        std::optional<Scaled> picture = decoder.scaled(maxSide);
        if (!picture)
        {
            continue;
        }
        const int brightness = Frames::brightness(picture->rgba);
        if (brightness > bestBrightness)
        {
            best = std::move(*picture);
            bestBrightness = brightness;
        }
        if (bestBrightness >= 24 || durationUs == 0 || Clock::now() > giveUp)
        {
            break;
        }
    }
    return best.rgba.empty() ? QByteArray() : best.webp(80.0f);
}

std::vector<QByteArray> VideoReader::picturesAt(int maxSide,
                                                const std::vector<std::int64_t>& timesMs,
                                                const std::function<bool()>& keepGoing)
{
    using Clock = std::chrono::steady_clock;
    std::vector<QByteArray> pictures(timesMs.size());
    Decoder decoder(input_->format);
    if (!decoder.isReady())
    {
        return pictures;
    }
    const std::int64_t startUs =
        input_->format->start_time != AV_NOPTS_VALUE ? input_->format->start_time : 0;
    const auto giveUp = Clock::now() + std::chrono::seconds(60);
    std::optional<std::int64_t> reached;
    for (std::size_t i = 0; i < timesMs.size(); ++i)
    {
        if (!keepGoing() || Clock::now() > giveUp)
        {
            break;
        }
        const std::int64_t target = decoder.toStreamTime(startUs + timesMs[i] * 1000);
        // Close to the last one, decoding on is quicker than starting from a keyframe again.
        if ((!reached || timesMs[i] - *reached > 3000) && !decoder.seek(target))
        {
            reached.reset();
            continue;
        }
        if (decoder.readUntil(target, false, Clock::now() + std::chrono::seconds(10)))
        {
            reached = timesMs[i];
            if (const std::optional<Scaled> picture = decoder.scaled(maxSide))
            {
                pictures[i] = picture->webp(70.0f);
            }
        }
        else
        {
            reached.reset();
        }
    }
    return pictures;
}

std::optional<std::vector<PictureStrip::Picture>>
VideoReader::strip(int maxSide, const std::function<bool()>& keepGoing)
{
    using Clock = std::chrono::steady_clock;
    std::vector<PictureStrip::Picture> pictures;
    Decoder decoder(input_->format);
    const std::int64_t durationMs =
        input_->format->duration > 0 ? input_->format->duration / (AV_TIME_BASE / 1000) : 0;
    if (!decoder.isReady() || durationMs == 0)
    {
        return pictures;
    }
    // Times are from the start of the file, as the player counts them.
    const std::int64_t startUs =
        input_->format->start_time != AV_NOPTS_VALUE ? input_->format->start_time : 0;
    const std::int64_t interval = PictureStrip::intervalMs(durationMs);
    auto giveUp = Clock::now() + std::chrono::minutes(5);
    // Where keyframes are further apart than the pictures, decoding on from one gives the
    // pictures between them, for as long as this lasts.
    auto extraDecoding = std::chrono::duration_cast<Clock::duration>(std::chrono::seconds(30));
    std::int64_t last = -interval;
    const auto timeOfFrame = [&]
    {
        const std::int64_t pts = decoder.frame()->best_effort_timestamp;
        return pts == AV_NOPTS_VALUE ? last : decoder.toMs(pts) - startUs / 1000;
    };
    int failures = 0;
    for (std::int64_t wanted = 0; wanted < durationMs; wanted += interval)
    {
        const auto asked = Clock::now();
        if (!keepGoing())
        {
            return std::nullopt;
        }
        giveUp += Clock::now() - asked; // it may wait there while the user watches a video
        if (Clock::now() > giveUp || failures > 10)
        {
            break; // keep what there is
        }
        const std::int64_t target = decoder.toStreamTime(startUs + wanted * 1000);
        bool got = decoder.seek(target) && decoder.readKeyframe();
        if ((!got || timeOfFrame() < last + interval / 2) &&
            extraDecoding > Clock::duration::zero())
        {
            const auto began = Clock::now();
            got = decoder.seek(target) && decoder.readUntil(target, false, began + extraDecoding);
            extraDecoding -= Clock::now() - began;
        }
        if (!got)
        {
            ++failures;
            continue;
        }
        const std::int64_t time = std::max<std::int64_t>(0, timeOfFrame());
        if (time < last + interval / 2)
        {
            continue; // nearly the same picture again
        }
        if (const std::optional<Scaled> picture = decoder.scaled(maxSide))
        {
            pictures.push_back(PictureStrip::Picture{time, picture->webp(70.0f)});
            last = time;
            failures = 0;
        }
    }
    return pictures;
}

} // namespace fezbeky
