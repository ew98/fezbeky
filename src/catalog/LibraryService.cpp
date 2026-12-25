// SPDX-License-Identifier: MIT
#include "catalog/LibraryService.hpp"

#include "core/PictureStrip.hpp"
#include "db/LibraryStore.hpp"
#include "db/UserDataBackup.hpp"
#include "library/FolderPath.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMetaObject>

#include <algorithm>
#include <utility>

namespace fezbeky
{

namespace
{

class Ids
{
public:
    static QList<std::int64_t> from(const QVariantList& list)
    {
        QList<std::int64_t> ids;
        for (const QVariant& value : list)
        {
            ids.append(value.toLongLong());
        }
        return ids;
    }
};

} // namespace

LibraryService::LibraryService(AppSettings* settings, LibraryWriter::Paths paths,
                               QString workerProgram, QObject* parent)
    : QObject(parent), settings_(settings), paths_(paths), worker_(std::move(workerProgram))
{
    qRegisterMetaType<std::vector<ScanEntry>>();
    qRegisterMetaType<std::vector<ScanPlan>>();
    qRegisterMetaType<std::vector<DuplicateChecker::Group>>();
    qRegisterMetaType<std::shared_ptr<const LibrarySnapshot>>();

    writer_ = new LibraryWriter(paths_, std::make_shared<UdisksIdentity>());
    writer_->moveToThread(&thread_);
    connect(&thread_, &QThread::finished, writer_, &QObject::deleteLater);
    thread_.setObjectName(QStringLiteral("library"));

    connect(writer_, &LibraryWriter::opened, this,
            [this](bool ok, const QString& error)
            {
                if (!ok)
                {
                    problem_ = tr("The library could not be opened: %1").arg(error);
                    emit problemChanged();
                    return;
                }
                // A restore can put a good library in the place of one that couldn't be opened.
                // Without this, the message stayed over the working library until the next start.
                if (!problem_.isEmpty())
                {
                    problem_.clear();
                    emit problemChanged();
                }
                worker_.start();
                sync();
            });
    connect(writer_, &LibraryWriter::planned, this, &LibraryService::planned);
    connect(writer_, &LibraryWriter::presenceChecked, this,
            [this](bool changed)
            {
                checkingPresence_ = false;
                if (changed)
                {
                    sync();
                }
            });
    connect(writer_, &LibraryWriter::syncFailed, this, &LibraryService::answerFoldersChecked);
    connect(writer_, &LibraryWriter::copiesFound, this, &LibraryService::copiesFound);
    connect(writer_, &LibraryWriter::scanSaved, this, &LibraryService::scanSaved);
    connect(writer_, &LibraryWriter::restored, this,
            [this](bool ok, const QString& message)
            {
                // The library opens again next, and then the folders are scanned and indexed.
                pendingRestore_.reset();
                settings_->reload();
                rescanTimer_.start(settings_->rescanMinutes() * 60 * 1000);
                unreadable_.clear();
                unreadableFound_.clear();
                emit unreadableChanged();
                setBackupBusy(false);
                setStatus();
                emit restoreFinished(ok, message);
            });
    connect(writer_, &LibraryWriter::snapshotReady, this,
            [this](const std::shared_ptr<const LibrarySnapshot>& snapshot)
            {
                snapshot_ = snapshot;
                labels_.clear();
                for (const LabelData& label : snapshot->labels)
                {
                    labels_.append(QVariantMap{
                        {QStringLiteral("id"), static_cast<qint64>(label.id)},
                        {QStringLiteral("kind"), label.kind == LabelKind::Category ? 1 : 0},
                        {QStringLiteral("name"), label.name},
                        {QStringLiteral("count"), label.count}});
                }
                emit labelsChanged();
                emit snapshotChanged();
                setStatus();
            });
    connect(writer_, &LibraryWriter::failed, this,
            [this](const QString& error)
            {
                qWarning("Library: %s", qPrintable(error));
            });

    worker_.setConfiguration({.libraryDb = paths_.libraryDb,
                              .derivedDb = paths_.derivedDb,
                              .thumbnails = paths_.thumbnails});
    connect(&worker_, &WorkerSupervisor::received, this,
            [this](const WorkerProtocol::ToApp& received)
            {
                std::visit(
                    [this](const auto& message)
                    {
                        handle(message);
                    },
                    received);
            });
    connect(&worker_, &WorkerSupervisor::restarted, this,
            [this](const QString&)
            {
                // Scans in flight died with the old worker.
                scansRunning_.clear();
                indexing_ = false;
                stripsLeft_ = 0;
                emit looked(0, {});
                sync();
            });

    connect(&drives_, &DriveMonitor::mountsChanged, this, &LibraryService::sync);
    connect(settings_, &AppSettings::videoFoldersChanged, this, &LibraryService::sync);
    connect(settings_, &AppSettings::rescanMinutesChanged, this,
            [this]
            {
                rescanTimer_.start(settings_->rescanMinutes() * 60 * 1000);
            });
    connect(&rescanTimer_, &QTimer::timeout, this, &LibraryService::sync);
    // The watcher sees changes inside a folder, but not the folder itself being renamed.
    folderCheckTimer_.setInterval(5000);
    connect(&folderCheckTimer_, &QTimer::timeout, this,
            [this]
            {
                // Skipped while the last one hangs, as on a network drive that stopped answering.
                if (!checkingPresence_)
                {
                    checkingPresence_ = true;
                    QMetaObject::invokeMethod(
                        writer_,
                        [writer = writer_, folders = settings_->videoFolders()]
                        {
                            writer->checkPresence(folders);
                        });
                }
            });

    settleTimer_.setSingleShot(true);
    settleTimer_.setInterval(8000);
    connect(&settleTimer_, &QTimer::timeout, this,
            [this]
            {
                if (scansRunning_.isEmpty())
                {
                    sync();
                }
                else
                {
                    settleTimer_.start(); // on a slow drive the last scans aren't done yet
                }
            });

    snapshotTimer_.setSingleShot(true);
    // Often enough to see progress, rarely enough not to disturb scrolling.
    snapshotTimer_.setInterval(2000);
    connect(&snapshotTimer_, &QTimer::timeout, this,
            [this]
            {
                QMetaObject::invokeMethod(writer_, &LibraryWriter::snapshot);
            });
}

LibraryService::~LibraryService()
{
    backupPool_.waitForDone();
    worker_.stop();
    thread_.quit();
    thread_.wait();
}

void LibraryService::setPaused(bool paused)
{
    worker_.setPaused(paused);
}

void LibraryService::start()
{
    thread_.start();
    QMetaObject::invokeMethod(writer_, &LibraryWriter::open);
    rescanTimer_.start(settings_->rescanMinutes() * 60 * 1000);
    folderCheckTimer_.start();
}

QString LibraryService::status() const
{
    if (!scansRunning_.isEmpty())
    {
        return tr("Looking for videos…");
    }
    if (indexing_)
    {
        return tr("Reading video details…");
    }
    const int count = snapshot_ ? static_cast<int>(snapshot_->videos.size()) : 0;
    const QString videos = count == 1 ? tr("1 video") : tr("%1 videos").arg(count);
    // Everything is usable meanwhile, so this doesn't count as busy.
    return stripsLeft_ > 0 ? tr("%1 · making picture strips, %2 to go").arg(videos).arg(stripsLeft_)
                           : videos;
}

bool LibraryService::busy() const
{
    return !scansRunning_.isEmpty() || indexing_;
}

QStringList LibraryService::unreachable() const
{
    return unreachable_;
}

QStringList LibraryService::notFound() const
{
    return notFound_;
}

QStringList LibraryService::unreadable() const
{
    return unreadable_;
}

QVariantList LibraryService::labels() const
{
    return labels_;
}

QString LibraryService::problem() const
{
    return problem_;
}

std::shared_ptr<const LibrarySnapshot> LibraryService::snapshot() const
{
    return snapshot_;
}

QString LibraryService::folderOf(const QString& pathOrUrl, QString& problem)
{
    const QUrl url(pathOrUrl);
    const QString typed = url.isLocalFile() ? url.toLocalFile() : pathOrUrl;
    const QString path = FolderPath::existing(typed);
    if (path.isEmpty())
    {
        const QString full = FolderPath::expanded(typed.trimmed());
        problem = QDir::isAbsolutePath(full)
                      ? tr("There is no folder at %1.").arg(QDir::cleanPath(full))
                      : tr("Enter a full folder path, starting with /.");
    }
    return path;
}

QString LibraryService::addFolder(const QString& pathOrUrl)
{
    QString problem;
    const QString path = folderOf(pathOrUrl, problem);
    if (path.isEmpty())
    {
        return problem;
    }
    if (!settings_->addVideoFolder(path))
    {
        return tr("That folder is already in the list.");
    }
    return {};
}

QString LibraryService::changeFolder(const QString& from, const QString& pathOrUrl)
{
    QString problem;
    const QString path = folderOf(pathOrUrl, problem);
    if (path.isEmpty())
    {
        return problem;
    }
    if (path == from)
    {
        return tr("That is the folder's path already.");
    }
    const QStringList folders = settings_->videoFolders();
    if (!folders.contains(from))
    {
        return tr("That folder is no longer in the list.");
    }
    for (const QString& other : folders)
    {
        if (other == from)
        {
            continue;
        }
        if (other == path)
        {
            return tr("That folder is already in the list.");
        }
        const QString otherSlash = other.endsWith(u'/') ? other : other + u'/';
        const QString pathSlash = path.endsWith(u'/') ? path : path + u'/';
        if (path.startsWith(otherSlash) || other.startsWith(pathSlash))
        {
            return tr("That folder overlaps %1, which is already in the list. Remove one of them "
                      "first.")
                .arg(other);
        }
    }
    qInfo("Video folder changed: %s -> %s", qPrintable(from), qPrintable(path));
    // Queued before the sync that the new list starts, so that it scans the moved folder.
    QMetaObject::invokeMethod(writer_,
                              [writer = writer_, from, path]
                              {
                                  writer->changeRoot(from, path);
                              });
    settings_->changeVideoFolder(from, path);
    return {};
}

void LibraryService::removeFolder(const QString& path)
{
    settings_->removeVideoFolder(path);
}

void LibraryService::rescanNow()
{
    sync();
}

void LibraryService::checkFolders()
{
    checkingFolders_ = true;
    sync();
}

void LibraryService::findCopies()
{
    QMetaObject::invokeMethod(writer_, &LibraryWriter::findCopies);
}

void LibraryService::addLabelsOf(std::int64_t fromVideo, std::int64_t toVideo)
{
    QMetaObject::invokeMethod(writer_,
                              [writer = writer_, fromVideo, toVideo]
                              {
                                  writer->addLabelsOf(fromVideo, toVideo);
                              });
}

void LibraryService::look(std::int64_t job, const std::filesystem::path& file,
                          const std::vector<std::int64_t>& timesMs)
{
    worker_.send(WorkerProtocol::Look{job, file, timesMs});
}

const std::filesystem::path& LibraryService::thumbnailFolder() const
{
    return paths_.thumbnails;
}

void LibraryService::forgetRemoved(const QList<std::int64_t>& videoIds)
{
    QMetaObject::invokeMethod(writer_,
                              [writer = writer_, videoIds]
                              {
                                  writer->forgetRemoved(videoIds);
                              });
}

void LibraryService::setLabel(const QVariantList& videoIds, qint64 labelId, bool on)
{
    QMetaObject::invokeMethod(writer_,
                              [writer = writer_, ids = Ids::from(videoIds), labelId, on]
                              {
                                  writer->setLabel(ids, labelId, on);
                              });
}

void LibraryService::createLabel(int kind, const QString& name, const QVariantList& videoIds)
{
    if (name.simplified().isEmpty())
    {
        return;
    }
    QMetaObject::invokeMethod(writer_,
                              [writer = writer_, kind, name, ids = Ids::from(videoIds)]
                              {
                                  writer->createLabel(kind, name, ids);
                              });
}

bool LibraryService::isLabelNameTaken(qint64 labelId, const QString& name) const
{
    if (!snapshot_)
    {
        return false;
    }
    const auto& labels = snapshot_->labels;
    const auto renamed = std::find_if(labels.begin(), labels.end(),
                                      [&](const LabelData& label)
                                      {
                                          return label.id == labelId;
                                      });
    const QString key = LibraryStore::labelNameKey(name);
    return renamed != labels.end() &&
           std::any_of(labels.begin(), labels.end(),
                       [&](const LabelData& label)
                       {
                           return label.id != labelId && label.kind == renamed->kind &&
                                  LibraryStore::labelNameKey(label.name) == key;
                       });
}

void LibraryService::renameLabel(qint64 labelId, const QString& name)
{
    QMetaObject::invokeMethod(writer_,
                              [writer = writer_, labelId, name]
                              {
                                  writer->renameLabel(labelId, name);
                              });
}

void LibraryService::deleteLabel(qint64 labelId)
{
    QMetaObject::invokeMethod(writer_,
                              [writer = writer_, labelId]
                              {
                                  writer->deleteLabel(labelId);
                              });
}

void LibraryService::savePosition(std::int64_t videoId, double positionSeconds,
                                  double durationSeconds)
{
    const bool nearStart = positionSeconds < 10;
    const bool nearEnd = durationSeconds > 0 && positionSeconds > durationSeconds - 15;
    const auto positionMs =
        nearStart || nearEnd ? std::int64_t{0} : static_cast<std::int64_t>(positionSeconds * 1000);
    QMetaObject::invokeMethod(writer_,
                              [writer = writer_, videoId, positionMs]
                              {
                                  writer->savePosition(videoId, positionMs);
                              });
}

void LibraryService::sync()
{
    rescanTimer_.start(settings_->rescanMinutes() * 60 * 1000);
    QMetaObject::invokeMethod(writer_,
                              [writer = writer_, folders = settings_->videoFolders()]
                              {
                                  writer->sync(folders);
                              });
    watchFolders();
}

void LibraryService::watchFolders()
{
    QList<QByteArray> folders;
    for (const QString& folder : settings_->videoFolders())
    {
        folders.append(QFile::encodeName(folder));
    }
    worker_.send(WorkerProtocol::Watch{folders});
}

void LibraryService::planned(const std::vector<ScanPlan>& plans,
                             const QHash<std::int64_t, QByteArray>& mounts,
                             const QStringList& unreachable, const QStringList& notFound,
                             bool fullSync)
{
    mounts_ = mounts;
    if (fullSync && notFound_ != notFound)
    {
        for (const QString& folder : notFound)
        {
            if (!notFound_.contains(folder))
            {
                qWarning("Folder not found: %s", qPrintable(folder));
            }
        }
        notFound_ = notFound;
        if (unreachable_ == unreachable)
        {
            emit unreachableChanged();
        }
    }
    if (fullSync && unreachable_ != unreachable)
    {
        for (const QString& folder : unreachable)
        {
            if (!unreachable_.contains(folder))
            {
                qWarning("Not connected: %s", qPrintable(folder));
            }
        }
        for (const QString& folder : std::as_const(unreachable_))
        {
            if (!unreachable.contains(folder))
            {
                qInfo("No longer missing: %s", qPrintable(folder));
            }
        }
        unreachable_ = unreachable;
        emit unreachableChanged();
    }
    if (fullSync)
    {
        std::vector<std::filesystem::path> folders;
        for (const ScanPlan& plan : plans)
        {
            folders.push_back(plan.folder);
        }
        unreadableFound_.keepOnly(folders);
    }
    for (const ScanPlan& plan : plans)
    {
        scansRunning_.insert(plan.job, plan.folder);
        worker_.send(WorkerProtocol::Scan{plan.job, plan.volumeId, plan.mountPoint, plan.folder});
    }
    if (plans.empty() && fullSync)
    {
        // Nothing reachable to scan, but drives may have come back with videos to index.
        worker_.send(WorkerProtocol::Index{mounts_});
        showUnreadable();
        answerFoldersChecked();
    }
    setStatus();
}

void LibraryService::scanSaved(std::int64_t job, const QHash<std::int64_t, QByteArray>& mounts)
{
    mounts_ = mounts;
    scansRunning_.remove(job);
    if (scansRunning_.isEmpty())
    {
        showUnreadable();
        QMetaObject::invokeMethod(writer_, &LibraryWriter::dropMissing);
        answerFoldersChecked(); // what is asked of the writer now comes after the drop
        requestSnapshot();
        indexing_ = true;
        worker_.send(WorkerProtocol::Index{mounts_});
    }
    setStatus();
}

void LibraryService::showUnreadable()
{
    if (!scansRunning_.isEmpty() || unreadable_ == unreadableFound_.list())
    {
        return;
    }
    unreadable_ = unreadableFound_.list();
    if (!unreadable_.isEmpty())
    {
        qWarning("%lld files or folders could not be read, such as %s",
                 static_cast<long long>(unreadable_.size()), qPrintable(unreadable_.first()));
    }
    emit unreadableChanged();
}

void LibraryService::answerFoldersChecked()
{
    if (std::exchange(checkingFolders_, false))
    {
        emit foldersChecked();
    }
}

void LibraryService::handle(const WorkerProtocol::Hello&)
{
    watchFolders();
}

void LibraryService::handle(const WorkerProtocol::Pong&)
{
    // Only for the supervisor, which doesn't pass it on.
}

void LibraryService::handle(const WorkerProtocol::Found& message)
{
    QMetaObject::invokeMethod(writer_,
                              [writer = writer_, message]
                              {
                                  writer->apply(message.job, message.volumeId, message.entries);
                              });
}

void LibraryService::handle(const WorkerProtocol::Scanned& message)
{
    QMetaObject::invokeMethod(writer_,
                              [writer = writer_, message]
                              {
                                  writer->finish(message.job, message.volumeId, message.prefix,
                                                 message.rootMissing, message.cancelled);
                              });
    // Found on 2026-12-25: every scan added to one list, so a file was listed once more after each
    // change in its folder.
    if (const auto scan = scansRunning_.constFind(message.job); scan != scansRunning_.cend())
    {
        QStringList unreadable;
        for (const QByteArray& path : message.unreadable)
        {
            unreadable.append(QFile::decodeName(path));
        }
        unreadableFound_.replace(*scan, unreadable);
    }
    if (message.rootMissing)
    {
        // The folder went while it was watched: a full sync tells it from an unplugged drive.
        QTimer::singleShot(1000, this, &LibraryService::sync);
    }
    if (message.settling > 0)
    {
        // Files still being copied are looked at again once they have settled. Found on 2026-12-25:
        // with a timer for each scan, a long copy led to more and more complete scans.
        if (!settleTimer_.isActive())
        {
            settleTimer_.start();
        }
    }
}

void LibraryService::handle(const WorkerProtocol::Changed& message)
{
    for (const QByteArray& folder : message.folders)
    {
        QMetaObject::invokeMethod(writer_,
                                  [writer = writer_, folder]
                                  {
                                      writer->planFolder(folder);
                                  });
    }
}

void LibraryService::handle(const WorkerProtocol::Indexing&)
{
    indexing_ = true;
    setStatus();
}

void LibraryService::handle(const WorkerProtocol::Indexed& message)
{
    if (!message.ok)
    {
        qWarning("Could not read %s: %s", message.file.constData(), qPrintable(message.error));
    }
    requestSnapshot();
}

void LibraryService::handle(const WorkerProtocol::Stripping& message)
{
    if (indexing_ || message.left != stripsLeft_)
    {
        indexing_ = false;
        stripsLeft_ = message.left;
        setStatus();
    }
}

void LibraryService::handle(const WorkerProtocol::Stripped& message)
{
    if (message.ok)
    {
        emit stripReady(message.videoId);
    }
    else
    {
        qWarning("No picture strip for %s: %s", message.file.constData(),
                 qPrintable(message.error));
    }
}

void LibraryService::handle(const WorkerProtocol::IndexIdle& message)
{
    if (message.done > 0 || message.unreachable > 0)
    {
        qInfo("Indexer: read %d videos; skipped %d whose drive is not connected", message.done,
              message.unreachable);
    }
    indexing_ = false;
    stripsLeft_ = 0;
    requestSnapshot();
    setStatus();
}

void LibraryService::handle(const WorkerProtocol::Looked& message)
{
    emit looked(message.job, message.pictures);
}

QVariantList LibraryService::preview(qint64 videoId) const
{
    QFile file(QFile::decodeName(PictureStrip::file(paths_.thumbnails, videoId).c_str()));
    if (!file.open(QIODevice::ReadOnly))
    {
        return {};
    }
    const QList<qint64> times = PictureStrip::times(file);
    if (times.size() < 2)
    {
        return {};
    }
    const qint64 version = file.fileTime(QFileDevice::FileModificationTime).toMSecsSinceEpoch();
    // The video goes on for about one more step after its last picture.
    const double length = static_cast<double>(times.last()) * static_cast<double>(times.size()) /
                          static_cast<double>(times.size() - 1);
    const qsizetype count = std::min<qsizetype>(times.size(), kPreviewPictures);
    QVariantList result;
    for (qsizetype i = 0; i < count; ++i)
    {
        const qsizetype index = i * (times.size() - 1) / (count - 1);
        result.append(QVariantMap{
            {QStringLiteral("source"),
             QStringLiteral("image://strip/%1/%2?v=%3").arg(videoId).arg(index).arg(version)},
            {QStringLiteral("position"),
             length > 0 ? static_cast<double>(times[index]) / length : 0.0}});
    }
    return result;
}

void LibraryService::requestSnapshot()
{
    if (!snapshotTimer_.isActive())
    {
        snapshotTimer_.start();
    }
}

void LibraryService::setStatus()
{
    emit statusChanged();
}

bool LibraryService::backupBusy() const
{
    return backupBusy_;
}

void LibraryService::setBackupBusy(bool busy)
{
    if (backupBusy_ != busy)
    {
        backupBusy_ = busy;
        emit backupBusyChanged();
    }
}

QString LibraryService::pathOf(const QString& fileUrl)
{
    const QUrl url(fileUrl);
    return url.isLocalFile() ? url.toLocalFile() : fileUrl;
}

void LibraryService::backUp(const QString& fileUrl, bool withThumbnails)
{
    if (backupBusy_)
    {
        return;
    }
    setBackupBusy(true);
    settings_->sync();
    const UserDataBackup::Paths paths{paths_.libraryDb, paths_.derivedDb, paths_.thumbnails,
                                      settings_->file()};
    // Made in the app's own folder first: SQLite needs files beside the one it writes, and a file
    // chosen through the Flatpak's file dialog is the only one there the app may write.
    const std::filesystem::path staging = paths_.libraryDb.parent_path() / "backup-in-progress.db";
    backupPool_.start(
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
                    setBackupBusy(false);
                    emit backupFinished(ok, message);
                },
                Qt::QueuedConnection);
        });
}

