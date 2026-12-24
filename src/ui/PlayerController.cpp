// SPDX-License-Identifier: MIT
#include "ui/PlayerController.hpp"

#include "core/AppSettings.hpp"
#include "core/PictureStrip.hpp"

#include <QDateTime>
#include <QDebug>
#include <QFile>

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>

namespace fezbeky
{

namespace
{

class Clock
{
public:
    static QString text(double seconds)
    {
        const auto total = static_cast<qint64>(std::max(0.0, seconds));
        const qint64 h = total / 3600;
        const qint64 m = total / 60 % 60;
        const qint64 s = total % 60;
        return h > 0 ? QStringLiteral("%1:%2:%3")
                           .arg(h)
                           .arg(m, 2, 10, QChar(u'0'))
                           .arg(s, 2, 10, QChar(u'0'))
                     : QStringLiteral("%1:%2").arg(m).arg(s, 2, 10, QChar(u'0'));
    }
};

constexpr std::array<double, 9> kSpeeds = {0.25, 0.5, 0.75, 1.0, 1.25, 1.5, 2.0, 3.0, 4.0};

} // namespace

PlayerController::PlayerController(QString playerProgram, AppSettings* settings, QObject* parent)
    : QObject(parent), supervisor_(std::move(playerProgram)), settings_(settings)
{
    seekSettle_.setSingleShot(true);
    seekSettle_.setInterval(1500);
    connect(&seekSettle_, &QTimer::timeout, this,
            [this]
            {
                seekTarget_.reset();
            });
    connect(&supervisor_, &PlayerSupervisor::failed, this,
            [this](PlayerSupervisor::Failure failure, const QString& detail)
            {
                qWarning().noquote() << "Playback failed:" << failure << detail << "-"
                                     << QFile::decodeName(file_.c_str());
                loaded_ = false;
                ended_ = false;
                emit stateChanged();
                setProblem(problemText(failure));
            });
    connect(&supervisor_, &PlayerSupervisor::rendererChosen, this,
            [](bool gpu, const QString& reason)
            {
                qInfo() << "Video path:" << (gpu ? "shared GPU buffers" : "shared memory")
                        << reason;
            });
    connect(&supervisor_, &PlayerSupervisor::cardFailed, this,
            [this]
            {
                settings_->rememberUnusableCard(card_);
            });
    connect(&supervisor_, &PlayerSupervisor::loaded, this,
            [this]
            {
                loaded_ = true;
                applyAudioSettings();
            });
    connect(&supervisor_, &PlayerSupervisor::propertyChanged, this,
            [this](const QString& name, const QVariant& value)
            {
                if (name == u"fezbeky-stats")
                {
                    playbackStats_ = value.toString();
                }
                else if (name == u"pause")
                {
                    playing_ = !value.toBool();
                    emit stateChanged();
                }
                else if (name == u"eof-reached")
                {
                    ended_ = value.toBool();
                    emit stateChanged();
                }
                else if (name == u"time-pos")
                {
                    setPosition(value.toDouble());
                }
                else if (name == u"duration")
                {
                    duration_ = value.toDouble();
                    emit stateChanged();
                }
                else if (name == u"speed")
                {
                    speed_ = value.toDouble();
                    emit stateChanged();
                }
                else if (name == u"volume" || name == u"mute")
                {
                    emit stateChanged();
                }
                else if (name == u"fezbeky-subtitle-tracks")
                {
                    subtitleTracks_ = value.toInt();
                }
                else if (name == u"fezbeky-audio-tracks")
                {
                    audioTracks_ = value.toInt();
                }
                else if (name == u"hwdec-current")
                {
                    qInfo() << "Hardware decoding:" << value.toString();
                }
                else if (name.startsWith(u"current-tracks/") || name == u"sid" || name == u"aid")
                {
                    tracks_.insert(name, value.toString());
                    if (!pendingTrackNotice_.isEmpty() && (name == u"sid" || name == u"aid"))
                    {
                        // Wait for the title and language of the new track to arrive too.
                        QTimer::singleShot(150, this,
                                           [this]
                                           {
                                               if (!pendingTrackNotice_.isEmpty())
                                               {
                                                   emit notice(trackText(pendingTrackNotice_),
                                                               false);
                                                   pendingTrackNotice_.clear();
                                               }
                                           });
                    }
                }
            });
}

PlayerController::~PlayerController()
{
    reportStopped();
    supervisor_.stop();
}

PlayerSupervisor* PlayerController::player()
{
    return &supervisor_;
}

QString PlayerController::fileName() const
{
    return QFile::decodeName(QByteArray::fromStdString(file_.filename().native()));
}

QString PlayerController::problem() const
{
    return problem_;
}

bool PlayerController::isPlaying() const
{
    return playing_;
}

bool PlayerController::hasEnded() const
{
    return ended_;
}

bool PlayerController::needsQuiet() const
{
    return !file_.empty() && problem_.isEmpty() && (!loaded_ || (playing_ && !ended_));
}

double PlayerController::position() const
{
    return position_;
}

double PlayerController::duration() const
{
    return duration_;
}

int PlayerController::volume() const
{
    return settings_->volume();
}

bool PlayerController::isMuted() const
{
    return settings_->muted();
}

double PlayerController::speed() const
{
    return speed_;
}

QList<double> PlayerController::speeds()
{
    return {kSpeeds.begin(), kSpeeds.end()};
}

int PlayerController::maxVolume() const
{
    return settings_->allowLoudVolume() ? 130 : 100;
}

QString PlayerController::previewPath() const
{
    return preview_ ? QFile::decodeName(file_.c_str()) : QString();
}

void PlayerController::open(const std::filesystem::path& file, std::int64_t videoId,
                            double startSeconds)
{
    load(file, videoId, startSeconds, false);
}

void PlayerController::preview(const std::filesystem::path& file, std::int64_t videoId)
{
    load(file, videoId, 0, true);
}

void PlayerController::load(const std::filesystem::path& file, std::int64_t videoId,
                            double startSeconds, bool preview)
{
    reportStopped();
    file_ = file;
    preview_ = preview;
    videoId_ = videoId;
    startSeconds_ = startSeconds;
    stripTimes_.clear();
    setPosition(startSeconds);
    duration_ = 0;
    speed_ = 1;
    loaded_ = false;
    ended_ = false;
    seekTarget_.reset();
    // Found on 2026-12-24: a message still waiting for its track appeared in the next video.
    pendingTrackNotice_.clear();
    subtitleTracks_.reset();
    audioTracks_.reset();
    emit fileChanged();
    emit stateChanged();
    loadStrip();
    start();
}

void PlayerController::videoReady(const QByteArray& renderNode, const QByteArray& card)
{
    card_ = card;
    const bool unusable = !renderNode.isEmpty() && settings_->isUnusableCard(card);
    if (unusable)
    {
        qInfo("The processor prepares the pictures: this graphics card couldn't lately");
    }
    supervisor_.setRenderNode(unusable ? QByteArray() : renderNode);
    videoReady_ = true;
    start();
}

void PlayerController::retry()
{
    startSeconds_ = position_;
    start();
}

void PlayerController::close()
{
    reportStopped();
    file_.clear();
    preview_ = false;
    videoId_ = 0;
    loaded_ = false;
    supervisor_.stop();
    setProblem({});
    emit fileChanged();
}

void PlayerController::reportStopped()
{
    if (!playbackStats_.isEmpty())
    {
        qInfo().noquote() << "Playback:" << playbackStats_;
        playbackStats_.clear();
    }
    if (videoId_ != 0 && loaded_ && !preview_)
    {
        emit stopped(videoId_, position_, duration_);
    }
}

void PlayerController::start()
{
    setProblem({});
    if (videoReady_ && !file_.empty())
    {
        supervisor_.load(file_, startSeconds_);
    }
}

void PlayerController::applyAudioSettings()
{
    supervisor_.setProperty(QStringLiteral("volume"), QString::number(volume()));
    supervisor_.setProperty(QStringLiteral("mute"),
                            isMuted() ? QStringLiteral("yes") : QStringLiteral("no"));
}

void PlayerController::togglePause()
{
    if (ended_)
    {
        // mpv paused itself at the end, and only plays on once it is somewhere else.
        sendSeek(0, true);
        supervisor_.command({QStringLiteral("set"), QStringLiteral("pause"), QStringLiteral("no")});
        return;
    }
    supervisor_.command({QStringLiteral("cycle"), QStringLiteral("pause")});
}

void PlayerController::sendSeek(double target, bool exact)
{
    const double end = duration_ > 0 ? std::max(0.0, duration_ - kEndMargin) : target;
    target = std::clamp(target, 0.0, end);
    seekTarget_ = target;
    seekSettle_.start();
    setPosition(target);
    if (ended_)
    {
        ended_ = false;
        emit stateChanged();
    }
    supervisor_.command(
        {QStringLiteral("seek"), QString::number(target, 'f', 3),
         exact ? QStringLiteral("absolute+exact") : QStringLiteral("absolute+keyframes")});
    emit notice(Clock::text(target) + QStringLiteral(" / ") + Clock::text(duration_), true);
}

void PlayerController::seekRelative(double seconds, bool exact, bool repeat)
{
    if (!loaded_)
    {
        return;
    }
    const double from = seekTarget_.value_or(position_);
    // Held keys skip ahead quickly on keyframes; finishSeek lands exactly.
    sendSeek(from + seconds, exact && !repeat);
}

void PlayerController::finishSeek()
{
    if (seekTarget_)
    {
        sendSeek(*seekTarget_, true);
    }
}

void PlayerController::seekPercent(double percent)
{
    if (loaded_ && duration_ > 0)
    {
        sendSeek(duration_ * std::clamp(percent, 0.0, 100.0) / 100.0, true);
    }
}

void PlayerController::seekTo(double seconds, bool exact)
{
    if (loaded_)
    {
        sendSeek(seconds, exact);
    }
}

void PlayerController::setVolume(int volume)
{
    volume = std::clamp(volume, 0, maxVolume());
    settings_->setVolume(volume);
    if (isMuted() && volume > 0)
    {
        settings_->setMuted(false);
    }
    applyAudioSettings();
    emit stateChanged();
    emit notice(isMuted() ? tr("Muted") : tr("Volume %1%").arg(volume), false);
}

void PlayerController::changeVolume(int delta)
{
    setVolume(volume() + delta);
}

void PlayerController::toggleMute()
{
    settings_->setMuted(!isMuted());
    applyAudioSettings();
    emit stateChanged();
    emit notice(isMuted() ? tr("Muted") : tr("Volume %1%").arg(volume()), false);
}

void PlayerController::frameStep(int direction)
{
    if (!loaded_)
    {
        return;
    }
    if (playing_)
    {
        supervisor_.command(
            {QStringLiteral("set"), QStringLiteral("pause"), QStringLiteral("yes")});
    }
    supervisor_.command(
        {direction < 0 ? QStringLiteral("frame-back-step") : QStringLiteral("frame-step")});
}

void PlayerController::changeSpeed(int direction)
{
    auto current = std::find_if(kSpeeds.begin(), kSpeeds.end(),
                                [this](double speed)
                                {
                                    return std::abs(speed - speed_) < 0.01;
                                });
    std::ptrdiff_t index = current == kSpeeds.end() ? 3 : current - kSpeeds.begin();
    index = std::clamp<std::ptrdiff_t>(index + direction, 0,
                                       static_cast<std::ptrdiff_t>(kSpeeds.size()) - 1);
    setSpeed(kSpeeds[static_cast<std::size_t>(index)]);
}

void PlayerController::setSpeed(double speed)
{
    speed = std::clamp(speed, kSpeeds.front(), kSpeeds.back());
    supervisor_.command({QStringLiteral("set"), QStringLiteral("speed"), QString::number(speed)});
    emit notice(tr("Speed %1×").arg(speed), false);
}

void PlayerController::cycleSubtitles()
{
    if (!loaded_)
    {
        return;
    }
    if (subtitleTracks_ == 0)
    {
        // Nothing changes then, so mpv would never report a new track to tell about.
        emit notice(tr("No subtitles"), false);
        return;
    }
    pendingTrackNotice_ = QStringLiteral("sub");
    supervisor_.command({QStringLiteral("cycle"), QStringLiteral("sid")});
}

void PlayerController::cycleAudio()
{
    if (!loaded_)
    {
        return;
    }
    if (audioTracks_ == 0)
    {
        emit notice(tr("No audio"), false);
        return;
    }
    pendingTrackNotice_ = QStringLiteral("audio");
    supervisor_.command({QStringLiteral("cycle"), QStringLiteral("aid")});
}

QString PlayerController::trackText(const QString& kind) const
{
    const QString id =
        tracks_.value(kind == u"sub" ? QStringLiteral("sid") : QStringLiteral("aid"));
    if (id.isEmpty() || id == u"no")
    {
        return kind == u"sub" ? tr("Subtitles off") : tr("No audio");
    }
    QStringList parts;
    for (const QString& field : {QStringLiteral("title"), QStringLiteral("lang")})
    {
        const QString text = tracks_.value(QStringLiteral("current-tracks/%1/%2").arg(kind, field));
        if (!text.isEmpty())
        {
            parts.append(text);
        }
    }
    const QString name =
        parts.isEmpty() ? tr("track %1").arg(id) : parts.join(QStringLiteral(" · "));
    return kind == u"sub" ? tr("Subtitles: %1").arg(name) : tr("Audio: %1").arg(name);
}

QVariantList PlayerController::strip() const
{
    return strip_;
}

int PlayerController::stripIndex() const
{
    return stripIndex_;
}

bool PlayerController::isStripShown() const
{
    return settings_->showPictureStrip();
}

void PlayerController::setThumbnailFolder(const std::filesystem::path& folder)
{
    thumbnails_ = folder;
}

void PlayerController::stripMade(std::int64_t videoId)
{
    if (videoId == videoId_)
    {
        loadStrip();
    }
}

void PlayerController::loadStrip()
{
    stripTimes_.clear();
    strip_.clear();
    QFile file(QFile::decodeName(PictureStrip::file(thumbnails_, videoId_).c_str()));
    if (videoId_ != 0 && file.open(QIODevice::ReadOnly))
    {
        // The file's time keeps pictures of an older strip from being shown for this one.
        const qint64 version = file.fileTime(QFileDevice::FileModificationTime).toMSecsSinceEpoch();
        for (const qint64 timeMs : PictureStrip::times(file))
        {
            const double seconds = static_cast<double>(timeMs) / 1000.0;
            strip_.append(
                QVariantMap{{QStringLiteral("seconds"), seconds},
                            {QStringLiteral("source"), QStringLiteral("image://strip/%1/%2?v=%3")
                                                           .arg(videoId_)
                                                           .arg(stripTimes_.size())
                                                           .arg(version)}});
            stripTimes_.append(seconds);
        }
    }
    emit stripChanged();
    setPosition(position_);
}

void PlayerController::setPosition(double seconds)
{
    position_ = seconds;
    emit positionChanged();
    // The last picture at or before here. Just after jumping to one, the position can be a
    // moment early.
    const auto after = std::upper_bound(stripTimes_.cbegin(), stripTimes_.cend(), seconds + 0.1);
    const int index = static_cast<int>(after - stripTimes_.cbegin()) - 1;
    if (index != stripIndex_)
    {
        stripIndex_ = index;
        emit stripIndexChanged();
    }
}

void PlayerController::toggleStrip()
{
    settings_->setShowPictureStrip(!isStripShown());
    emit stripShownChanged();
    if (isStripShown() && strip_.isEmpty())
    {
        emit notice(tr("No pictures for this video yet"), false);
    }
}

void PlayerController::jumpPicture(int direction)
{
    if (!loaded_)
    {
        return;
    }
    if (stripTimes_.isEmpty())
    {
        emit notice(tr("No pictures for this video yet"), false);
        return;
    }
    const double from = seekTarget_.value_or(position_);
    if (direction > 0)
    {
        const auto next = std::upper_bound(stripTimes_.cbegin(), stripTimes_.cend(), from + 0.1);
        if (next != stripTimes_.cend())
        {
            sendSeek(*next, true);
        }
        return;
    }
    // Like a music player's back button: first to the start of this one, then to the one before.
    const auto here = std::lower_bound(stripTimes_.cbegin(), stripTimes_.cend(), from - 1.5);
    sendSeek(here == stripTimes_.cbegin() ? 0.0 : *std::prev(here), true);
}

QString PlayerController::problemText(PlayerSupervisor::Failure failure)
{
    switch (failure)
    {
    case PlayerSupervisor::Failure::CannotStart:
        return tr("The video player could not be started. Try reinstalling the app.");
    case PlayerSupervisor::Failure::NoPictures:
        // This was once reported as a damaged file, for which someone might delete a good video.
        return tr("The picture can't be shown, possibly due to system resources rather than a "
                  "damaged file.");
    case PlayerSupervisor::Failure::Unplayable:
    case PlayerSupervisor::Failure::Crashed:
    case PlayerSupervisor::Failure::Hung:
        break;
    }
    return tr("This video can't be played; the file may be damaged.");
}

void PlayerController::setProblem(const QString& problem)
{
    if (problem_ != problem)
    {
        problem_ = problem;
        emit problemChanged();
    }
}

} // namespace fezbeky
