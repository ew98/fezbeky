// SPDX-License-Identifier: MIT
#include "ui/CommandLine.hpp"

#include "core/AppInfo.hpp"
#include "core/AppLock.hpp"
#include "core/AppPaths.hpp"
#include "db/UserDataBackup.hpp"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QFile>
#include <QTemporaryFile>

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <unistd.h>

namespace fezbeky
{

namespace
{

class Out
{
public:
    // Messages go to stderr, so that stdout can carry a backup.
    static void say(const QString& text)
    {
        std::fprintf(stderr, "%s\n", text.toLocal8Bit().constData());
    }

    static void summary(const UserDataBackup::Summary& summary)
    {
        say(QStringLiteral("  Made:        %1 by Fezbeky %2")
                .arg(summary.created, summary.appVersion));
        say(QStringLiteral("  Videos:      %1 (%2 with tags or categories)")
                .arg(summary.videos)
                .arg(summary.taggedVideos));
        say(QStringLiteral("  Tags:        %1").arg(summary.tags));
        say(QStringLiteral("  Categories:  %1").arg(summary.categories));
        say(QStringLiteral("  Thumbnails:  %1")
                .arg(summary.thumbnails > 0 ? QString::number(summary.thumbnails)
                                            : QStringLiteral("not included")));
        for (const QString& folder : summary.folders)
        {
            say(QStringLiteral("  Folder:      %1").arg(folder));
        }
    }
};

class Streams
{
public:
    // Reads a descriptor to its end; a pipe can be empty for a while before data arrives.
    static bool copy(int from, QFile& to)
    {
        QByteArray buffer(1 << 20, Qt::Uninitialized);
        for (;;)
        {
            const ssize_t got = ::read(from, buffer.data(), static_cast<size_t>(buffer.size()));
            if (got < 0 && errno == EINTR)
            {
                continue;
            }
            if (got < 0)
            {
                return false;
            }
            if (got == 0)
            {
                return true;
            }
            if (to.write(buffer.constData(), got) != got)
            {
                return false;
            }
        }
    }

