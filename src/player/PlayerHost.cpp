// SPDX-License-Identifier: MIT
#include "player/PlayerHost.hpp"

#include "player/MpvProperty.hpp"

#include <QCoreApplication>
#include <QDebug>
#include <QSet>

#include <cstring>
#include <stdexcept>
#include <utility>

namespace fezbeky
{

using namespace Qt::StringLiterals;

// On the graphics card if it can, with the methods mpv trusts.
static constexpr const char* kDecoding = "auto-safe";

PlayerHost::PlayerHost(UniqueFd socket, QObject* parent)
    : QObject(parent), channel_(std::move(socket)), mpv_(createMpv()),
      output_(mpv_.get(),
              [this](const PlayerProtocol::ToWindow& message, MessageChannel::Fds fds)
              {
                  send(message, std::move(fds));
              })
{
    mpv_set_wakeup_callback(
        mpv_.get(),
        [](void* self)
        {
            QMetaObject::invokeMethod(static_cast<PlayerHost*>(self), &PlayerHost::drainEvents,
                                      Qt::QueuedConnection);
        },
        this);
    connect(&output_, &VideoOutput::switchFinished, this, &PlayerHost::askWhetherEnded);
    connect(&channel_, &MessageChannel::received, this, &PlayerHost::receive);
    connect(&statsTimer_, &QTimer::timeout, this, &PlayerHost::sendStatistics);
    statsTimer_.start(2000);
    decodingTimer_.setSingleShot(true);
    decodingTimer_.setInterval(500);
    connect(&decodingTimer_, &QTimer::timeout, this, &PlayerHost::explainDecoding);
    // The UI has gone, so there is nobody left to play for.
    connect(&channel_, &MessageChannel::closed, this, &QCoreApplication::quit);
    send(PlayerProtocol::Hello{MessageChannel::kVersion});
}

PlayerHost::Mpv PlayerHost::createMpv()
{
    Mpv mpv(mpv_create());
    if (!mpv)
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
        {"reset-on-next-file", "speed"},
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
        if (const int error = mpv_set_option_string(mpv.get(), name, value); error < 0)
        {
            throw std::runtime_error(std::string("mpv option ") + name + ": " +
                                     mpv_error_string(error));
        }
    }
    mpv_request_log_messages(mpv.get(), "warn");
    if (const int error = mpv_initialize(mpv.get()); error < 0)
    {
        throw std::runtime_error(std::string("mpv: ") + mpv_error_string(error));
    }
    mpv_observe_property(mpv.get(), 0, "time-pos", MPV_FORMAT_DOUBLE);
    mpv_observe_property(mpv.get(), 0, "duration", MPV_FORMAT_DOUBLE);
    mpv_observe_property(mpv.get(), 0, "volume", MPV_FORMAT_DOUBLE);
    mpv_observe_property(mpv.get(), 0, "speed", MPV_FORMAT_DOUBLE);
    mpv_observe_property(mpv.get(), 0, "pause", MPV_FORMAT_FLAG);
    mpv_observe_property(mpv.get(), 0, "mute", MPV_FORMAT_FLAG);
    mpv_observe_property(mpv.get(), 0, "eof-reached", MPV_FORMAT_FLAG);
    mpv_observe_property(mpv.get(), 0, "hwdec-current", MPV_FORMAT_STRING);
    mpv_observe_property(mpv.get(), 0, "container-fps", MPV_FORMAT_DOUBLE);
    mpv_observe_property(mpv.get(), 0, "track-list", MPV_FORMAT_NODE);
    mpv_observe_property(mpv.get(), 0, "sid", MPV_FORMAT_STRING);
    mpv_observe_property(mpv.get(), 0, "aid", MPV_FORMAT_STRING);
    mpv_observe_property(mpv.get(), 0, "current-tracks/sub/title", MPV_FORMAT_STRING);
    mpv_observe_property(mpv.get(), 0, "current-tracks/sub/lang", MPV_FORMAT_STRING);
    mpv_observe_property(mpv.get(), 0, "current-tracks/audio/title", MPV_FORMAT_STRING);
    mpv_observe_property(mpv.get(), 0, "current-tracks/audio/lang", MPV_FORMAT_STRING);
    mpv_observe_property(mpv.get(), 0, "video-params/dw", MPV_FORMAT_INT64);
    mpv_observe_property(mpv.get(), 0, "video-params/dh", MPV_FORMAT_INT64);
    return mpv;
}

void PlayerHost::send(const PlayerProtocol::ToWindow& message, MessageChannel::Fds fds)
{
    channel_.send(PlayerProtocol::encode(message), std::move(fds));
}

void PlayerHost::receive(const QCborMap& map)
{
    const std::optional<PlayerProtocol::ToPlayer> received = PlayerProtocol::decodeToPlayer(map);
    if (!received)
    {
        qWarning("The window sent an unknown message");
        return;
    }
    std::visit(
        [this](const auto& message)
        {
            handle(message);
        },
        *received);
}

