// SPDX-License-Identifier: MIT
#include "ui/LogFolder.hpp"

#include "core/AppLog.hpp"

#include <QDesktopServices>
#include <QFile>
#include <QUrl>

namespace fezbeky
{

LogFolder::LogFolder(const std::filesystem::path& folder, QObject* parent)
    : QObject(parent), path_(QFile::decodeName(folder.c_str()))
{
}

QString LogFolder::path() const
{
    return path_;
}

bool LogFolder::open() const
{
    return QDesktopServices::openUrl(QUrl::fromLocalFile(path_));
}

void LogFolder::clear()
{
    AppLog::clear();
    qInfo("The log was cleared");
}

} // namespace fezbeky
