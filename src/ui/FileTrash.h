// SPDX-License-Identifier: MIT
#pragma once

#include <QByteArray>
#include <QObject>

#include <filesystem>
#include <vector>

namespace fezbeky
{

// Asks the desktop's file manager (Files, also known as Nautilus) to move files to the Trash. The
// app never changes a video folder itself and has no permission to: the file manager does it as the
// user, and records where each file was so that it can be restored.
class FileTrash : public QObject
{
    Q_OBJECT

public:
    using QObject::QObject;

    // Answers with asked. That only means the file manager took the request: it works on its own
    // from there, so the caller has to see for itself which files have gone.
    virtual void request(const std::vector<std::filesystem::path>& files);

    // Opens the Trash in a Files window: the Trash of every mounted drive, where files can be put
    // back. Answers with shown.
    virtual void show();

    static QByteArray uri(const std::filesystem::path& file);

signals:
    void asked(bool ok, const QString& error);
    void shown(bool ok, const QString& error);
};

} // namespace fezbeky