void LibraryService::inspectBackup(const QString& fileUrl)
{
    if (backupBusy_)
    {
        return;
    }
    pendingRestore_ = std::make_unique<QTemporaryFile>(
        QFile::decodeName((paths_.libraryDb.parent_path() / "restore-XXXXXX.db").c_str()));
    if (!pendingRestore_->open())
    {
        const QString error = pendingRestore_->errorString();
        pendingRestore_.reset();
        emit backupInspected({{QStringLiteral("ok"), false}, {QStringLiteral("error"), error}});
        return;
    }
    pendingRestore_->close();
    setBackupBusy(true);
    // On a thread of its own: on the window's, it froze the window for as long as the drive took,
    // which can be seconds for a slow USB stick or network drive.
    backupPool_.start(
        [this, from = pathOf(fileUrl), copy = pendingRestore_->fileName()]
        {
            const QVariantMap info = checkedCopy(from, copy);
            QMetaObject::invokeMethod(
                this,
                [this, info]
                {
                    setBackupBusy(false);
                    if (!info.value(QStringLiteral("ok")).toBool())
                    {
                        discardBackup();
                    }
                    emit backupInspected(info);
                },
                Qt::QueuedConnection);
        });
}

QVariantMap LibraryService::checkedCopy(const QString& from, const QString& copy)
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

void LibraryService::discardBackup()
{
    // While busy, the copy is still being checked or restored.
    if (!backupBusy_)
    {
        pendingRestore_.reset();
    }
}

void LibraryService::restoreBackup()
{
    if (!pendingRestore_ || backupBusy_)
    {
        return;
    }
    setBackupBusy(true);
    emit restoreStarted();
    // Nothing else may touch the library while it is replaced. The library thread finishes what
    // it was asked before, and the indexer starts again once the restored library is open.
    worker_.stop();
    rescanTimer_.stop();
    settleTimer_.stop();
    scansRunning_.clear();
    indexing_ = false;
    setStatus();
    QMetaObject::invokeMethod(writer_,
                              [writer = writer_, backup = pendingRestore_->fileName(),
                               settings = QFile::decodeName(settings_->file().c_str())]
                              {
                                  writer->restore(backup, settings);
                              });
}

} // namespace fezbeky