    // Copies a whole file to an open descriptor.
    static bool copy(const QString& from, int to)
    {
        QFile file(from);
        if (!file.open(QIODevice::ReadOnly))
        {
            return false;
        }
        while (!file.atEnd())
        {
            const QByteArray chunk = file.read(1 << 20);
            const char* data = chunk.constData();
            qsizetype left = chunk.size();
            while (left > 0)
            {
                const ssize_t done = ::write(to, data, static_cast<size_t>(left));
                if (done < 0 && errno == EINTR)
                {
                    continue;
                }
                if (done <= 0)
                {
                    return false;
                }
                data += done;
                left -= done;
            }
        }
        return true;
    }
};

UserDataBackup::Paths appPaths()
{
    return {AppPaths::libraryDatabase(), AppPaths::derivedDatabase(), AppPaths::thumbnailDir(),
            AppPaths::configDir() / "settings.ini"};
}

} // namespace

bool CommandLine::wanted(int argc, char* argv[])
{
    for (int i = 1; i < argc; ++i)
    {
        const QByteArray arg(argv[i]);
        if (arg == "--backup" || arg == "--restore" || arg == "--backup-info" || arg == "--help" ||
            arg == "-h" || arg == "--version" || arg == "-v" || arg.startsWith("--backup=") ||
            arg.startsWith("--restore=") || arg.startsWith("--backup-info="))
        {
            return true;
        }
    }
    return false;
}

int CommandLine::run()
{
    QCommandLineParser parser;
    parser.setApplicationDescription(
        QStringLiteral(
            "Browse, play and search your local videos.\n\n"
            "Without options, the app's window opens. The options below work without a window.\n"
            "Use - as the file to write a backup to standard output or read one from standard "
            "input,\n"
            "which is how to use them from the Flatpak, since it can't write to your folders:\n"
            "  flatpak run %1 --backup - > fezbeky-backup.db\n"
            "  flatpak run %1 --restore - < fezbeky-backup.db")
            .arg(QString::fromLatin1(AppInfo::kAppId)));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption backupOption(
        QStringLiteral("backup"),
        QStringLiteral(
            "Save tags, categories, folders, watch positions, settings and thumbnails to <file>."),
        QStringLiteral("file"));
    const QCommandLineOption thumbnailsOption(
        QStringLiteral("without-thumbnails"),
        QStringLiteral("With --backup: leave out thumbnails and video details, for a smaller file. "
                       "They are made again after a restore."));
    const QCommandLineOption restoreOption(
        QStringLiteral("restore"),
        QStringLiteral("Replace the library with the backup in <file>. The app must be closed. The "
                       "current library is kept beside it."),
        QStringLiteral("file"));
    const QCommandLineOption mapOption(
        QStringLiteral("map-folder"),
        QStringLiteral("With --restore: the video folder <old> is at <new> on this machine. Can be "
                       "given more than once. Folders on USB drives are found without this."),
        QStringLiteral("old=new"));
    const QCommandLineOption keepSettingsOption(
        QStringLiteral("keep-settings"),
        QStringLiteral("With --restore: keep this machine's settings and folder list."));
    const QCommandLineOption infoOption(QStringLiteral("backup-info"),
                                        QStringLiteral("Check a backup and show what is in it."),
                                        QStringLiteral("file"));
    parser.addOptions(
        {backupOption, thumbnailsOption, restoreOption, mapOption, keepSettingsOption, infoOption});
    parser.process(*QCoreApplication::instance());

    try
    {
        AppPaths::createAll();
    }
    catch (const std::exception& error)
    {
        Out::say(QStringLiteral("Could not create the app's folders: %1")
                     .arg(QString::fromLocal8Bit(error.what())));
        return 1;
    }
    if (parser.isSet(backupOption))
    {
        return backup(parser.value(backupOption), !parser.isSet(thumbnailsOption));
    }
    if (parser.isSet(restoreOption))
    {
        return restore(parser.value(restoreOption), parser.values(mapOption),
                       parser.isSet(keepSettingsOption));
    }
    if (parser.isSet(infoOption))
    {
        return info(parser.value(infoOption));
    }
    parser.showHelp(0);
}

int CommandLine::backup(const QString& target, bool withThumbnails)
{
    const bool toStdout = target == u"-";
    if (toStdout && ::isatty(STDOUT_FILENO))
    {
        Out::say(QStringLiteral(
            "Send the backup to a file, for example: --backup - > fezbeky-backup.db"));
        return 2;
    }
    QTemporaryFile temporary(
        QFile::decodeName((AppPaths::cacheDir() / "backup-XXXXXX.db").c_str()));
    if (toStdout && !temporary.open())
    {
        Out::say(
            QStringLiteral("Could not make a temporary file: %1").arg(temporary.errorString()));
        return 1;
    }
    const QString file = toStdout ? temporary.fileName() : target;
    try
    {
        const UserDataBackup::Summary summary =
            UserDataBackup(appPaths())
                .create(QFile::encodeName(file).toStdString(), withThumbnails);
        if (toStdout && !Streams::copy(file, STDOUT_FILENO))
        {
            Out::say(QStringLiteral("Could not write the backup: %1")
                         .arg(QString::fromLocal8Bit(std::strerror(errno))));
            return 1;
        }
        Out::say(toStdout ? QStringLiteral("Backup written:")
                          : QStringLiteral("Backup written to %1:").arg(file));
        Out::summary(summary);
        return 0;
    }
    catch (const BackupError& error)
    {
        Out::say(QString::fromUtf8(error.what()));
        if (!toStdout &&
            QString::fromUtf8(error.what()).contains(QStringLiteral("could not be made")))
        {
            Out::say(
                QStringLiteral("If you are using the Flatpak, write to standard output instead: "
                               "--backup - > fezbeky-backup.db"));
        }
        return 1;
    }
}

int CommandLine::restore(const QString& source, const QStringList& maps, bool keepSettings)
{
    const AppLock lock(AppPaths::dataDir() / "app.lock");
    if (lock.error())
    {
        Out::say(QStringLiteral("Can't write to %1: %2")
                     .arg(QFile::decodeName(AppPaths::dataDir().c_str()),
                          QString::fromStdString(lock.error().message())));
        return 1;
    }
    if (!lock.isHeld())
    {
        Out::say(QStringLiteral(
            "Close Fezbeky first: the library can't be replaced while the app is open."));
        return 1;
    }
    UserDataBackup::RestoreOptions options;
    options.keepSettings = keepSettings;
    for (const QString& map : maps)
    {
        const qsizetype equals = map.indexOf(u'=');
        if (equals <= 0 || equals == map.size() - 1)
        {
            Out::say(QStringLiteral("--map-folder needs old=new, for example "
                                    "--map-folder OLD-PATH=NEW-PATH"));
            return 2;
        }
        const auto clean = [](QString path)
        {
            while (path.size() > 1 && path.endsWith(u'/'))
            {
                path.chop(1);
            }
            return path;
        };
        options.folderMap[clean(map.left(equals))] = clean(map.mid(equals + 1));
    }

    QTemporaryFile temporary(
        QFile::decodeName((AppPaths::cacheDir() / "restore-XXXXXX.db").c_str()));
    QString file = source;
    if (source == u"-")
    {
        if (::isatty(STDIN_FILENO) || !temporary.open())
        {
            Out::say(QStringLiteral(
                "Send the backup on standard input, for example: --restore - < fezbeky-backup.db"));
            return 2;
        }
        if (!Streams::copy(STDIN_FILENO, temporary))
        {
            Out::say(QStringLiteral("Could not read the backup: %1")
                         .arg(QString::fromLocal8Bit(std::strerror(errno))));
            return 1;
        }
        temporary.flush();
        file = temporary.fileName();
    }
    try
    {
        const UserDataBackup::RestoreResult result =
            UserDataBackup(appPaths()).restore(QFile::encodeName(file).toStdString(), options);
        Out::say(QStringLiteral("Library restored:"));
        Out::summary(result.summary);
        if (!result.previousLibrary.empty())
        {
            Out::say(QStringLiteral("The library it replaced was kept as %1")
                         .arg(QFile::decodeName(result.previousLibrary.c_str())));
        }
        for (const QString& folder : result.missingFolders)
        {
            Out::say(
                QStringLiteral(
                    "Not found here: %1\n  If it is on a USB drive, it is found by the drive "
                    "when you connect it. Otherwise restore again with --map-folder %1=<where it "
                    "is now>, or change it in Settings.")
                    .arg(folder));
        }
        Out::say(QStringLiteral(
            "Start Fezbeky to see it. Videos are matched by their content, so moved and "
            "renamed files get their tags back on the first scan."));
        return 0;
    }
    catch (const BackupError& error)
    {
        Out::say(QStringLiteral("Nothing was changed. %1").arg(QString::fromUtf8(error.what())));
        return 1;
    }
}

int CommandLine::info(const QString& source)
{
    try
    {
        Out::summary(UserDataBackup::inspect(QFile::encodeName(source).toStdString()));
        return 0;
    }
    catch (const BackupError& error)
    {
        Out::say(QString::fromUtf8(error.what()));
        return 1;
    }
}

} // namespace fezbeky
