// SPDX-License-Identifier: MIT
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>

#include <filesystem>
#include <vector>

namespace fezbeky
{

class FileTrash;

// Has the file manager move files to the Trash, and watches until they are gone. The file manager
// only says that it took the request, not when it is done.
class TrashMover : public QObject
{
    Q_OBJECT

public:
    // trash has to outlive the mover.
    explicit TrashMover(FileTrash& trash, QObject* parent = nullptr);

    // Every move is answered once, with finished or failed. Ignored without files, or while the
    // last ones are still being moved.
    void move(std::vector<std::filesystem::path> files);
    bool isMoving() const;
    // How long to wait for files that stay where they are.
    void setTimeout(int ms);

    // For the user: why nothing was moved, and what it can mean that files are still there.
    static QString failedText(const QString& error);
    static QString stillThereText(int count);

signals:
    // Every file has gone, or the wait is over.
    void finished(const std::vector<std::filesystem::path>& gone, int stillThere);
    // The file manager can't be reached, so nothing was moved.
    void failed(const QString& error);

private:
    void answered(bool ok, const QString& error);
    void look();

    FileTrash& trash_;
    std::vector<std::filesystem::path> files_; // being moved
    QTimer lookTimer_;
    QElapsedTimer sinceAnswer_;
    int timeoutMs_ = 60000;
};

} // namespace fezbeky
