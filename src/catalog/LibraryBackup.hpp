// SPDX-License-Identifier: MIT
#pragma once

#include "catalog/LibraryWriter.hpp"
#include "core/AppSettings.hpp"

#include <QObject>
#include <QTemporaryFile>
#include <QThreadPool>
#include <QVariantMap>

#include <memory>

namespace fezbeky
{

// Saves the library in one file, and checks such a file before it replaces the library. Works in
// the background, on one thing at a time; whatever is asked while it is busy is ignored.
class LibraryBackup : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

public:
    LibraryBackup(AppSettings& settings, LibraryWriter::Paths paths, QObject* parent = nullptr);
    ~LibraryBackup() override;

    bool busy() const;
    // Saves the library to a file (a path or file: URL); answers with finished.
    Q_INVOKABLE void backUp(const QString& fileUrl, bool withThumbnails);
    // Checks a backup and keeps a copy of it for restore; answers with inspected.
    Q_INVOKABLE void inspect(const QString& fileUrl);
    // Replaces the library with the backup last inspected; answers with restoreFinished.
    Q_INVOKABLE void restore();
    // Deletes the copy of the backup last inspected, when it won't be restored.
    Q_INVOKABLE void discard();

    // For whoever does what restoreRequested asks: the library was replaced, or could not be.
    void finishRestore(bool ok, const QString& message);

signals:
    void busyChanged();
    void finished(bool ok, const QString& message);
    // info holds ok, and either error or what the backup holds: created, videos, taggedVideos,
    // tags, categories, thumbnails, folders.
    void inspected(const QVariantMap& info);
    // The library should be replaced with this file. Only its owner can do that, because nothing
    // else may use the library meanwhile. Answered with finishRestore.
    void restoreRequested(const QString& file);
    void restoreFinished(bool ok, const QString& message);

private:
    void setBusy(bool busy);
    static QString pathOf(const QString& fileUrl);
    // Copies a backup and checks the copy. Returns what inspected sends.
    static QVariantMap checkedCopy(const QString& from, const QString& copy);

    AppSettings& settings_;
    LibraryWriter::Paths paths_;
    QThreadPool pool_;
    bool busy_ = false;
    std::unique_ptr<QTemporaryFile> pendingRestore_; // a checked copy of the chosen backup
};

} // namespace fezbeky
