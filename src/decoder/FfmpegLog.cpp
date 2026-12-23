// SPDX-License-Identifier: MIT
#include "decoder/FfmpegLog.hpp"

extern "C"
{
#include <libavutil/log.h>
}

#include <QByteArray>
#include <QFile>
#include <QRegularExpression>
#include <QtLogging>

#include <cstdarg>
#include <mutex>

namespace fezbeky
{

namespace
{

// Shared by the threads FFmpeg decodes on.
class Budget
{
public:
    static Budget& instance()
    {
        static Budget budget;
        return budget;
    }

    void begin()
    {
        const std::lock_guard lock(mutex_);
        kept_ = 0;
        leftOut_ = 0;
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
        ++leftOut_;
        return false;
    }

    int end()
    {
        const std::lock_guard lock(mutex_);
        const int leftOut = leftOut_;
        leftOut_ = 0;
        kept_ = 0;
        return leftOut;
    }

private:
    std::mutex mutex_;
    int kept_ = 0;
    int leftOut_ = 0;
};

} // namespace

FfmpegLog::File::File(const std::filesystem::path& path) : path_(path)
{
    install();
    Budget::instance().begin();
}

FfmpegLog::File::~File()
{
    const int leftOut = Budget::instance().end();
    if (leftOut > 0)
    {
        qWarning("FFmpeg: %d more messages left out while reading %s", leftOut,
                 QFile::encodeName(QString::fromStdString(path_.native())).constData());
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
