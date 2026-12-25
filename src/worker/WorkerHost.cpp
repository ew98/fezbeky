// SPDX-License-Identifier: MIT
#include "worker/WorkerHost.hpp"

#include "index/WorkerProtocol.hpp"

#include <QCborArray>
#include <QCoreApplication>
#include <QMetaObject>

#include <efsw/efsw.hpp>

#include <algorithm>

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
            [this](const QCborMap& message)
            {
                handle(message);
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
    channel_.send({{QStringLiteral("type"), QStringLiteral("hello")}});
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

void WorkerHost::handle(const QCborMap& message)
{
    const QString type = message[QStringLiteral("type")].toString();
    if (type == u"ping")
    {
        channel_.send({{QStringLiteral("type"), QStringLiteral("pong")}});
    }
    else if (type == u"configure")
    {
        configure(message);
    }
    else if (type == u"scan" && scanTask_)
    {
        ScanRequest request;
        request.job = message[QStringLiteral("job")].toInteger();
        request.volumeId = message[QStringLiteral("volume")].toInteger();
        request.mountPoint = WorkerProtocol::path(message[QStringLiteral("mount")]);
        request.folder = WorkerProtocol::path(message[QStringLiteral("folder")]);
        scans_.push_back(std::move(request));
        startNextScan();
    }
    else if (type == u"index" && indexTask_)
    {
        mounts_.clear();
        for (const QCborValue& item : message[QStringLiteral("mounts")].toArray())
        {
            const QCborMap mount = item.toMap();
            mounts_.insert(mount[QStringLiteral("volume")].toInteger(),
                           mount[QStringLiteral("path")].toByteArray());
        }
        startIndex();
    }
    else if (type == u"look" && lookTask_)
    {
        const std::int64_t job = message[QStringLiteral("job")].toInteger();
        std::vector<std::int64_t> times;
        for (const QCborValue& time : message[QStringLiteral("times")].toArray())
        {
            times.push_back(time.toInteger());
        }
        lookTask_->expect(job);
        QMetaObject::invokeMethod(lookTask_.get(),
                                  [task = lookTask_.get(), job, times,
                                   file = WorkerProtocol::path(message[QStringLiteral("file")])]
                                  {
                                      task->run(job, file, times);
                                  });
    }
    else if (type == u"pause")
    {
        gate_.setPaused(message[QStringLiteral("on")].toBool());
    }
    else if (type == u"watch")
    {
        watch(message[QStringLiteral("folders")].toArray());
    }
}

void WorkerHost::configure(const QCborMap& message)
{
    if (scanTask_)
    {
        return;
    }
    IndexTask::Paths paths;
    paths.libraryDb = WorkerProtocol::path(message[QStringLiteral("library")]);
    paths.derivedDb = WorkerProtocol::path(message[QStringLiteral("derived")]);
    paths.thumbnails = WorkerProtocol::path(message[QStringLiteral("thumbnails")]);
    paths.previousCrashed = message[QStringLiteral("previousCrashed")].toBool();
    scanTask_ = std::make_unique<ScanTask>(paths.libraryDb, gate_);
    indexTask_ = std::make_unique<IndexTask>(paths, gate_);
    scanTask_->moveToThread(&scanThread_);
    indexTask_->moveToThread(&indexThread_);
    lookTask_ = std::make_unique<LookTask>();
    lookTask_->moveToThread(&lookThread_);
    connect(lookTask_.get(), &LookTask::looked, this,
            [this](std::int64_t job, const std::vector<QByteArray>& pictures)
            {
                QCborArray list;
                for (const QByteArray& picture : pictures)
                {
                    list.append(picture);
                }
                channel_.send({{QStringLiteral("type"), QStringLiteral("looked")},
                               {QStringLiteral("job"), static_cast<qint64>(job)},
                               {QStringLiteral("pictures"), list}});
            });

    connect(scanTask_.get(), &ScanTask::found, this,
            [this](std::int64_t job, std::int64_t volumeId, const std::vector<ScanEntry>& entries)
            {
                channel_.send({{QStringLiteral("type"), QStringLiteral("found")},
                               {QStringLiteral("job"), static_cast<qint64>(job)},
                               {QStringLiteral("volume"), static_cast<qint64>(volumeId)},
                               {QStringLiteral("entries"), WorkerProtocol::encode(entries)}});
            });
    connect(scanTask_.get(), &ScanTask::finished, this,
            [this](std::int64_t job, std::int64_t volumeId, const QByteArray& prefix,
                   const QList<QByteArray>& unreadable, bool rootMissing, bool cancelled,
                   int settling)
            {
                // Kept small: the full list is only for display. Found on 2026-12-24: with very
                // long paths this was still too large, and the app waited for the scan forever.
                const QCborArray paths = WorkerProtocol::parts(
                    unreadable.first(std::min<qsizetype>(unreadable.size(), 100)))[0];
                channel_.send({{QStringLiteral("type"), QStringLiteral("scanned")},
                               {QStringLiteral("job"), static_cast<qint64>(job)},
                               {QStringLiteral("volume"), static_cast<qint64>(volumeId)},
                               {QStringLiteral("prefix"), prefix},
                               {QStringLiteral("unreadable"), paths},
                               {QStringLiteral("unreadableCount"), unreadable.size()},
                               {QStringLiteral("rootMissing"), rootMissing},
                               {QStringLiteral("cancelled"), cancelled},
                               {QStringLiteral("settling"), settling}});
                scanning_ = false;
                startNextScan();
            });
    connect(indexTask_.get(), &IndexTask::started, this,
            [this](std::int64_t videoId, const QByteArray& file)
            {
                indexedFile_ = file;
                channel_.send({{QStringLiteral("type"), QStringLiteral("indexing")},
                               {QStringLiteral("file"), file},
                               {QStringLiteral("video"), static_cast<qint64>(videoId)}});
            });
    connect(indexTask_.get(), &IndexTask::indexed, this,
            [this](std::int64_t videoId, bool ok, const QString& error)
            {
                channel_.send({{QStringLiteral("type"), QStringLiteral("indexed")},
                               {QStringLiteral("file"), indexedFile_},
                               {QStringLiteral("video"), static_cast<qint64>(videoId)},
                               {QStringLiteral("ok"), ok},
                               {QStringLiteral("error"), error}});
            });
    connect(indexTask_.get(), &IndexTask::stripping, this,
            [this](std::int64_t videoId, const QByteArray& file, int left)
            {
                indexedFile_ = file;
                channel_.send({{QStringLiteral("type"), QStringLiteral("stripping")},
                               {QStringLiteral("file"), file},
                               {QStringLiteral("video"), static_cast<qint64>(videoId)},
                               {QStringLiteral("left"), left}});
            });
    connect(indexTask_.get(), &IndexTask::stripped, this,
            [this](std::int64_t videoId, bool ok, const QString& error)
            {
                channel_.send({{QStringLiteral("type"), QStringLiteral("stripped")},
                               {QStringLiteral("file"), indexedFile_},
                               {QStringLiteral("video"), static_cast<qint64>(videoId)},
                               {QStringLiteral("ok"), ok},
                               {QStringLiteral("error"), error}});
            });
    connect(indexTask_.get(), &IndexTask::idle, this,
            [this](int recovered, int done, int unreachable)
            {
                indexing_ = false;
                if (indexAgain_)
                {
                    indexAgain_ = false;
                    startIndex();
                    return;
                }
                channel_.send({{QStringLiteral("type"), QStringLiteral("indexIdle")},
                               {QStringLiteral("recovered"), recovered},
                               {QStringLiteral("done"), done},
                               {QStringLiteral("unreachable"), unreachable}});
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

void WorkerHost::watch(const QCborArray& folders)
{
    watcher_.reset();
    listener_ = std::make_unique<FolderListener>(this);
    watcher_ = std::make_unique<efsw::FileWatcher>();
    watcher_->followSymlinks(false);
    for (const QCborValue& folder : folders)
    {
        const std::string path = folder.toByteArray().toStdString();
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
    for (const QCborArray& part : WorkerProtocol::parts(folders))
    {
        channel_.send({{QStringLiteral("type"), QStringLiteral("changed")},
                       {QStringLiteral("folders"), part}});
    }
}

} // namespace fezbeky
