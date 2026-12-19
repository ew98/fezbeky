// SPDX-License-Identifier: MIT
#pragma once

#include <filesystem>

namespace fezbeky
{

// The only source of writable locations in the app.
class AppPaths
{
public:
    static std::filesystem::path dataDir();
    static std::filesystem::path configDir();
    static std::filesystem::path cacheDir();
    static std::filesystem::path runtimeDir();

    static std::filesystem::path libraryDatabase();
    static std::filesystem::path derivedDatabase();
    static std::filesystem::path comparisonDatabase();
    static std::filesystem::path thumbnailDir();
    static std::filesystem::path modelDir();
    static std::filesystem::path logDir();
    static std::filesystem::path logFile();

    // Creates every directory above. Throws std::filesystem::filesystem_error on failure.
    static void createAll();
};

} // namespace fezbeky
