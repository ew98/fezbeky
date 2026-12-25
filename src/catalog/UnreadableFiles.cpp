// SPDX-License-Identifier: MIT
#include "catalog/UnreadableFiles.hpp"

#include <QFile>

#include <algorithm>

namespace fezbeky
{

void UnreadableFiles::replace(const std::filesystem::path& folder, const QStringList& unreadable)
{
    list_.removeIf(
        [&folder](const QString& path)
        {
            return isInside(path, folder);
        });
    list_.append(unreadable);
}

void UnreadableFiles::keepOnly(const std::vector<std::filesystem::path>& folders)
{
    list_.removeIf(
        [&folders](const QString& path)
        {
            return std::none_of(folders.begin(), folders.end(),
                                [&path](const std::filesystem::path& folder)
                                {
                                    return isInside(path, folder);
                                });
        });
}

void UnreadableFiles::clear()
{
    list_.clear();
}

const QStringList& UnreadableFiles::list() const
{
    return list_;
}

bool UnreadableFiles::isInside(const QString& path, const std::filesystem::path& folder)
{
    const QString name = QFile::decodeName(folder.c_str());
    return path == name || path.startsWith(name.endsWith(u'/') ? name : name + u'/');
}

} // namespace fezbeky
