// SPDX-License-Identifier: MIT
#include "decoder/FfmpegLog.hpp"

extern "C"
{
#include <libavutil/log.h>
}

#include <QByteArray>
#include <QRegularExpression>
#include <QtLogging>

#include <cstdarg>
#include <mutex>
#include <utility>

namespace fezbeky
{

namespace
{

// Shared by the threads FFmpeg decodes on, and by all files that are open.
class Budget
{
public:
    struct LeftOut
    {
        int messages = 0;
        bool severalFiles = false;
    };

    static Budget& instance()
    {
        static Budget budget;
        return budget;
    }

    // Found on 2026-12-25: a second file started the count again, and the one that ended first was
    // named for the messages of both.
    void begin()
    {
        const std::lock_guard lock(mutex_);
        ++open_;
        if (open_ > 1)
        {
            leftOut_.severalFiles = true;
        }
    }

    // Whether this message is still kept.
    bool take()
    {
        const std::lock_guard lock(mutex_);
        if (kept_ < FfmpegLog::kKept)
        {
            ++kept_;
            return true;
        }
        ++leftOut_.messages;
        return false;
    }

    // Nothing as long as another file is open.
    LeftOut end()
    {
        const std::lock_guard lock(mutex_);
        --open_;
        if (open_ > 0)
        {
            return {};
        }
        kept_ = 0;
        return std::exchange(leftOut_, {});
    }

private:
    std::mutex mutex_;
    int open_ = 0;
    int kept_ = 0;
    LeftOut leftOut_;
};

} // namespace

FfmpegLog::File::File(const std::filesystem::path& path) : path_(path)
{
    install();
    Budget::instance().begin();
}

FfmpegLog::File::~File()
{
    const Budget::LeftOut leftOut = Budget::instance().end();
    if (leftOut.messages > 0)
    {
        qWarning("FFmpeg: %d more messages left out while reading %s", leftOut.messages,
                 leftOut.severalFiles ? "several files" : path_.c_str());
    }
}

void FfmpegLog::install()
{
    static std::once_flag once;
    std::call_once(once,
                   []
                   {
                       av_log_set_callback(&FfmpegLog::message);
                   });
}

void FfmpegLog::message(void* context, int level, const char* format, va_list arguments)
{
    if (level > AV_LOG_WARNING)
    {
        return;
    }
    // A message can come in parts; only the last one ends the line.
    thread_local QByteArray pending;
    thread_local int printPrefix = 1;
    char part[1024];
    va_list copy;
    va_copy(copy, arguments);
    av_log_format_line2(context, level, format, copy, part, sizeof part, &printPrefix);
    va_end(copy);
    pending += part;
    if (!pending.endsWith('\n'))
    {
        return;
    }
    QString text = QString::fromUtf8(pending).trimmed();
    pending.clear();
    if (text.isEmpty() || !Budget::instance().take())
    {
        return;
    }
    // "[h264 @ 0x55d0c1f2a380] ..." reads the same without the address.
    static const QRegularExpression address(QStringLiteral(" @ 0x[0-9a-fA-F]+\\]"));
    text.replace(address, QStringLiteral("]"));
    qWarning().noquote() << "FFmpeg:" << text;
}

} // namespace fezbeky
