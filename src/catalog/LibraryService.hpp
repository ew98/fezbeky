// SPDX-License-Identifier: MIT
#pragma once

#include "catalog/LibraryWriter.hpp"
#include "catalog/UnreadableFiles.hpp"
#include "core/AppSettings.hpp"
#include "index/WorkerProtocol.hpp"
#include "index/WorkerSupervisor.hpp"
#include "library/DriveMonitor.hpp"

#include <QObject>
#include <QTemporaryFile>
#include <QThread>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>
#include <QVariantList>

#include <memory>

namespace fezbeky
{

// Keeps the library in step with the video folders: scans at startup, on changes the worker
// sees, when drives come and go, and every few minutes, then asks the worker to read details
// and make posters and picture strips for new videos.
class LibraryService : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY statusChanged)
    Q_PROPERTY(QStringList unreachable READ unreachable NOTIFY unreachableChanged)
    Q_PROPERTY(QStringList notFound READ notFound NOTIFY unreachableChanged)
    Q_PROPERTY(QStringList unreadable READ unreadable NOTIFY unreadableChanged)
    Q_PROPERTY(QVariantList labels READ labels NOTIFY labelsChanged)
    Q_PROPERTY(QString problem READ problem NOTIFY problemChanged)
    Q_PROPERTY(bool backupBusy READ backupBusy NOTIFY backupBusyChanged)

public:
    // Enough to see what a video holds, without a long one taking minutes to flip through.
    static constexpr int kPreviewPictures = 40;

    LibraryService(AppSettings* settings, LibraryWriter::Paths paths, QString workerProgram,
                   QObject* parent = nullptr);
    ~LibraryService() override;

    void start();
    // Scanning and reading videos stand still while paused, so that they don't disturb a video
    // that is playing.
    void setPaused(bool paused);

    QString status() const;
    bool busy() const;
    QStringList unreachable() const;
    // Video folders missing from a drive that is connected: renamed or moved, most likely.
    QStringList notFound() const;
    QStringList unreadable() const;
    QVariantList labels() const;
    QString problem() const;
    std::shared_ptr<const LibrarySnapshot> snapshot() const;

    // Accepts a path or a file: URL. Returns an empty string, or why it can't be added.
    Q_INVOKABLE QString addFolder(const QString& pathOrUrl);
    Q_INVOKABLE void removeFolder(const QString& path);
    // Points a video folder at another one, as after it was renamed or moved, keeping its videos
    // with their tags, thumbnails and duplicate results. Accepts what addFolder does. Returns an
    // empty string, or why it can't be changed.
    Q_INVOKABLE QString changeFolder(const QString& from, const QString& pathOrUrl);
    Q_INVOKABLE void rescanNow();
    // Rescans every folder, then answers with foldersChecked.
    void checkFolders();
    // After the user had files of these videos removed. A video that has another file stays.
    void forgetRemoved(const QList<std::int64_t>& videoIds);
    // Answers with copiesFound.
    void findCopies();
    void addLabelsOf(std::int64_t fromVideo, std::int64_t toVideo);
    // Asks the worker for pictures at exact times of a video; it answers with looked. Only the
    // latest request counts.
    void look(std::int64_t job, const std::filesystem::path& file,
              const std::vector<std::int64_t>& timesMs);
    const std::filesystem::path& thumbnailFolder() const;
    Q_INVOKABLE void setLabel(const QVariantList& videoIds, qint64 labelId, bool on);
    // kind: 0 tag, 1 category
    Q_INVOKABLE void createLabel(int kind, const QString& name, const QVariantList& videoIds);
    // Whether another label of the same kind has this name, so that renaming would fail.
    Q_INVOKABLE bool isLabelNameTaken(qint64 labelId, const QString& name) const;
    Q_INVOKABLE void renameLabel(qint64 labelId, const QString& name);
    Q_INVOKABLE void deleteLabel(qint64 labelId);
    // For flipping through a video in the grid: pictures of its strip from start to end, each with
    // its image source and how far into the video it is, from 0 to 1. Empty if there is no strip
    // yet, or it has only one picture.
    Q_INVOKABLE QVariantList preview(qint64 videoId) const;
    // Remembers where playback stopped. Near the start or end it is forgotten, so the video
    // starts from the beginning next time.
    void savePosition(std::int64_t videoId, double positionSeconds, double durationSeconds);

    bool backupBusy() const;
    // Saves the library to a file (a path or file: URL) in the background; answers with
    // backupFinished.
    Q_INVOKABLE void backUp(const QString& fileUrl, bool withThumbnails);
    // Checks a backup in the background and keeps a copy of it for restoreBackup; answers with
    // backupInspected.
    Q_INVOKABLE void inspectBackup(const QString& fileUrl);
    // Replaces the library with the backup last inspected; answers with restoreFinished.
    Q_INVOKABLE void restoreBackup();
    // Deletes the copy of the backup last inspected, when it won't be restored.
    Q_INVOKABLE void discardBackup();

