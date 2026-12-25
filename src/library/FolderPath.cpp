// SPDX-License-Identifier: MIT
#include "library/FolderPath.hpp"

#include "library/SourceFile.hpp"

#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace fezbeky
{

QString FolderPath::expanded(const QString& typed)
{
    if (typed == u"~" || typed.startsWith(u"~/"))
    {
        return QDir::homePath() + typed.mid(1);
    }
    return typed;
}

QString FolderPath::existing(const QString& typed)
{
    for (const QString& text : {typed, typed.trimmed()})
    {
        const QString path = QDir::cleanPath(expanded(text));
        if (!QDir::isAbsolutePath(path))
        {
            continue;
        }
        const auto stat = SourceFile::stat(QFile::encodeName(path).toStdString());
        if (stat && stat->directory)
        {
            return path;
        }
    }
    return {};
}

QString FolderPath::nearestParent(const QString& path)
{
    QString parent = QFileInfo(QDir::cleanPath(path)).path();
    while (parent != u"/" && existing(parent).isEmpty())
    {
        parent = QFileInfo(parent).path();
    }
    return parent;
}

} // namespace fezbeky
