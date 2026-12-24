// SPDX-License-Identifier: MIT
#include "player/PlayerHost.hpp"

#include <QCoreApplication>
#include <QDebug>
#include <QSet>
#include <QThread>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <utility>

#include <mpv/render.h>

namespace fezbeky
{

// On the graphics card if it can, with the methods mpv trusts.
static constexpr const char* kDecoding = "auto-safe";

PlayerHost::PlayerHost(UniqueFd socket, QObject* parent)
    : QObject(parent), channel_(std::move(socket))
{
    clock_.start();
    createMpv();
    connect(&channel_, &MessageChannel::received, this, &PlayerHost::handle);
    connect(&statsTimer_, &QTimer::timeout, this, &PlayerHost::sendStats);
    statsTimer_.start(2000);
    decodingTimer_.setSingleShot(true);
    decodingTimer_.setInterval(500);
    connect(&decodingTimer_, &QTimer::timeout, this, &PlayerHost::explainDecoding);
    // The UI has gone, so there is nobody left to play for.
    connect(&channel_, &MessageChannel::closed, this, &QCoreApplication::quit);
    send(QStringLiteral("hello"), {{QStringLiteral("version"), MessageChannel::kVersion}});
}

void PlayerHost::createMpv()
{
    mpv_.reset(mpv_create());
    if (!mpv_)
    {
        throw std::runtime_error("cannot create mpv");
    }
    // No config, scripts or shortcuts, nothing written to disk, and no file may pull in others.
    static constexpr std::pair<const char*, const char*> kOptions[] = {
        {"config", "no"},
        {"input-default-bindings", "no"},
        {"input-vo-keyboard", "no"},
        {"osd-level", "0"},
        {"vo", "libmpv"},
        {"idle", "yes"},
        {"keep-open", "yes"},
        {"hwdec", kDecoding},
        {"gpu-hwdec-interop", "vaapi"},
        {"save-position-on-quit", "no"},
        {"resume-playback", "no"},
        {"gpu-shader-cache", "no"},
        {"cache-on-disk", "no"},
        {"access-references", "no"},
        {"load-unsafe-playlists", "no"},
        {"ordered-chapters", "no"},
        {"autoload-files", "no"},
        {"directory-mode", "ignore"},
        {"volume-max", "130"},
        // Converting frames on the CPU, when they can't be shared on the GPU: frames are drawn at
        // the video's own size, so this is only colour conversion, and the accurate mode took 26 ms
        // per 1080p frame against 1.4 ms, too slow for 60 fps.
        {"sws-fast", "yes"},
        {"sws-scaler", "fast-bilinear"},
    };
    for (const auto& [name, value] : kOptions)
    {
        if (const int error = mpv_set_option_string(mpv_.get(), name, value); error < 0)
        {
            throw std::runtime_error(std::string("mpv option ") + name + ": " +
                                     mpv_error_string(error));
        }
    }
    mpv_request_log_messages(mpv_.get(), "warn");
    if (const int error = mpv_initialize(mpv_.get()); error < 0)
    {
        throw std::runtime_error(std::string("mpv: ") + mpv_error_string(error));
    }
    mpv_observe_property(mpv_.get(), 0, "time-pos", MPV_FORMAT_DOUBLE);
    mpv_observe_property(mpv_.get(), 0, "duration", MPV_FORMAT_DOUBLE);
    mpv_observe_property(mpv_.get(), 0, "volume", MPV_FORMAT_DOUBLE);
    mpv_observe_property(mpv_.get(), 0, "speed", MPV_FORMAT_DOUBLE);
    mpv_observe_property(mpv_.get(), 0, "pause", MPV_FORMAT_FLAG);
    mpv_observe_property(mpv_.get(), 0, "mute", MPV_FORMAT_FLAG);
    mpv_observe_property(mpv_.get(), 0, "eof-reached", MPV_FORMAT_FLAG);
    mpv_observe_property(mpv_.get(), 0, "hwdec-current", MPV_FORMAT_STRING);
    mpv_observe_property(mpv_.get(), 0, "container-fps", MPV_FORMAT_DOUBLE);
    mpv_observe_property(mpv_.get(), 0, "sid", MPV_FORMAT_STRING);
    mpv_observe_property(mpv_.get(), 0, "aid", MPV_FORMAT_STRING);
    mpv_observe_property(mpv_.get(), 0, "current-tracks/sub/title", MPV_FORMAT_STRING);
    mpv_observe_property(mpv_.get(), 0, "current-tracks/sub/lang", MPV_FORMAT_STRING);
    mpv_observe_property(mpv_.get(), 0, "current-tracks/audio/title", MPV_FORMAT_STRING);
    mpv_observe_property(mpv_.get(), 0, "current-tracks/audio/lang", MPV_FORMAT_STRING);
    mpv_observe_property(mpv_.get(), 0, "video-params/dw", MPV_FORMAT_INT64);
    mpv_observe_property(mpv_.get(), 0, "video-params/dh", MPV_FORMAT_INT64);
    mpv_set_wakeup_callback(
        mpv_.get(),
        [](void* self)
        {
            QMetaObject::invokeMethod(static_cast<PlayerHost*>(self), &PlayerHost::drainEvents,
                                      Qt::QueuedConnection);
        },
        this);
}

void PlayerHost::send(const QString& type, QCborMap fields)
{
    fields[QStringLiteral("type")] = type;
    channel_.send(fields);
}

void PlayerHost::handle(const QCborMap& message)
{
    const QString type = message[QStringLiteral("type")].toString();
    if (type == QLatin1String("start"))
    {
        startRenderer(message);
    }
    else if (type == QLatin1String("resize"))
    {
        resize({static_cast<int>(message[QStringLiteral("width")].toInteger()),
                static_cast<int>(message[QStringLiteral("height")].toInteger())});
    }
    else if (type == QLatin1String("release"))
    {
        const auto index = static_cast<size_t>(message[QStringLiteral("buffer")].toInteger());
        if (message[QStringLiteral("generation")].toInteger() == generation_ &&
            index < busy_.size())
        {
            busy_[index] = false;
            renderIfReady();
        }
    }
    else if (type == QLatin1String("load"))
    {
        load(message);
    }
    else if (type == QLatin1String("command"))
    {
        runCommand(message);
    }
    else if (type == QLatin1String("set"))
    {
        setProperty(message);
    }
    else if (type == QLatin1String("ping"))
    {
        send(QStringLiteral("pong"));
    }
}

void PlayerHost::startRenderer(const QCborMap& message)
{
    renderer_.reset();
    const std::string node = message[QStringLiteral("renderNode")].toByteArray().toStdString();
    QString reason;
    if (!node.empty())
    {
        try
        {
            renderer_ = FrameRenderer::createGpu(mpv_.get(), node);
        }
        catch (const std::exception& error)
        {
            reason = QString::fromLocal8Bit(error.what());
            qWarning("Using the slower shared-memory video path: %s", error.what());
        }
    }
    gpu_ = renderer_ != nullptr;
    if (!gpu_)
    {
        renderer_ = FrameRenderer::createShared(mpv_.get());
    }
    watchRenderer();
    send(QStringLiteral("renderer"),
         {{QStringLiteral("gpu"), gpu_}, {QStringLiteral("reason"), reason}});
    size_ = QSize();
    applySize();
}

void PlayerHost::watchRenderer()
{
    mpv_render_context_set_update_callback(
        renderer_->context(),
        [](void* self)
        {
            QMetaObject::invokeMethod(
                static_cast<PlayerHost*>(self),
                [host = static_cast<PlayerHost*>(self)]
                {
                    if (host->renderer_ && (mpv_render_context_update(host->renderer_->context()) &
                                            MPV_RENDER_UPDATE_FRAME))
                    {
                        host->finishSwitch();
                        host->frameWaiting_ = true;
                        host->renderIfReady();
                    }
                },
                Qt::QueuedConnection);
        },
        this);
}

void PlayerHost::switchToProcessor(const QString& reason)
{
    if (!gpu_)
    {
        return;
    }
    qInfo().noquote() << "The processor prepares the pictures from now on:" << reason
                      << "- until now:" << stats_.text(videoRate_);
    // The video track has to be off while the renderer is replaced, or mpv ends a file without
    // sound. Not waiting for that here: mpv may need this thread for it, which freeing the
    // renderer allows for. The sound plays on meanwhile, and the window keeps the last picture
    // until there is a new one.
    const QByteArray video = propertyText("vid");
    const char* off[] = {"set", "vid", "no", nullptr};
    mpv_command_async(mpv_.get(), 0, off);
    renderer_.reset();
    renderer_ = FrameRenderer::createShared(mpv_.get());
    gpu_ = false;
    switching_ = true;
    switched_ = true;
    stats_ = {};
    updateStats();
    watchRenderer();
    mpv_set_property_string(mpv_.get(), "vid", video.constData());
    send(QStringLiteral("renderer"), {{QStringLiteral("gpu"), false},
                                      {QStringLiteral("cardUnusable"), true},
                                      {QStringLiteral("reason"), reason}});
    size_ = QSize();
    applySize();
}

void PlayerHost::finishSwitch()
{
    if (!switching_)
    {
        return;
    }
    switching_ = false;
    // In case the video really ended meanwhile.
    if (reachedEnd())
    {
        ended_ = true;
        updateStats();
        send(QStringLiteral("property"), {{QStringLiteral("name"), QStringLiteral("eof-reached")},
                                          {QStringLiteral("value"), true}});
    }
}

bool PlayerHost::reachedEnd() const
{
    int ended = 0;
    return mpv_get_property(mpv_.get(), "eof-reached", MPV_FORMAT_FLAG, &ended) >= 0 && ended != 0;
}

QByteArray PlayerHost::propertyText(const char* name) const
{
    struct Deleter
    {
        void operator()(char* text) const
        {
            mpv_free(text);
        }
    };
    const std::unique_ptr<char, Deleter> text(mpv_get_property_string(mpv_.get(), name));
    return QByteArray(text.get());
}

void PlayerHost::resize(QSize size)
{
    requested_ = size.boundedTo(QSize(7680, 4320));
    applySize();
}

QSize PlayerHost::drawSize() const
{
    if (requested_.isEmpty() || video_.isEmpty())
    {
        return requested_;
    }
    // How much mpv would enlarge the video to fit the window. Enlarging is left to the UI.
    const double enlarge = std::min(double(requested_.width()) / video_.width(),
                                    double(requested_.height()) / video_.height());
    if (enlarge <= 1.0)
    {
        return requested_;
    }
    return QSize(std::max(1, int(std::lround(requested_.width() / enlarge))),
                 std::max(1, int(std::lround(requested_.height() / enlarge))));
}

void PlayerHost::applySize()
{
    const QSize size = drawSize();
    if (size.isEmpty() || size == size_ || !renderer_)
    {
        return;
    }
    std::vector<FrameRenderer::BufferInfo> buffers;
    try
    {
        if (gpu_ && ++bufferSets_ == failingBuffers_)
        {
            throw std::runtime_error("the graphics card fails for a test");
        }
        buffers = renderer_->resize(size);
    }
    catch (const std::exception& error)
    {
        if (!gpu_)
        {
            throw; // nothing left to try
        }
        switchToProcessor(QString::fromLocal8Bit(error.what())); // which comes back here
        return;
    }
    size_ = size;
    ++generation_;
    busy_.fill(false);
    blockedSince_ = -1;
    stats_.disturb(clock_.nsecsElapsed());
    for (size_t i = 0; i < buffers.size(); ++i)
    {
        QCborMap message = buffers[i].description;
        message[QStringLiteral("type")] = QStringLiteral("buffer");
        message[QStringLiteral("generation")] = generation_;
        message[QStringLiteral("buffer")] = static_cast<qint64>(i);
        message[QStringLiteral("width")] = size.width();
        message[QStringLiteral("height")] = size.height();
        channel_.send(message, std::move(buffers[i].fds));
    }
    frameWaiting_ = true;
    renderIfReady();
}

void PlayerHost::renderIfReady()
{
    const auto free = std::find(busy_.begin(), busy_.end(), false);
    if (!renderer_ || size_.isEmpty() || !frameWaiting_ || switching_)
    {
        return;
    }
    const qint64 now = clock_.nsecsElapsed();
    if (free == busy_.end())
    {
        if (blockedSince_ < 0)
        {
            blockedSince_ = now;
        }
        return;
    }
    const qint64 waited = blockedSince_ < 0 ? 0 : now - blockedSince_;
    blockedSince_ = -1;
    const auto index = static_cast<int>(free - busy_.begin());
    frameWaiting_ = false;
    PlaybackStats::Drawing drawing = renderer_->render(index);
    if (gpu_ && slowCardMs_ > 0)
    {
        QThread::msleep(static_cast<unsigned long>(slowCardMs_));
        drawing.finishNs += slowCardMs_ * qint64(1'000'000);
    }
    if (!stats_.addFrame(now, drawing, waited))
    {
        pace_.reset();
    }
    else if (gpu_ && pace_.tooSlow(drawing.prepareNs + drawing.finishNs, videoRate_))
    {
        QMetaObject::invokeMethod(
            this,
            [this]
            {
                switchToProcessor(QStringLiteral("the graphics card is too slow"));
            },
            Qt::QueuedConnection);
    }
    drawn_ = true;
    *free = true;
    send(QStringLiteral("frame"),
         {{QStringLiteral("generation"), generation_}, {QStringLiteral("buffer"), index}});
}

void PlayerHost::load(const QCborMap& message)
{
    // Only absolute local paths, so mpv can never read this as a URL.
    const QByteArray path = message[QStringLiteral("path")].toByteArray();
    if (!path.startsWith('/'))
    {
        send(QStringLiteral("ended"),
             {{QStringLiteral("error"), QStringLiteral("not a local file")}});
        return;
    }
    const QByteArray start =
        QByteArray::number(message[QStringLiteral("start")].toDouble(), 'f', 3);
    mpv_set_property_string(mpv_.get(), "start", start.constData());
    mpv_set_property_string(mpv_.get(), "hwdec", kDecoding);
    decodingExplained_ = false;
    const char* command[] = {"loadfile", path.constData(), "replace", nullptr};
    mpv_command_async(mpv_.get(), 0, command);
}

void PlayerHost::sendStats()
{
    // The app logs the last of these when playback closes. This process is stopped without
    // warning, so it can't log them itself.
    if (!drawn_)
    {
        return;
    }
    std::int64_t dropped = 0;
    std::int64_t decoderDropped = 0;
    mpv_get_property(mpv_.get(), "frame-drop-count", MPV_FORMAT_INT64, &dropped);
    mpv_get_property(mpv_.get(), "decoder-frame-drop-count", MPV_FORMAT_INT64, &decoderDropped);
    const QString text =
        QStringLiteral("%1; %2x%3 drawn at %4x%5; since %6, dropped %7 frames while "
                       "showing and %8 while decoding")
            .arg(stats_.text(videoRate_))
            .arg(video_.width())
            .arg(video_.height())
            .arg(size_.width())
            .arg(size_.height())
            .arg(switched_ ? QStringLiteral("the switch") : QStringLiteral("it was opened"))
            .arg(dropped)
            .arg(decoderDropped);
    send(QStringLiteral("property"), {{QStringLiteral("name"), QStringLiteral("fezbeky-stats")},
                                      {QStringLiteral("value"), text}});
}

void PlayerHost::updateStats()
{
    stats_.setPlaying(!paused_ && !ended_ && !seeking_ && speed_ == 1, clock_.nsecsElapsed());
}

void PlayerHost::explainDecoding()
{
    if (!decodingExplained_ && propertyText("hwdec-current") == "no")
    {
        decodingExplained_ = true;
        qInfo("The graphics card can't decode this video, so the processor does it. This is "
              "normal on some cards.");
    }
}

void PlayerHost::decodeOnProcessor()
{
    if (decodingExplained_)
    {
        return;
    }
    decodingExplained_ = true;
    qInfo("The graphics card stopped decoding this video, so the processor does it from now on.");
    // By itself mpv would try the card in another way, and show nothing until the next complete
    // picture in the file, which can be many seconds away. Changing this option makes it start
    // again from the current position. Not waiting for that: mpv may need this thread for it.
    const char* command[] = {"set", "hwdec", "no", nullptr};
    mpv_command_async(mpv_.get(), 0, command);
}

bool PlayerHost::allowed(const std::vector<QByteArray>& words)
{
    // Only playback commands. mpv can also run programs and open URLs, which a message from the
    // app must never be able to ask for.
    static const QSet<QByteArray> kCommands = {"seek",  "frame-step", "frame-back-step",
                                               "cycle", "set",        "add"};
    static const QSet<QByteArray> kProperties = {"pause", "volume", "mute", "speed", "sid", "aid"};
    if (words.empty() || !kCommands.contains(words.front()))
    {
        return false;
    }
    const QByteArray& command = words.front();
    if (command == "cycle" || command == "set" || command == "add")
    {
        return words.size() >= 2 && kProperties.contains(words[1]);
    }
    return true;
}

void PlayerHost::runCommand(const QCborMap& message)
{
    std::vector<QByteArray> words;
    for (const QCborValue word : message[QStringLiteral("args")].toArray())
    {
        words.push_back(word.toString().toUtf8());
    }
    if (!allowed(words))
    {
        qWarning("Refused player command %s", words.empty() ? "" : words.front().constData());
        return;
    }
    std::vector<const char*> raw;
    for (const QByteArray& word : words)
    {
        raw.push_back(word.constData());
    }
    raw.push_back(nullptr);
    mpv_command_async(mpv_.get(), 0, raw.data());
}

void PlayerHost::setProperty(const QCborMap& message)
{
    const QByteArray name = message[QStringLiteral("name")].toString().toUtf8();
    const QByteArray value = message[QStringLiteral("value")].toString().toUtf8();
    if (!allowed({"set", name}))
    {
        qWarning("Refused player property %s", name.constData());
        return;
    }
    mpv_set_property_string(mpv_.get(), name.constData(), value.constData());
}

void PlayerHost::drainEvents()
{
    while (true)
    {
        const mpv_event* event = mpv_wait_event(mpv_.get(), 0);
        switch (event->event_id)
        {
        case MPV_EVENT_NONE:
            return;
        case MPV_EVENT_SHUTDOWN:
            QCoreApplication::quit();
            return;
        case MPV_EVENT_FILE_LOADED:
            stats_ = {};
            drawn_ = false;
            switched_ = false;
            updateStats();
            send(QStringLiteral("loaded"));
            break;
        case MPV_EVENT_SEEK:
        case MPV_EVENT_PLAYBACK_RESTART:
            seeking_ = event->event_id == MPV_EVENT_SEEK;
            stats_.disturb(clock_.nsecsElapsed());
            updateStats();
            break;
        case MPV_EVENT_END_FILE:
        {
            const auto* end = static_cast<mpv_event_end_file*>(event->data);
            if (end->reason == MPV_END_FILE_REASON_ERROR)
            {
                send(QStringLiteral("ended"),
                     {{QStringLiteral("error"), QString::fromUtf8(mpv_error_string(end->error))}});
            }
            break;
        }
        case MPV_EVENT_LOG_MESSAGE:
        {
            const auto* log = static_cast<mpv_event_log_message*>(event->data);
            qWarning().noquote() << "mpv" << log->prefix << QByteArray(log->text).trimmed();
            if (std::strstr(log->text, "Failed setup for format"))
            {
                decodingTimer_.start(); // after the last of several, when mpv has chosen
            }
            else if (std::strstr(log->text, "Attempting next decoding method after failure"))
            {
                decodeOnProcessor();
            }
            break;
        }
        case MPV_EVENT_PROPERTY_CHANGE:
        {
            const auto* property = static_cast<mpv_event_property*>(event->data);
            QCborValue value;
            if (property->format == MPV_FORMAT_DOUBLE)
            {
                const double number = *static_cast<double*>(property->data);
                if (qstrcmp(property->name, "container-fps") == 0)
                {
                    videoRate_ = number;
                    break; // only used here
                }
                if (qstrcmp(property->name, "speed") == 0)
                {
                    speed_ = number;
                    updateStats();
                }
                value = number;
            }
            else if (property->format == MPV_FORMAT_FLAG)
            {
                const bool on = *static_cast<int*>(property->data) != 0;
                if (qstrcmp(property->name, "pause") == 0)
                {
                    paused_ = on;
                    updateStats();
                }
                else if (qstrcmp(property->name, "eof-reached") == 0)
                {
                    // A video without sound seems to have ended while its picture is off.
                    if (on && (switching_ || !reachedEnd()))
                    {
                        break;
                    }
                    ended_ = on;
                    updateStats();
                }
                value = on;
            }
            else if (property->format == MPV_FORMAT_INT64)
            {
                const auto number = static_cast<int>(*static_cast<std::int64_t*>(property->data));
                if (qstrcmp(property->name, "video-params/dw") == 0)
                {
                    video_.setWidth(number);
                }
                else
                {
                    video_.setHeight(number);
                }
                applySize();
                break; // only used here
            }
            else if (property->format == MPV_FORMAT_STRING)
            {
                value = QString::fromUtf8(*static_cast<char**>(property->data));
            }
            send(QStringLiteral("property"),
                 {{QStringLiteral("name"), QString::fromUtf8(property->name)},
                  {QStringLiteral("value"), value}});
            break;
        }
        default:
            break;
        }
    }
}

} // namespace fezbeky
