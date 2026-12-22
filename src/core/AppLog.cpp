// SPDX-License-Identifier: MIT
#include "core/AppLog.hpp"

#include <QByteArray>
#include <QDateTime>
#include <QString>

#include <atomic>
#include <cerrno>
#include <mutex>
#include <string>
#include <system_error>

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fezbeky
{

namespace
{

constexpr const char* kVariable = "FEZBEKY_LOG";

class LogFile
{
public:
    // Never destroyed: messages can still come while the process is ending.
    static LogFile& instance()
    {
        static LogFile* const file = new LogFile;
        return *file;
    }

    bool open(const std::filesystem::path& path, const char* role, qint64 maxBytes)
    {
        const std::lock_guard lock(mutex_);
        path_ = path;
        role_ = role;
        maxBytes_ = maxBytes;
        // Decided once: afterwards stderr may be the log itself.
        terminal_ = ::isatty(STDERR_FILENO) == 1;
        return reopen();
    }

    void write(const char* level, const QByteArray& text)
    {
        const std::lock_guard lock(mutex_);
        if (text == lastText_)
        {
            ++repeats_;
            return;
        }
        // A damaged video can cause the same message for every frame.
        if (repeats_ > 0)
        {
            put("INFO ",
                "The message before this one came " + QByteArray::number(repeats_) + " more times");
            repeats_ = 0;
        }
        lastText_ = text;
        put(level, text);
    }

    void clear()
    {
        const std::lock_guard lock(mutex_);
        for (int number = 1; number < AppLog::kFiles; ++number)
        {
            std::error_code ignored;
            std::filesystem::remove(older(number), ignored);
        }
        follow();
        // Every process appends, so they all go on from the new end.
        [[maybe_unused]] const int result = ::ftruncate(fd_, 0);
        lastText_.clear();
        repeats_ = 0;
    }

    int descriptor() const
    {
        return fd_;
    }

private:
    std::filesystem::path older(int number) const
    {
        std::filesystem::path path = path_;
        path.replace_extension("." + std::to_string(number) + path_.extension().string());
        return path;
    }

    void put(const char* level, const QByteArray& text)
    {
        follow();
        const QByteArray time = QDateTime::currentDateTime()
                                    .toString(QStringLiteral("yyyy-MM-dd HH:mm:ss.zzz"))
                                    .toLatin1();
        const QByteArray line = time + ' ' + role_ + '[' + QByteArray::number(::getpid()) + "] " +
                                level + ' ' + text + '\n';
        writeAll(fd_, line);
        if (terminal_)
        {
            writeAll(STDERR_FILENO, line);
        }
    }

    static void writeAll(int fd, const QByteArray& line)
    {
        const char* data = line.constData();
        qsizetype left = line.size();
        while (left > 0)
        {
            const ssize_t done = ::write(fd, data, static_cast<std::size_t>(left));
            if (done < 0 && errno == EINTR)
            {
                continue;
            }
            if (done <= 0)
            {
                return; // a full disk, for example; there is nowhere to report it
            }
            data += done;
            left -= done;
        }
    }

    // Another process may have started a new file, and the user may have deleted this one.
    bool isCurrent(struct stat& info) const
    {
        struct stat named
        {
        };
        return ::fstat(fd_, &info) == 0 && ::stat(path_.c_str(), &named) == 0 &&
               named.st_ino == info.st_ino && named.st_dev == info.st_dev;
    }

    void follow()
    {
        struct stat info
        {
        };
        if (!isCurrent(info))
        {
            reopen();
            return;
        }
        if (info.st_size < maxBytes_)
        {
            return;
        }
        // One process at a time, and only if none did it while this one waited.
        const int full = fd_;
        ::flock(full, LOCK_EX);
        if (isCurrent(info))
        {
            std::error_code ignored;
            for (int number = AppLog::kFiles - 1; number > 1; --number)
            {
                std::filesystem::rename(older(number - 1), older(number), ignored);
            }
            std::filesystem::rename(path_, older(1), ignored);
        }
        ::flock(full, LOCK_UN);
        reopen();
    }

    bool reopen()
    {
        std::error_code ignored;
        if (std::filesystem::create_directories(path_.parent_path(), ignored))
        {
            std::filesystem::permissions(path_.parent_path(), std::filesystem::perms::owner_all,
                                         ignored);
        }
        const int fd =
            ::open(path_.c_str(), O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd < 0)
        {
            return false;
        }
        const int before = fd_.exchange(fd);
        if (!terminal_)
        {
            // Libraries write here directly, and so does the C++ runtime before it gives up.
            ::dup2(fd, STDOUT_FILENO);
            ::dup2(fd, STDERR_FILENO);
        }
        if (before >= 0)
        {
            ::close(before);
        }
        return true;
    }

    std::mutex mutex_;
    std::filesystem::path path_;
    QByteArray role_;
    QByteArray lastText_;
    qint64 repeats_ = 0;
    qint64 maxBytes_ = AppLog::kMaxBytes;
    bool terminal_ = false;
    std::atomic<int> fd_{-1};
};

class Handler
{
public:
    static void message(QtMsgType type, const QMessageLogContext& context, const QString& text)
    {
        QByteArray line = text.toUtf8();
        if (context.category != nullptr && qstrcmp(context.category, "default") != 0)
        {
            line = QByteArray(context.category) + ": " + line;
        }
        LogFile::instance().write(level(type), line);
    }

private:
    static const char* level(QtMsgType type)
    {
        switch (type)
        {
        case QtDebugMsg:
            return "DEBUG";
        case QtInfoMsg:
            return "INFO ";
        case QtWarningMsg:
            return "WARN ";
        case QtCriticalMsg:
            return "ERROR";
        case QtFatalMsg:
            return "FATAL";
        }
        return "?    ";
    }
};

} // namespace

bool AppLog::start(const std::filesystem::path& file, const char* role, qint64 maxBytes)
{
    if (!LogFile::instance().open(file, role, maxBytes))
    {
        return false;
    }
    qputenv(kVariable, QByteArray::fromStdString(file.native()));
    qInstallMessageHandler(&Handler::message);
    return true;
}

bool AppLog::startFromParent(const char* role)
{
    const QByteArray file = qgetenv(kVariable);
    return !file.isEmpty() && start(file.toStdString(), role);
}

void AppLog::clear()
{
    if (descriptor() >= 0)
    {
        LogFile::instance().clear();
    }
}

int AppLog::descriptor()
{
    return LogFile::instance().descriptor();
}

} // namespace fezbeky
