// SPDX-License-Identifier: MIT
#pragma once

#include <QStringList>

#include <filesystem>
#include <vector>

namespace fezbeky
{

// The files and folders that scans could not read. A scan knows only about its own folder, so its
// result replaces what was known about that folder and leaves the rest.
class UnreadableFiles
{
public:
    void replace(const std::filesystem::path& folder, const QStringList& unreadable);
    // Forgets everything outside these folders.
    void keepOnly(const std::vector<std::filesystem::path>& folders);
    void clear();
    const QStringList& list() const;

private:
    static bool isInside(const QString& path, const std::filesystem::path& folder);

    QStringList list_;
};

} // namespace fezbeky
