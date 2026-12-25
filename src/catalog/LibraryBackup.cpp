// SPDX-License-Identifier: MIT
#include "catalog/LibraryBackup.hpp"

#include "db/UserDataBackup.hpp"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>
#include <QUrl>

#include <utility>

namespace fezbeky
{

LibraryBackup::LibraryBackup(AppSettings& settings, LibraryWriter::Paths paths, QObject* parent)
    : QObject(parent), settings_(settings), paths_(std::move(paths))
{
}

LibraryBackup::~LibraryBackup()
{
    pool_.waitForDone();
}

bool LibraryBackup::busy() const
{
    return busy_;
}

void LibraryBackup::setBusy(bool busy)
{
    if (busy_ != busy)
    {
        busy_ = busy;
        emit busyChanged();
    }
}

QString LibraryBackup::pathOf(const QString& fileUrl)
{
    const QUrl url(fileUrl);
    return url.isLocalFile() ? url.toLocalFile() : fileUrl;
}

void LibraryBackup::backUp(const QString& fileUrl, bool withThumbnails)
{
    if (busy_)
    {
        return;
    }
    setBusy(true);
    settings_.sync();
    const UserDataBackup::Paths paths{paths_.libraryDb, paths_.derivedDb, paths_.thumbnails,
                                      settings_.file()};
    // Made in the app's own folder first: SQLite needs files beside the one it writes, and a file
    // chosen through the Flatpak's file dialog is the only one there the app may write.
    const std::filesystem::path staging = paths_.libraryDb.parent_path() / "backup-in-progress.db";
    pool_.start(
        [this, paths, staging, target = pathOf(fileUrl), withThumbnails]
        {
            bool ok = false;
            QString message;
            try
            {
                const UserDataBackup::Summary summary =
                    UserDataBackup(paths).create(staging, withThumbnails);
                UserDataBackup::copyInto(QFile::decodeName(staging.c_str()), target);
                ok = true;
                const QString count =
                    summary.videos == 1 ? tr("1 video") : tr("%1 videos").arg(summary.videos);
                message = withThumbnails
                              ? tr("Backed up %1, with thumbnails, to %2.")
                                    .arg(count, QFileInfo(target).fileName())
                              : tr("Backed up %1 to %2.").arg(count, QFileInfo(target).fileName());
            }
            catch (const std::exception& error)
            {
                message = tr("The backup failed: %1").arg(QString::fromUtf8(error.what()));
            }
            std::error_code ignored;
            std::filesystem::remove(staging, ignored);
            QMetaObject::invokeMethod(
                this,
                [this, ok, message]
                {
                    setBusy(false);
                    emit finished(ok, message);
                },
                Qt::QueuedConnection);
        });
}

void LibraryBackup::inspect(const QString& fileUrl)
{
    if (busy_)
    {
        return;
    }
    pendingRestore_ = std::make_unique<QTemporaryFile>(
        QFile::decodeName((paths_.libraryDb.parent_path() / "restore-XXXXXX.db").c_str()));
    if (!pendingRestore_->open())
    {
        const QString error = pendingRestore_->errorString();
        pendingRestore_.reset();
        emit inspected({{QStringLiteral("ok"), false}, {QStringLiteral("error"), error}});
        return;
    }
    pendingRestore_->close();
    setBusy(true);
    // On a thread of its own: on the window's, it froze the window for as long as the drive took,
    // which can be seconds for a slow USB stick or network drive.
    pool_.start(
        [this, from = pathOf(fileUrl), copy = pendingRestore_->fileName()]
        {
            const QVariantMap info = checkedCopy(from, copy);
            QMetaObject::invokeMethod(
                this,
                [this, info]
                {
                    setBusy(false);
                    if (!info.value(QStringLiteral("ok")).toBool())
                    {
                        discard();
                    }
                    emit inspected(info);
                },
                Qt::QueuedConnection);
        });
}

QVariantMap LibraryBackup::checkedCopy(const QString& from, const QString& copy)
{
    try
    {
        // A copy, so the file can't change between checking it and restoring it.
        UserDataBackup::copyInto(from, copy);
        const UserDataBackup::Summary summary =
            UserDataBackup::inspect(QFile::encodeName(copy).toStdString());
        return {{QStringLiteral("ok"), true},
                {QStringLiteral("created"), QDateTime::fromString(summary.created, Qt::ISODate)
                                                .toString(QStringLiteral("d MMM yyyy, HH:mm"))},
                {QStringLiteral("videos"), summary.videos},
                {QStringLiteral("taggedVideos"), summary.taggedVideos},
                {QStringLiteral("tags"), summary.tags},
                {QStringLiteral("categories"), summary.categories},
                {QStringLiteral("thumbnails"), summary.thumbnails},
                {QStringLiteral("folders"), summary.folders}};
    }
    catch (const std::exception& error)
    {
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QString::fromUtf8(error.what())}};
    }
}

void LibraryBackup::discard()
{
    // While busy, the copy is still being checked or restored.
    if (!busy_)
    {
        pendingRestore_.reset();
    }
}

void LibraryBackup::restore()
{
    if (!pendingRestore_ || busy_)
    {
        return;
    }
    setBusy(true);
    emit restoreRequested(pendingRestore_->fileName());
}

void LibraryBackup::finishRestore(bool ok, const QString& message)
{
    pendingRestore_.reset();
    setBusy(false);
    emit restoreFinished(ok, message);
}

} // namespace fezbeky
