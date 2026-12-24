// SPDX-License-Identifier: MIT
#include "core/AppSettings.hpp"

#include <QDir>
#include <QFile>

#include <algorithm>

namespace fezbeky
{

namespace
{

const QString kFolders = QStringLiteral("library/videoFolders");
const QString kRescan = QStringLiteral("library/rescanMinutes");
const QString kTrash = QStringLiteral("library/allowTrash");
const QString kGroupBy = QStringLiteral("view/groupBy");
const QString kHidden = QStringLiteral("view/hiddenLabels");
const QString kTileWidth = QStringLiteral("view/tileWidth");
const QString kWindowSize = QStringLiteral("view/windowSize");
const QString kWindowMaximized = QStringLiteral("view/windowMaximized");
const QString kVolume = QStringLiteral("player/volume");
const QString kMuted = QStringLiteral("player/muted");
const QString kLoud = QStringLiteral("player/allowVolumeAbove100");
const QString kUnusableCard = QStringLiteral("player/unusableCard");
const QString kUnusableSince = QStringLiteral("player/unusableCardSince");
const QString kStrip = QStringLiteral("player/pictureStrip");

} // namespace

AppSettings::AppSettings(const std::filesystem::path& file, QObject* parent)
    : QObject(parent), file_(file),
      settings_(std::make_unique<QSettings>(QFile::decodeName(file.c_str()), QSettings::IniFormat))
{
}

const std::filesystem::path& AppSettings::file() const
{
    return file_;
}

void AppSettings::sync()
{
    settings_->sync();
}

void AppSettings::reload()
{
    settings_.reset();
    settings_ = std::make_unique<QSettings>(QFile::decodeName(file_.c_str()), QSettings::IniFormat);
    settings_->sync();
    emit videoFoldersChanged();
    emit rescanMinutesChanged();
    emit groupByChanged();
    emit hiddenLabelsChanged();
    emit tileWidthChanged();
    emit trashAllowedChanged();
}

QStringList AppSettings::videoFolders() const
{
    return settings_->value(kFolders).toStringList();
}

bool AppSettings::addVideoFolder(const QString& path)
{
    QString clean = QDir::cleanPath(path);
    QStringList folders = videoFolders();
    if (clean.isEmpty() || folders.contains(clean))
    {
        return false;
    }
    folders.append(clean);
    settings_->setValue(kFolders, folders);
    settings_->sync();
    emit videoFoldersChanged();
    return true;
}

void AppSettings::removeVideoFolder(const QString& path)
{
    QStringList folders = videoFolders();
    if (folders.removeAll(path) > 0)
    {
        settings_->setValue(kFolders, folders);
        settings_->sync();
        emit videoFoldersChanged();
    }
}

bool AppSettings::changeVideoFolder(const QString& from, const QString& to)
{
    const QString clean = QDir::cleanPath(to);
    QStringList folders = videoFolders();
    const qsizetype index = folders.indexOf(from);
    if (index < 0 || clean.isEmpty() || folders.contains(clean))
    {
        return false;
    }
    folders[index] = clean;
    settings_->setValue(kFolders, folders);
    settings_->sync();
    emit videoFoldersChanged();
    return true;
}

int AppSettings::rescanMinutes() const
{
    return settings_->value(kRescan, kDefaultRescanMinutes).toInt();
}

void AppSettings::setRescanMinutes(int minutes)
{
    minutes = std::clamp(minutes, 1, 24 * 60);
    if (minutes != rescanMinutes())
    {
        settings_->setValue(kRescan, minutes);
        emit rescanMinutesChanged();
    }
}

QList<qint64> AppSettings::hiddenLabels() const
{
    QList<qint64> result;
    for (const QString& id : settings_->value(kHidden).toStringList())
    {
        bool ok = false;
        const qint64 value = id.toLongLong(&ok);
        if (ok)
        {
            result.append(value);
        }
    }
    return result;
}

void AppSettings::setHiddenLabels(const QList<qint64>& labelIds)
{
    QStringList ids;
    for (const qint64 id : labelIds)
    {
        ids.append(QString::number(id));
    }
    ids.sort();
    if (ids != settings_->value(kHidden).toStringList())
    {
        settings_->setValue(kHidden, ids);
        emit hiddenLabelsChanged();
    }
}

QString AppSettings::groupBy() const
{
    return settings_->value(kGroupBy, QStringLiteral("none")).toString();
}

void AppSettings::setGroupBy(const QString& groupBy)
{
    if (groupBy != this->groupBy())
    {
        settings_->setValue(kGroupBy, groupBy);
        emit groupByChanged();
    }
}

int AppSettings::tileWidth() const
{
    return settings_->value(kTileWidth, 220).toInt();
}

void AppSettings::setTileWidth(int width)
{
    width = std::clamp(width, 120, 480);
    if (width != tileWidth())
    {
        settings_->setValue(kTileWidth, width);
        emit tileWidthChanged();
    }
}

bool AppSettings::trashAllowed() const
{
    return settings_->value(kTrash, false).toBool();
}

void AppSettings::setTrashAllowed(bool allowed)
{
    if (allowed != trashAllowed())
    {
        settings_->setValue(kTrash, allowed);
        emit trashAllowedChanged();
    }
}

QSize AppSettings::windowSize(QSize screen) const
{
    const QSize last = settings_->value(kWindowSize).toSize();
    // GNOME maximizes a new window that takes up most of the screen, and then it can't be resized.
    const QSize first = QSize(1280, 800).boundedTo(screen * 0.8);
    return (last.isValid() ? last.boundedTo(screen) : first).expandedTo(kLeastWindow);
}

bool AppSettings::windowMaximized() const
{
    return settings_->value(kWindowMaximized, false).toBool();
}

void AppSettings::saveWindowSize(int width, int height)
{
    settings_->setValue(kWindowSize, QSize(width, height));
}

void AppSettings::saveWindowMaximized(bool maximized)
{
    settings_->setValue(kWindowMaximized, maximized);
}

int AppSettings::volume() const
{
    return settings_->value(kVolume, 100).toInt();
}

void AppSettings::setVolume(int volume)
{
    settings_->setValue(kVolume, volume);
}

bool AppSettings::muted() const
{
    return settings_->value(kMuted, false).toBool();
}

void AppSettings::setMuted(bool muted)
{
    settings_->setValue(kMuted, muted);
}

bool AppSettings::allowLoudVolume() const
{
    return settings_->value(kLoud, false).toBool();
}

bool AppSettings::isUnusableCard(const QByteArray& card, QDate today) const
{
    const QDate since = QDate::fromString(settings_->value(kUnusableSince).toString(), Qt::ISODate);
    return !card.isEmpty() &&
           settings_->value(kUnusableCard).toString() == QString::fromUtf8(card) &&
           since.isValid() && since <= today && since.daysTo(today) < kCardRetryDays;
}

void AppSettings::rememberUnusableCard(const QByteArray& card, QDate today)
{
    if (!card.isEmpty())
    {
        settings_->setValue(kUnusableCard, QString::fromUtf8(card));
        settings_->setValue(kUnusableSince, today.toString(Qt::ISODate));
        settings_->sync();
    }
}

bool AppSettings::showPictureStrip() const
{
    return settings_->value(kStrip, true).toBool();
}

void AppSettings::setShowPictureStrip(bool show)
{
    settings_->setValue(kStrip, show);
}

} // namespace fezbeky