void PlayerHost::handle(const PlayerProtocol::Ping&)
{
    send(PlayerProtocol::Pong{});
}

void PlayerHost::ask(Question question)
{
    const auto number = static_cast<std::uint64_t>(question);
    switch (question)
    {
    case Question::End:
        mpv_get_property_async(mpv_.get(), number, "eof-reached", MPV_FORMAT_FLAG);
        break;
    case Question::Duration:
        mpv_get_property_async(mpv_.get(), number, "duration", MPV_FORMAT_DOUBLE);
        break;
    case Question::Tracks:
        mpv_get_property_async(mpv_.get(), number, "track-list", MPV_FORMAT_NODE);
        break;
    case Question::FrameRate:
        mpv_get_property_async(mpv_.get(), number, "container-fps", MPV_FORMAT_DOUBLE);
        break;
    }
}

void PlayerHost::answered(const mpv_event& reply)
{
    const void* value =
        reply.error < 0 ? nullptr : static_cast<const mpv_event_property*>(reply.data)->data;
    switch (static_cast<Question>(reply.reply_userdata))
    {
    case Question::End:
        endAnswered(value && *static_cast<const int*>(value) != 0);
        break;
    case Question::Duration:
        if (value)
        {
            send(PlayerProtocol::PropertyChanged{QStringLiteral("duration"),
                                                 *static_cast<const double*>(value)});
        }
        break;
    case Question::Tracks:
        if (value)
        {
            tracksChanged(*static_cast<const mpv_node*>(value));
        }
        break;
    case Question::FrameRate:
        output_.setVideoRate(value ? *static_cast<const double*>(value) : 0);
        break;
    }
}

void PlayerHost::askWhetherEnded()
{
    askingEnd_ = true;
    ask(Question::End);
}

void PlayerHost::endAnswered(bool ended)
{
    // Meanwhile the video may play again, or a switch may have begun, after which mpv is asked
    // again.
    if (!askingEnd_ || output_.isSwitching())
    {
        return;
    }
    askingEnd_ = false;
    if (ended)
    {
        ended_ = true;
        updatePlaying();
        send(PlayerProtocol::PropertyChanged{QStringLiteral("eof-reached"), true});
    }
}

void PlayerHost::handle(const PlayerProtocol::Start& message)
{
    output_.start(message.renderNode.toStdString());
}

void PlayerHost::handle(const PlayerProtocol::Resize& message)
{
    output_.setWindowSize(message.size);
}

void PlayerHost::handle(const PlayerProtocol::ReleaseBuffer& message)
{
    output_.release(message.generation, message.index);
}

void PlayerHost::handle(const PlayerProtocol::BufferUnusable& message)
{
    output_.reject(message.generation, message.reason);
}

void PlayerHost::handle(const PlayerProtocol::Load& message)
{
    // Only absolute local paths, so mpv can never read this as a URL.
    if (!message.path.startsWith('/'))
    {
        send(PlayerProtocol::Failed{QStringLiteral("not a local file")});
        return;
    }
    const QByteArray start = QByteArray::number(message.startSeconds, 'f', 3);
    mpv_set_property_string(mpv_.get(), "start", start.constData());
    mpv_set_property_string(mpv_.get(), "hwdec", kDecoding);
    decodingExplained_ = false;
    output_.openFile();
    const char* command[] = {"loadfile", message.path.constData(), "replace", nullptr};
    mpv_command_async(mpv_.get(), 0, command);
}

void PlayerHost::sendStatistics()
{
    // The app logs the last of these when playback closes. This process is stopped without
    // warning, so it can't log them itself.
    if (const QString text = output_.statistics(); !text.isEmpty())
    {
        send(PlayerProtocol::PropertyChanged{QStringLiteral("fezbeky-stats"), text});
    }
}

void PlayerHost::updatePlaying()
{
    output_.setPlaying(!paused_ && !ended_ && !seeking_ && speed_ == 1);
}

