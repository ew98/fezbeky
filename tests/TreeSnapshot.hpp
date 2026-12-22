// SPDX-License-Identifier: MIT
#pragma once

#include <QString>
#include <QStringList>

#include <filesystem>
#include <sys/stat.h>
#include <vector>

// Everything the app could change about a folder tree: names, types, sizes, permissions, owners
// and all three timestamps, of every file and folder.
class TreeSnapshot
{
public:
    static QStringList take(const std::filesystem::path& root)
    {
        // Listed first and recorded after, because listing a folder can move its own access time.
        std::vector<std::filesystem::path> paths{root};
        for (const auto& entry : std::filesystem::recursive_directory_iterator(
                 root, std::filesystem::directory_options::skip_permission_denied))
        {
            paths.push_back(entry.path());
        }
        QStringList lines;
        for (const auto& path : paths)
        {
            add(root, path, lines);
        }
        lines.sort();
        return lines;
    }

private:
    static void add(const std::filesystem::path& root, const std::filesystem::path& path,
                    QStringList& lines)
    {
        struct stat info
        {
        };
        ::lstat(path.c_str(), &info);
        lines.append(QStringLiteral("%1 mode=%2 uid=%3 size=%4 m=%5.%6 c=%7.%8 a=%9.%10")
                         .arg(QString::fromStdString(path.lexically_relative(root).native()))
                         .arg(info.st_mode, 0, 8)
                         .arg(info.st_uid)
                         .arg(info.st_size)
                         .arg(info.st_mtim.tv_sec)
                         .arg(info.st_mtim.tv_nsec)
                         .arg(info.st_ctim.tv_sec)
                         .arg(info.st_ctim.tv_nsec)
                         .arg(info.st_atim.tv_sec)
                         .arg(info.st_atim.tv_nsec));
    }
};
