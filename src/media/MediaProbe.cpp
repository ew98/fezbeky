// SPDX-License-Identifier: MIT
#include "media/MediaProbe.h"

#include "library/SourceFile.h"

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
#include <stdexcept>
#include <string>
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

} // namespace

struct MediaFile::Input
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

MediaFile::MediaFile(const std::filesystem::path& path) : input_(std::make_unique<Input>())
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

MediaFile::~MediaFile() = default;

MediaInfo MediaFile::info() const
{
    const AVFormatContext* format = input_->format;
    MediaInfo info;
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

QByteArray MediaFile::poster(int maxSide)
{
    AVFormatContext* format = input_->format;
    const AVCodec* decoder = nullptr;
    const int streamIndex = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, &decoder, 0);
    if (streamIndex < 0 || decoder == nullptr)
    {
        return {};
    }
    AVStream* stream = format->streams[streamIndex];
    if ((stream->disposition & AV_DISPOSITION_ATTACHED_PIC) != 0)
    {
        return {}; // cover art is not a frame of the video
    }

    struct Codec
    {
        AVCodecContext* context = nullptr;
        ~Codec()
        {
            avcodec_free_context(&context);
        }
    } codec;
    codec.context = avcodec_alloc_context3(decoder);
    if (codec.context == nullptr ||
        avcodec_parameters_to_context(codec.context, stream->codecpar) < 0)
    {
        return {};
    }
    codec.context->thread_count = 2;
    if (avcodec_open2(codec.context, decoder, nullptr) < 0)
    {
        return {};
    }

    struct Buffers
    {
        AVPacket* packet = av_packet_alloc();
        AVFrame* frame = av_frame_alloc();
        AVFrame* earlier = av_frame_alloc(); // the last frame before the wanted time
        SwsContext* scaler = nullptr;
        ~Buffers()
        {
            av_packet_free(&packet);
            av_frame_free(&frame);
            av_frame_free(&earlier);
            sws_freeContext(scaler);
        }
    } buffers;

    const std::int64_t durationUs = format->duration > 0 ? format->duration : 0;
    std::vector<std::uint8_t> best;
    int bestWidth = 0;
    int bestHeight = 0;
    int bestBrightness = -1;
    // A large video with few keyframes can need a lot of decoding: settle for what there is then.
    const auto giveUp = std::chrono::steady_clock::now() + std::chrono::seconds(20);
    // Try 10%, 25% and 40% in, keeping the first frame that isn't nearly black.
    for (const double fraction : {0.10, 0.25, 0.40})
    {
        const std::int64_t targetUs =
            static_cast<std::int64_t>(static_cast<double>(durationUs) * fraction);
        const std::int64_t target =
            av_rescale_q(targetUs, AVRational{1, AV_TIME_BASE}, stream->time_base);
        if (durationUs > 0)
        {
            av_seek_frame(format, streamIndex, target, AVSEEK_FLAG_BACKWARD);
            avcodec_flush_buffers(codec.context);
        }
        bool got = false;
        bool ended = false;
        av_frame_unref(buffers.earlier);
        int packets = 0; // of the picture, not the sound
        while (packets < 1000 && !got && !ended)
        {
            if (av_read_frame(format, buffers.packet) < 0)
            {
                avcodec_send_packet(codec.context, nullptr); // end of file: drain the decoder
            }
            else if (buffers.packet->stream_index != streamIndex)
            {
                av_packet_unref(buffers.packet);
                continue;
            }
            else
            {
                ++packets;
                avcodec_send_packet(codec.context, buffers.packet);
                av_packet_unref(buffers.packet);
            }
            int code = 0;
            while ((code = avcodec_receive_frame(codec.context, buffers.frame)) == 0)
            {
                const std::int64_t pts = buffers.frame->best_effort_timestamp;
                if (durationUs > 0 && pts != AV_NOPTS_VALUE && pts < target)
                {
                    av_frame_unref(buffers.earlier);
                    av_frame_move_ref(buffers.earlier, buffers.frame);
                    continue;
                }
                got = true;
                break;
            }
            ended = code == AVERROR_EOF ||
                    (buffers.earlier->width > 0 && std::chrono::steady_clock::now() > giveUp);
        }
        if (!got && buffers.earlier->width > 0)
        {
            // The wanted time was out of reach: keyframes are far apart, or the picture ends
            // before the stated length. Any frame of the video is better than none.
            av_frame_unref(buffers.frame);
            av_frame_move_ref(buffers.frame, buffers.earlier);
            got = true;
        }
        if (!got || buffers.frame->width <= 0 || buffers.frame->height <= 0)
        {
            continue;
        }
        const int sourceWidth = buffers.frame->width;
        // Non-square pixels are shown at their display shape.
        const AVRational sar = buffers.frame->sample_aspect_ratio;
        const double displayWidth = sar.num > 0 && sar.den > 0 ? sourceWidth * av_q2d(sar)
                                                               : static_cast<double>(sourceWidth);
        const int sourceHeight = buffers.frame->height;
        const double scale =
            std::min(1.0, maxSide / std::max(displayWidth, static_cast<double>(sourceHeight)));
        const int width = std::max(2, static_cast<int>(displayWidth * scale) & ~1);
        const int height = std::max(2, static_cast<int>(sourceHeight * scale) & ~1);
        buffers.scaler =
            sws_getCachedContext(buffers.scaler, sourceWidth, sourceHeight,
                                 static_cast<AVPixelFormat>(buffers.frame->format), width, height,
                                 AV_PIX_FMT_RGBA, SWS_BICUBIC, nullptr, nullptr, nullptr);
        if (buffers.scaler == nullptr)
        {
            continue;
        }
        // The scaler writes whole blocks of pixels, past the end of a row whose width isn't a
        // multiple of the block, so it gets aligned rows with room to spare.
        constexpr int kAlign = 64;
        constexpr int kSpare = 256;
        const int stride = (width * 4 + kSpare + kAlign - 1) / kAlign * kAlign;
        const std::unique_ptr<std::uint8_t, decltype(&av_free)> padded(
            static_cast<std::uint8_t*>(
                av_mallocz(static_cast<std::size_t>(stride) * height + kSpare)),
            &av_free);
        if (!padded)
        {
            continue;
        }
        std::uint8_t* planes[4] = {padded.get(), nullptr, nullptr, nullptr};
        int strides[4] = {stride, 0, 0, 0};
        sws_scale(buffers.scaler, buffers.frame->data, buffers.frame->linesize, 0, sourceHeight,
                  planes, strides);
        const std::size_t rowBytes = static_cast<std::size_t>(width) * 4;
        std::vector<std::uint8_t> rgba(rowBytes * height);
        for (int row = 0; row < height; ++row)
        {
            std::memcpy(rgba.data() + rowBytes * row,
                        padded.get() + static_cast<std::size_t>(stride) * row, rowBytes);
        }
        const int brightness = Frames::brightness(rgba);
        if (brightness > bestBrightness)
        {
            best = std::move(rgba);
            bestWidth = width;
            bestHeight = height;
            bestBrightness = brightness;
        }
        if (bestBrightness >= 24 || durationUs == 0 || std::chrono::steady_clock::now() > giveUp)
        {
            break;
        }
    }
    if (best.empty())
    {
        return {};
    }
    std::uint8_t* encoded = nullptr;
    const std::size_t length =
        WebPEncodeRGBA(best.data(), bestWidth, bestHeight, bestWidth * 4, 80.0f, &encoded);
    QByteArray result(reinterpret_cast<const char*>(encoded), static_cast<qsizetype>(length));
    WebPFree(encoded);
    return result;
}

} // namespace fezbeky
