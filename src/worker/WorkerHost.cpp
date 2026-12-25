// SPDX-License-Identifier: MIT
#include "worker/WorkerHost.hpp"

#include <QCoreApplication>
#include <QMetaObject>

#include <efsw/efsw.hpp>

#include <algorithm>
#include <utility>

namespace fezbeky
{

class FolderListener : public efsw::FileWatchListener
{
public:
    explicit FolderListener(WorkerHost* host) : host_(host)
    {
    }

    void handleFileAction(efsw::WatchID, const std::string& dir, const std::string& filename,
                          efsw::Action, const std::string&) override
    {
        // Hidden files and folders are never scanned, so they are not worth a rescan.
        if (!filename.empty() && filename.front() == '.')
        {
            return;
        }
        host_->folderChanged(dir);
    }

private:
    WorkerHost* host_;
};

WorkerHost::WorkerHost(UniqueFd socket) : channel_(std::move(socket))
{
    connect(&channel_, &MessageChannel::received, this,
            [this](const QCborMap& map)
            {
                receive(map);
            });
    connect(&channel_, &MessageChannel::closed, qApp, &QCoreApplication::quit);
    changeTimer_.setSingleShot(true);
    changeTimer_.setInterval(2000);
    connect(&changeTimer_, &QTimer::timeout, this, &WorkerHost::flushChanges);
    scanThread_.setObjectName(QStringLiteral("scan"));
    indexThread_.setObjectName(QStringLiteral("index"));
    scanThread_.start(QThread::LowPriority);
    indexThread_.start(QThread::LowestPriority);
    lookThread_.setObjectName(QStringLiteral("look"));
    lookThread_.start(QThread::LowPriority);
    send(WorkerProtocol::Hello{});
}

WorkerHost::~WorkerHost()
{
    watcher_.reset();
    if (scanTask_)
    {
        scanTask_->cancel();
    }
    if (indexTask_)
    {
        indexTask_->cancel();
    }
    if (lookTask_)
    {
        lookTask_->expect(0);
    }
    gate_.setPaused(false); // so that they see it
    lookThread_.quit();
    scanThread_.quit();
    indexThread_.quit();
    scanThread_.wait();
    indexThread_.wait();
    lookThread_.wait();
}

void WorkerHost::send(const WorkerProtocol::ToApp& message)
{
    channel_.send(WorkerProtocol::encode(message));
}

void WorkerHost::receive(const QCborMap& map)
{
    const std::optional<WorkerProtocol::ToWorker> received = WorkerProtocol::decodeToWorker(map);
    if (!received)
    {
        qWarning("The app sent an unknown message");
        return;
    }
    std::visit(
        [this](const auto& message)
        {
            handle(message);
        },
        *received);
}

void WorkerHost::handle(const WorkerProtocol::Ping&)
{
    send(WorkerProtocol::Pong{});
}

void WorkerHost::handle(const WorkerProtocol::Scan& message)
{
    if (!scanTask_)
    {
        return;
    }
    scans_.push_back({message.job, message.volumeId, message.mountPoint, message.folder});
    startNextScan();
}

void WorkerHost::handle(const WorkerProtocol::Index& message)
{
    if (!indexTask_)
    {
        return;
    }
    mounts_ = message.mounts;
    startIndex();
}

void WorkerHost::handle(const WorkerProtocol::Look& message)
{
    if (!lookTask_)
    {
        return;
    }
    lookTask_->expect(message.job);
    QMetaObject::invokeMethod(lookTask_.get(),
                              [task = lookTask_.get(), message]
                              {
                                  task->run(message.job, message.file, message.timesMs);
                              });
}

void WorkerHost::handle(const WorkerProtocol::Pause& message)
{
    gate_.setPaused(message.on);
}

void WorkerHost::handle(const WorkerProtocol::Configure& message)
{
    if (scanTask_)
    {
        return;
    }
    IndexTask::Paths paths;
    paths.libraryDb = message.libraryDb;
    paths.derivedDb = message.derivedDb;
    paths.thumbnails = message.thumbnails;
    paths.previousCrashed = message.previousCrashed;
    scanTask_ = std::make_unique<ScanTask>(paths.libraryDb, gate_);
    indexTask_ = std::make_unique<IndexTask>(paths, gate_);
    scanTask_->moveToThread(&scanThread_);
    indexTask_->moveToThread(&indexThread_);
    lookTask_ = std::make_unique<LookTask>();
    lookTask_->moveToThread(&lookThread_);
    connect(lookTask_.get(), &LookTask::looked, this,
            [this](std::int64_t job, const std::vector<QByteArray>& pictures)
            {
                send(WorkerProtocol::Looked{job, pictures});
            });

    connect(scanTask_.get(), &ScanTask::found, this,
            [this](std::int64_t job, std::int64_t volumeId, const std::vector<ScanEntry>& entries)
            {
                send(WorkerProtocol::Found{job, volumeId, entries});
            });
    connect(scanTask_.get(), &ScanTask::finished, this,
            [this](std::int64_t job, std::int64_t volumeId, const QByteArray& prefix,
                   const QList<QByteArray>& unreadable, bool rootMissing, bool cancelled,
                   int settling)
            {
                // Kept small: the full list is only for display. Found on 2026-12-24: with very
                // long paths this was still too large, and the app waited for the scan forever.
                const QList<QByteArray> shown = WorkerProtocol::parts(
                    unreadable.first(std::min<qsizetype>(unreadable.size(), 100)))[0];
                send(WorkerProtocol::Scanned{.job = job,
                                             .volumeId = volumeId,
                                             .prefix = prefix,
                                             .unreadable = shown,
                                             .unreadableCount = unreadable.size(),
                                             .rootMissing = rootMissing,
                                             .cancelled = cancelled,
                                             .settling = settling});
                scanning_ = false;
                startNextScan();
            });
    connect(indexTask_.get(), &IndexTask::started, this,
            [this](std::int64_t videoId, const QByteArray& file)
            {
                indexedFile_ = file;
                send(WorkerProtocol::Indexing{videoId, file});
            });
    connect(indexTask_.get(), &IndexTask::indexed, this,
            [this](std::int64_t videoId, bool ok, const QString& error)
            {
                send(WorkerProtocol::Indexed{videoId, indexedFile_, ok, error});
            });
    connect(indexTask_.get(), &IndexTask::stripping, this,
            [this](std::int64_t videoId, const QByteArray& file, int left)
            {
                indexedFile_ = file;
                send(WorkerProtocol::Stripping{videoId, file, left});
            });
    connect(indexTask_.get(), &IndexTask::stripped, this,
            [this](std::int64_t videoId, bool ok, const QString& error)
            {
                send(WorkerProtocol::Stripped{videoId, indexedFile_, ok, error});
            });
    connect(indexTask_.get(), &IndexTask::idle, this,
            [this](int recovered, int done, int unreachable)
            {
                indexing_ = false;
                recovered_ += recovered;
                indexed_ += done;
                if (indexAgain_)
                {
                    indexAgain_ = false;
                    startIndex();
                    return;
                }
                send(WorkerProtocol::IndexIdle{std::exchange(recovered_, 0),
                                               std::exchange(indexed_, 0), unreachable});
            });
}

void WorkerHost::startNextScan()
{
    if (scanning_ || scans_.empty())
    {
        return;
    }
    scanning_ = true;
    ScanRequest request = std::move(scans_.front());
    scans_.pop_front();
    QMetaObject::invokeMethod(scanTask_.get(),
                              [task = scanTask_.get(), request]
                              {
                                  task->scan(request);
                              });
}

void WorkerHost::startIndex()
{
    if (indexing_)
    {
        indexAgain_ = true;
        indexTask_->setHurry(true); // new videos don't wait for the strips of old ones
        return;
    }
    indexing_ = true;
    indexTask_->setHurry(false);
    QMetaObject::invokeMethod(indexTask_.get(),
                              [task = indexTask_.get(), mounts = mounts_]
                              {
                                  task->run(mounts);
                              });
}

void WorkerHost::handle(const WorkerProtocol::Watch& message)
{
    watcher_.reset();
    listener_ = std::make_unique<FolderListener>(this);
    watcher_ = std::make_unique<efsw::FileWatcher>();
    watcher_->followSymlinks(false);
    for (const QByteArray& folder : message.folders)
    {
        const std::string path = folder.toStdString();
        if (watcher_->addWatch(path, listener_.get(), true) < 0)
        {
            qWarning("Cannot watch %s; changes there are found by the periodic rescan",
                     path.c_str());
        }
    }
    watcher_->watch();
}

void WorkerHost::folderChanged(const std::string& folder)
{
    QMetaObject::invokeMethod(this,
                              [this, path = QByteArray::fromStdString(folder)]
                              {
                                  changed_.insert(path);
                                  if (!changeTimer_.isActive())
                                  {
                                      changeTimer_.start();
                                  }
                              });
}

void WorkerHost::flushChanges()
{
    QList<QByteArray> folders;
    for (QByteArray folder : std::as_const(changed_))
    {
        while (folder.size() > 1 && folder.endsWith('/'))
        {
            folder.chop(1);
        }
        folders.append(folder);
    }
    changed_.clear();
    // Found on 2026-12-24: after a large copy the one message was too large and was dropped, so
    // these folders weren't noticed.
    for (const QList<QByteArray>& part : WorkerProtocol::parts(folders))
    {
        send(WorkerProtocol::Changed{part});
    }
}

} // namespace fezbeky
