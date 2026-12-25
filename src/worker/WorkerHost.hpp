// SPDX-License-Identifier: MIT
#pragma once

#include "index/WorkerProtocol.hpp"
#include "ipc/MessageChannel.hpp"
#include "worker/IndexTask.hpp"
#include "worker/LookTask.hpp"
#include "worker/PauseGate.hpp"
#include "worker/ScanTask.hpp"

#include <QObject>
#include <QSet>
#include <QThread>
#include <QTimer>

#include <deque>
#include <memory>

namespace efsw
{
class FileWatcher;
}

namespace fezbeky
{

class FolderListener;

// The worker process: scans folders, watches them for changes, and reads untrusted video files
// so that a file that crashes FFmpeg cannot take the app down.
class WorkerHost : public QObject
{
    Q_OBJECT

public:
    explicit WorkerHost(UniqueFd socket);
    ~WorkerHost() override;

    // Called from efsw's thread.
    void folderChanged(const std::string& folder);

private:
    void receive(const QCborMap& map);
    void handle(const WorkerProtocol::Configure& message);
    void handle(const WorkerProtocol::Scan& message);
    void handle(const WorkerProtocol::Index& message);
    void handle(const WorkerProtocol::Pause& message);
    void handle(const WorkerProtocol::Watch& message);
    void handle(const WorkerProtocol::Look& message);
    void handle(const WorkerProtocol::Ping& message);
    void send(const WorkerProtocol::ToApp& message);
    void startNextScan();
    void startIndex();
    void flushChanges();

    MessageChannel channel_;
    PauseGate gate_; // before the tasks, which use it
    QThread scanThread_;
    QThread indexThread_;
    QThread lookThread_;
    std::unique_ptr<ScanTask> scanTask_;
    std::unique_ptr<IndexTask> indexTask_;
    std::unique_ptr<LookTask> lookTask_;
    std::deque<ScanRequest> scans_;
    bool scanning_ = false;
    bool indexing_ = false;
    QByteArray indexedFile_; // the last one the index task began
    bool indexAgain_ = false;
    // Of the runs that finished early, for the message once there is nothing left to do.
    int recovered_ = 0;
    int indexed_ = 0;
    QHash<std::int64_t, QByteArray> mounts_;

    std::unique_ptr<FolderListener> listener_;
    std::unique_ptr<efsw::FileWatcher> watcher_;
    QSet<QByteArray> changed_;
    QTimer changeTimer_;
};

} // namespace fezbeky
