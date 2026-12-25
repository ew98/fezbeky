// SPDX-License-Identifier: MIT
#pragma once

#include <QString>
#include <QStringList>

#include <filesystem>
#include <map>
#include <stdexcept>

namespace fezbeky
{

class Database;

class BackupError : public std::runtime_error
{
public:
    using std::runtime_error::runtime_error;
};

// Saves and restores the user's library: tags, categories, video identities, folders, watch
// positions and settings, optionally with thumbnails and video details. A backup is one SQLite
// file, so it can be checked for damage before anything is replaced.
class UserDataBackup
{
public:
    static constexpr int kFormat = 1;

    struct Paths
    {
        std::filesystem::path libraryDb;
        std::filesystem::path derivedDb;
        std::filesystem::path thumbnails;
        std::filesystem::path settings;
    };

    struct Summary
    {
        QString created;
        QString appVersion;
        int schema = 0;
        int videos = 0;
        int taggedVideos = 0;
        int tags = 0;
        int categories = 0;
        int thumbnails = 0;
        QStringList folders;
    };

    struct RestoreOptions
    {
        // Video folder paths on the old machine -> the same folders here.
        std::map<QString, QString> folderMap;
        bool keepSettings = false;
    };

    struct RestoreResult
    {
        Summary summary;
        std::filesystem::path previousLibrary; // where the replaced library was kept, if any
        QStringList missingFolders;            // folders in the restored list that aren't here
    };

    explicit UserDataBackup(Paths paths);

    // Safe while the app is running: it reads a consistent snapshot. Throws BackupError.
    Summary create(const std::filesystem::path& out, bool withThumbnails) const;
    static Summary inspect(const std::filesystem::path& backup);
    // Copies a whole file into one that exists or is created, by writing into it rather than
    // replacing it: a file chosen in the desktop's file dialog from inside the Flatpak is the
    // only file there that the app may write, so no file can be made beside it.
    static void copyInto(const QString& from, const QString& to);
    // The app must not be running. Throws BackupError, and changes nothing if the backup is
    // damaged or from a newer version of the app.
    RestoreResult restore(const std::filesystem::path& backup, const RestoreOptions& options) const;

private:
    // Makes the thumbnails folder hold what the backup holds, which can be nothing.
    void restorePictures(Database& source) const;

    Paths paths_;
};

} // namespace fezbeky