void PlayerHost::explainDecoding()
{
    if (!decodingExplained_ && MpvProperty::text(mpv_.get(), "hwdec-current") == "no")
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

void PlayerHost::handle(const PlayerProtocol::Command& message)
{
    std::vector<QByteArray> words;
    for (const QString& word : message.words)
    {
        words.push_back(word.toUtf8());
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

void PlayerHost::handle(const PlayerProtocol::SetProperty& message)
{
    const QByteArray name = message.name.toUtf8();
    const QByteArray value = message.value.toUtf8();
    if (!allowed({"set", name}))
    {
        qWarning("Refused player property %s", name.constData());
        return;
    }
    // Not waiting for mpv: at the start of a video it waits for this thread to draw the first
    // picture. Each waited for the other, for 0.2 seconds.
    const char* text = value.constData();
    mpv_set_property_async(mpv_.get(), 0, name.constData(), MPV_FORMAT_STRING,
                           static_cast<void*>(&text));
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
            fileLoaded();
            break;
        case MPV_EVENT_SEEK:
            seekingChanged(true);
            break;
        case MPV_EVENT_PLAYBACK_RESTART:
            seekingChanged(false);
            break;
        case MPV_EVENT_END_FILE:
            fileEnded(*static_cast<const mpv_event_end_file*>(event->data));
            break;
        case MPV_EVENT_LOG_MESSAGE:
            logged(*static_cast<const mpv_event_log_message*>(event->data));
            break;
        case MPV_EVENT_GET_PROPERTY_REPLY:
            answered(*event);
            break;
        case MPV_EVENT_PROPERTY_CHANGE:
            propertyChanged(*static_cast<const mpv_event_property*>(event->data));
            break;
        default:
            break;
        }
    }
}

void PlayerHost::fileLoaded()
{
    output_.startFile();
    output_.setVideoRate(0); // not the one of the file before
    send(PlayerProtocol::Loaded{});
    // mpv doesn't always report these if they were the same for the file before.
    ask(Question::FrameRate);
    ask(Question::Duration);
    ask(Question::Tracks);
}

void PlayerHost::seekingChanged(bool seeking)
{
    seeking_ = seeking;
    output_.disturb();
    updatePlaying();
}

void PlayerHost::fileEnded(const mpv_event_end_file& end)
{
    if (end.reason == MPV_END_FILE_REASON_ERROR)
    {
        send(PlayerProtocol::Failed{QString::fromUtf8(mpv_error_string(end.error))});
    }
}

void PlayerHost::logged(const mpv_event_log_message& message)
{
    qWarning().noquote() << "mpv" << message.prefix << QByteArray(message.text).trimmed();
    if (std::strstr(message.text, "Failed setup for format"))
    {
        decodingTimer_.start(); // after the last of several, when mpv has chosen
    }
    else if (std::strstr(message.text, "Attempting next decoding method after failure"))
    {
        decodeOnProcessor();
    }
}

void PlayerHost::propertyChanged(const mpv_event_property& property)
{
    const QLatin1StringView name(property.name);
    switch (property.format)
    {
    case MPV_FORMAT_DOUBLE:
        numberChanged(name, *static_cast<const double*>(property.data));
        break;
    case MPV_FORMAT_FLAG:
        flagChanged(name, *static_cast<const int*>(property.data) != 0);
        break;
    case MPV_FORMAT_INT64:
        videoSizeChanged(name, *static_cast<const std::int64_t*>(property.data));
        break;
    case MPV_FORMAT_STRING:
        send(PlayerProtocol::PropertyChanged{
            name, QString::fromUtf8(*static_cast<char* const*>(property.data))});
        break;
    case MPV_FORMAT_NODE:
        tracksChanged(*static_cast<const mpv_node*>(property.data));
        break;
    default: // it has no value now
        send(PlayerProtocol::PropertyChanged{name, {}});
        break;
    }
}

void PlayerHost::tracksChanged(const mpv_node& tracks)
{
    // The window only needs to know how many there are.
    qint64 subtitles = 0;
    qint64 audio = 0;
    if (tracks.format == MPV_FORMAT_NODE_ARRAY)
    {
        const mpv_node_list& list = *tracks.u.list;
        for (int i = 0; i < list.num; ++i)
        {
            const QByteArray type = MpvProperty::field(list.values[i], "type");
            subtitles += type == "sub" ? 1 : 0;
            audio += type == "audio" ? 1 : 0;
        }
    }
    send(PlayerProtocol::PropertyChanged{QStringLiteral("fezbeky-subtitle-tracks"), subtitles});
    send(PlayerProtocol::PropertyChanged{QStringLiteral("fezbeky-audio-tracks"), audio});
}

void PlayerHost::numberChanged(QLatin1StringView name, double value)
{
    if (name == "container-fps"_L1)
    {
        output_.setVideoRate(value);
        return; // only used here
    }
    if (name == "speed"_L1)
    {
        speed_ = value;
        updatePlaying();
    }
    send(PlayerProtocol::PropertyChanged{name, value});
}

void PlayerHost::flagChanged(QLatin1StringView name, bool on)
{
    if (name == "pause"_L1)
    {
        paused_ = on;
        updatePlaying();
    }
    else if (name == "eof-reached"_L1)
    {
        if (on)
        {
            // Told to the window once mpv has confirmed it. A video without sound seems to have
            // ended while its picture is off for the switch to the processor.
            if (!output_.isSwitching())
            {
                askWhetherEnded();
            }
            return;
        }
        askingEnd_ = false;
        ended_ = false;
        updatePlaying();
    }
    send(PlayerProtocol::PropertyChanged{name, on});
}

void PlayerHost::videoSizeChanged(QLatin1StringView name, std::int64_t value)
{
    if (name == "video-params/dw"_L1)
    {
        videoSize_.setWidth(static_cast<int>(value));
    }
    else
    {
        videoSize_.setHeight(static_cast<int>(value));
    }
    output_.setVideoSize(videoSize_);
}

} // namespace fezbeky
