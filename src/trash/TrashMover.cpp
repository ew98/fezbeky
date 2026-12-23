// SPDX-License-Identifier: MIT
#include "trash/TrashMover.hpp"

#include "library/SourceFile.hpp"
#include "trash/FileTrash.hpp"

#include <algorithm>
#include <iterator>
#include <utility>

namespace fezbeky
{

TrashMover::TrashMover(FileTrash& trash, QObject* parent) : QObject(parent), trash_(trash)
{
    lookTimer_.setInterval(250);
    connect(&lookTimer_, &QTimer::timeout, this, &TrashMover::look);
    connect(&trash_, &FileTrash::asked, this, &TrashMover::answered);
}

void TrashMover::move(std::vector<std::filesystem::path> files)
{
    if (isMoving() || files.empty())
    {
        return;
    }
    files_ = files;
    trash_.request(files); // not files_, which an answer can clear at once
}

bool TrashMover::isMoving() const
{
    return !files_.empty();
}

void TrashMover::setTimeout(int ms)
{
    timeoutMs_ = ms;
}

QString TrashMover::failedText(const QString& error)
{
    return tr("Nothing was moved. The Files app, which moves files to the Trash, can't be reached: "
              "%1")
        .arg(error);
}

QString TrashMover::stillThereText(int count)
{
    return tr("Still in place: %1. The Files app may be asking you something, or may not be "
              "allowed to move them.")
        .arg(count);
}

void TrashMover::answered(bool ok, const QString& error)
{
    if (!isMoving())
    {
        return;
    }
    if (!ok)
    {
        qWarning("The file manager did not take the request: %s", qPrintable(error));
        files_.clear();
        emit failed(error);
        return;
    }
    sinceAnswer_.start();
    lookTimer_.start();
}

void TrashMover::look()
{
    std::vector<std::filesystem::path> gone;
    std::copy_if(files_.begin(), files_.end(), std::back_inserter(gone), &SourceFile::isGone);
    const auto stillThere = static_cast<int>(files_.size() - gone.size());
    if (stillThere > 0 && sinceAnswer_.elapsed() < timeoutMs_)
    {
        return;
    }
    lookTimer_.stop();
    files_.clear();
    emit finished(gone, stillThere);
}

} // namespace fezbeky