signals:
    void statusChanged();
    void unreachableChanged();
    void unreadableChanged();
    void labelsChanged();
    void problemChanged();
    void snapshotChanged();
    // job is 0 if the worker had to be restarted: then no earlier request is answered.
    void looked(std::int64_t job, const std::vector<QByteArray>& pictures);
    void foldersChecked();
    void copiesFound(const std::vector<fezbeky::DuplicateChecker::Group>& groups);
    // The pictures for the player's strip have been made.
    void stripReady(std::int64_t videoId);
    void backupBusyChanged();
    void backupFinished(bool ok, const QString& message);
    // info holds ok, and either error or what the backup holds: created, videos, taggedVideos,
    // tags, categories, thumbnails, folders.
    void backupInspected(const QVariantMap& info);
    // The library is about to be replaced: from here on, a video number known before can mean
    // another video.
    void restoreStarted();
    void restoreFinished(bool ok, const QString& message);

private:
    void handle(const WorkerProtocol::Hello& message);
    void handle(const WorkerProtocol::Pong& message);
    void handle(const WorkerProtocol::Found& message);
    void handle(const WorkerProtocol::Scanned& message);
    void handle(const WorkerProtocol::Changed& message);
    void handle(const WorkerProtocol::Indexing& message);
    void handle(const WorkerProtocol::Indexed& message);
    void handle(const WorkerProtocol::Stripping& message);
    void handle(const WorkerProtocol::Stripped& message);
    void handle(const WorkerProtocol::IndexIdle& message);
    void handle(const WorkerProtocol::Looked& message);
    void planned(const std::vector<ScanPlan>& plans, const QHash<std::int64_t, QByteArray>& mounts,
                 const QStringList& unreachable, const QStringList& notFound, bool fullSync);
    void scanSaved(std::int64_t job, const QHash<std::int64_t, QByteArray>& mounts);
    // Shows the list, unless a scan can still change it.
    void showUnreadable();
    void answerFoldersChecked();
    void setStatus();
    void sync();
    void watchFolders();
    void requestSnapshot();
    void setBackupBusy(bool busy);
    static QString pathOf(const QString& fileUrl);
    // A path or file: URL as a full path; or problem says why it can't be a video folder.
    static QString folderOf(const QString& pathOrUrl, QString& problem);
    // Copies a backup and checks the copy. Returns what backupInspected sends.
    static QVariantMap checkedCopy(const QString& from, const QString& copy);

    AppSettings* settings_;
    LibraryWriter::Paths paths_;
    QThread thread_;
    LibraryWriter* writer_ = nullptr; // lives on thread_
    WorkerSupervisor worker_;
    DriveMonitor drives_;
    QTimer rescanTimer_;
    QTimer snapshotTimer_;
    QTimer folderCheckTimer_;
    QTimer settleTimer_; // until files still being copied are looked at again
    bool checkingPresence_ = false;
    QHash<std::int64_t, QByteArray> mounts_;
    QHash<std::int64_t, std::filesystem::path> scansRunning_; // job -> folder
    bool checkingFolders_ = false;                            // foldersChecked is owed
    QStringList unreachable_;
    QStringList notFound_;
    QStringList unreadable_;
    UnreadableFiles unreadableFound_; // becomes unreadable_ when the scans are done
    bool indexing_ = false;
    int stripsLeft_ = 0;
    QString problem_;
    std::shared_ptr<const LibrarySnapshot> snapshot_;
    QVariantList labels_;
    QThreadPool backupPool_;
    bool backupBusy_ = false;
    std::unique_ptr<QTemporaryFile> pendingRestore_; // a checked copy of the chosen backup
};

} // namespace fezbeky
