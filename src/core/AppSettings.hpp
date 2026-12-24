// SPDX-License-Identifier: MIT
#pragma once

#include <QDate>
#include <QObject>
#include <QSettings>
#include <QSize>
#include <QStringList>

#include <filesystem>
#include <memory>

namespace fezbeky
{

// The user's settings, kept in settings.ini in the app's config folder.
class AppSettings : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QStringList videoFolders READ videoFolders NOTIFY videoFoldersChanged)
    Q_PROPERTY(
        int rescanMinutes READ rescanMinutes WRITE setRescanMinutes NOTIFY rescanMinutesChanged)
    Q_PROPERTY(QString groupBy READ groupBy WRITE setGroupBy NOTIFY groupByChanged)
    Q_PROPERTY(int tileWidth READ tileWidth WRITE setTileWidth NOTIFY tileWidthChanged)
    // Off at first: the library may then move videos to the Trash (Delete key, right-click menu).
    Q_PROPERTY(bool trashAllowed READ trashAllowed WRITE setTrashAllowed NOTIFY trashAllowedChanged)

public:
    static constexpr int kDefaultRescanMinutes = 30;
    static constexpr QSize kLeastWindow{760, 460};
    static constexpr int kCardRetryDays = 30;

    explicit AppSettings(const std::filesystem::path& file, QObject* parent = nullptr);

    const std::filesystem::path& file() const;
    // Reads the file again after something else replaced it, such as a restore.
    void reload();
    // Writes changes to the file now.
    void sync();

    QStringList videoFolders() const;
    // Returns false if it was there already.
    bool addVideoFolder(const QString& path);
    void removeVideoFolder(const QString& path);
    // Puts to in from's place in the list. Returns false if from isn't there or to already is.
    bool changeVideoFolder(const QString& from, const QString& to);

    int rescanMinutes() const;
    void setRescanMinutes(int minutes);
    QList<qint64> hiddenLabels() const;
    void setHiddenLabels(const QList<qint64>& labelIds);
    QString groupBy() const;
    void setGroupBy(const QString& groupBy);
    int tileWidth() const;
    void setTileWidth(int width);
    bool trashAllowed() const;
    void setTrashAllowed(bool allowed);
    // The main window's size when it is opened: the last one, or one that fits the screen.
    QSize windowSize(QSize screen) const;
    bool windowMaximized() const;
    Q_INVOKABLE void saveWindowSize(int width, int height);
    Q_INVOKABLE void saveWindowMaximized(bool maximized);
    int volume() const;
    void setVolume(int volume);
    bool muted() const;
    void setMuted(bool muted);
    bool allowLoudVolume() const;
    // A graphics card that couldn't draw videos fast enough, or at all, isn't tried again for a
    // while. Not forever: the computer may just have been busy. card: names the card and its
    // driver, so a new one gets its chance at once.
    bool isUnusableCard(const QByteArray& card, QDate today = QDate::currentDate()) const;
    void rememberUnusableCard(const QByteArray& card, QDate today = QDate::currentDate());
    bool showPictureStrip() const;
    void setShowPictureStrip(bool show);

signals:
    void videoFoldersChanged();
    void rescanMinutesChanged();
    void groupByChanged();
    void hiddenLabelsChanged();
    void tileWidthChanged();
    void trashAllowedChanged();

private:
    std::filesystem::path file_;
    std::unique_ptr<QSettings> settings_;
};

} // namespace fezbeky
