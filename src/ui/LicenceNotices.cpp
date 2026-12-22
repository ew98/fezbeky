// SPDX-License-Identifier: MIT
#include "ui/LicenceNotices.hpp"

#include <QFile>

#include <utility>

namespace fezbeky
{

LicenceNotices::LicenceNotices(QString file, QObject* parent)
    : QObject(parent), file_(std::move(file))
{
}

bool LicenceNotices::available() const
{
    return QFile::exists(file_);
}

QStringList LicenceNotices::lines() const
{
    QFile file(file_);
    if (!file.open(QIODevice::ReadOnly))
    {
        qWarning("Cannot read the licence notices: %s", qPrintable(file.errorString()));
        return {};
    }
    return QString::fromUtf8(file.readAll()).split(u'\n');
}

} // namespace fezbeky
