// SPDX-License-Identifier: MIT
#include "core/AppPaths.hpp"

#include "core/AppInfo.hpp"

#include <QFile>
#include <QStandardPaths>

namespace fezbeky
{

namespace
{

class Locator
{
public:
    // The generic locations are used with our own folder name, because Qt's app-specific ones
    // would add the organisation and display name.
    static std::filesystem::path find(QStandardPaths::StandardLocation location)
    {
        const QByteArray base = QFile::encodeName(QStandardPaths::writableLocation(location));
        return std::filesystem::path(base.toStdString()) / AppInfo::kName;
    }
};

} // namespace

std::filesystem::path AppPaths::dataDir()
{
    return Locator::find(QStandardPaths::GenericDataLocation);
}

std::filesystem::path AppPaths::configDir()
{
    return Locator::find(QStandardPaths::GenericConfigLocation);
}

std::filesystem::path AppPaths::cacheDir()
{
    return Locator::find(QStandardPaths::GenericCacheLocation);
}

std::filesystem::path AppPaths::runtimeDir()
{
    return Locator::find(QStandardPaths::RuntimeLocation);
}

std::filesystem::path AppPaths::libraryDatabase()
{
    return dataDir() / "library.db";
}

std::filesystem::path AppPaths::derivedDatabase()
{
    return dataDir() / "derived.db";
}

std::filesystem::path AppPaths::comparisonDatabase()
{
    return dataDir() / "comparisons.db";
}

std::filesystem::path AppPaths::thumbnailDir()
{
    return dataDir() / "thumbnails";
}

std::filesystem::path AppPaths::modelDir()
{
    return dataDir() / "models";
}

std::filesystem::path AppPaths::logDir()
{
    return dataDir() / "logs";
}

std::filesystem::path AppPaths::logFile()
{
    return logDir() / "fezbeky.log";
}

void AppPaths::createAll()
{
    for (const auto& dir :
         {dataDir(), configDir(), cacheDir(), runtimeDir(), thumbnailDir(), modelDir(), logDir()})
    {
        std::filesystem::create_directories(dir);
    }
    // The log names the user's files.
    std::filesystem::permissions(logDir(), std::filesystem::perms::owner_all);
}

} // namespace fezbeky
