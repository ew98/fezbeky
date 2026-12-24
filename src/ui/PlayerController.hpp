// SPDX-License-Identifier: MIT
#pragma once

#include "player/PlayerSupervisor.hpp"

#include <QHash>
#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <cstdint>
#include <filesystem>
#include <optional>

namespace fezbeky
{

class AppSettings;

// The player as QML sees it, and its command layer: every key, button and menu calls one of the
// commands below, so they all behave the same.
class PlayerController : public QObject
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by the app")
    Q_PROPERTY(fezbeky::PlayerSupervisor* player READ player CONSTANT)
    Q_PROPERTY(QString fileName READ fileName NOTIFY fileChanged)
    // The full path of a file opened with preview, otherwise empty.
    Q_PROPERTY(QString previewPath READ previewPath NOTIFY fileChanged)
    Q_PROPERTY(QString problem READ problem NOTIFY problemChanged)
    Q_PROPERTY(bool playing READ isPlaying NOTIFY stateChanged)
    // Played to the end and still there.
    Q_PROPERTY(bool ended READ hasEnded NOTIFY stateChanged)
    Q_PROPERTY(double position READ position NOTIFY positionChanged)
    Q_PROPERTY(double duration READ duration NOTIFY stateChanged)
    Q_PROPERTY(int volume READ volume NOTIFY stateChanged)
    Q_PROPERTY(bool muted READ isMuted NOTIFY stateChanged)
    Q_PROPERTY(double speed READ speed NOTIFY stateChanged)
    Q_PROPERTY(QList<double> speeds READ speeds CONSTANT)
    Q_PROPERTY(int maxVolume READ maxVolume CONSTANT)
    // The picture strip: each picture's time in seconds and image source, and which one belongs
    // to the current position (-1 for none).
    Q_PROPERTY(QVariantList strip READ strip NOTIFY stripChanged)
    Q_PROPERTY(int stripIndex READ stripIndex NOTIFY stripIndexChanged)
    Q_PROPERTY(bool stripShown READ isStripShown NOTIFY stripShownChanged)

public:
    static constexpr double kEndMargin = 0.25; // seconds kept before the end when seeking

    PlayerController(QString playerProgram, AppSettings* settings, QObject* parent = nullptr);
    ~PlayerController() override;

    PlayerSupervisor* player();
    QString fileName() const;
    QString previewPath() const;
    QString problem() const;
    bool isPlaying() const;
    bool hasEnded() const;
    // Whether a video is being opened or is playing, so that nothing else should use the disk and
    // the processor. Changes with fileChanged, stateChanged and problemChanged.
    bool needsQuiet() const;
    double position() const;
    double duration() const;
    int volume() const;
    bool isMuted() const;
    double speed() const;
    // The ones to choose from, slowest first.
    static QList<double> speeds();
    int maxVolume() const;
    QVariantList strip() const;
    int stripIndex() const;
    bool isStripShown() const;

    // Where the worker keeps picture strips.
    void setThumbnailFolder(const std::filesystem::path& folder);
    void stripMade(std::int64_t videoId);

    void open(const std::filesystem::path& file, std::int64_t videoId, double startSeconds);
    // Plays one particular copy of a video from the start, without changing where the user left off
    // in the video.
    void preview(const std::filesystem::path& file, std::int64_t videoId);

    // renderNode: the graphics card the window uses; card: its name and driver, to remember it by.
    Q_INVOKABLE void videoReady(const QByteArray& renderNode, const QByteArray& card = {});
    Q_INVOKABLE void retry();
    Q_INVOKABLE void close();

    // The command layer.
    // At the end of the video, this plays it again from the start.
    Q_INVOKABLE void togglePause();
    // A held key sends repeats: those make fast keyframe seeks, and finishSeek() makes one exact
    // seek to where they ended up.
    Q_INVOKABLE void seekRelative(double seconds, bool exact, bool repeat = false);
    Q_INVOKABLE void finishSeek();
    Q_INVOKABLE void seekPercent(double percent);
    Q_INVOKABLE void seekTo(double seconds, bool exact = true);
    Q_INVOKABLE void changeVolume(int delta);
    Q_INVOKABLE void setVolume(int volume);
    Q_INVOKABLE void toggleMute();
    Q_INVOKABLE void frameStep(int direction);
    Q_INVOKABLE void setSpeed(double speed);
    // To the next faster or slower of the speeds.
    Q_INVOKABLE void changeSpeed(int direction);
    Q_INVOKABLE void cycleSubtitles();
    Q_INVOKABLE void cycleAudio();
    Q_INVOKABLE void toggleStrip();
    // Such as 4:05 or 1:02:03.
    Q_INVOKABLE static QString timeText(double seconds);
    // To the next or previous picture of the strip.
    Q_INVOKABLE void jumpPicture(int direction);

signals:
    void fileChanged();
    void problemChanged();
    void stateChanged();
    void positionChanged();
    void stripChanged();
    void stripIndexChanged();
    void stripShownChanged();
    // For the brief on-screen message after a command.
    void notice(const QString& text, bool showPosition);
    // When playback stops, so the position can be remembered.
    void stopped(std::int64_t videoId, double positionSeconds, double durationSeconds);

private:
    static QString problemText(PlayerSupervisor::Failure failure);
    void setProblem(const QString& problem);
    void start();
    void sendSeek(double target, bool exact);
    void reportStopped();
    void applyAudioSettings();
    void load(const std::filesystem::path& file, std::int64_t videoId, double startSeconds,
              bool preview);
    void loadStrip();
    void setPosition(double seconds);
    QString trackText(const QString& kind) const;

    PlayerSupervisor supervisor_;
    AppSettings* settings_;
    std::filesystem::path file_;
    bool preview_ = false;
    std::int64_t videoId_ = 0;
    double startSeconds_ = 0;
    QString problem_;
    bool videoReady_ = false;
    QByteArray card_;
    bool playing_ = false;
    bool ended_ = false;
    double position_ = 0;
    double duration_ = 0;
    double speed_ = 1;
    bool loaded_ = false;
    // Where repeated seeks are heading, ahead of what mpv has reported.
    std::optional<double> seekTarget_;
    QTimer seekSettle_;
    QHash<QString, QString> tracks_;
    QString pendingTrackNotice_;
    // Not known until the player has told them.
    std::optional<int> subtitleTracks_;
    std::optional<int> audioTracks_;
    std::filesystem::path thumbnails_;
    QList<double> stripTimes_;
    QVariantList strip_;
    int stripIndex_ = -1;
    QString playbackStats_; // the player's drawing times, logged when playback stops
};

} // namespace fezbeky
