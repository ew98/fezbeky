// SPDX-License-Identifier: MIT
#include "ui/PosterProvider.h"

#include <QFile>
#include <QImage>
#include <QQuickTextureFactory>
#include <QRunnable>
#include <QThreadPool>

#include <webp/decode.h>

namespace fezbeky
{

namespace
{

class PosterResponse : public QQuickImageResponse, public QRunnable
{
public:
    PosterResponse(QString file, QSize requested) : file_(std::move(file)), requested_(requested)
    {
        setAutoDelete(false);
    }

    QQuickTextureFactory* textureFactory() const override
    {
        return QQuickTextureFactory::textureFactoryForImage(image_);
    }

    QString errorString() const override
    {
        return error_;
    }

    void run() override
    {
        QFile file(file_);
        if (!file.open(QIODevice::ReadOnly))
        {
            error_ = QStringLiteral("no poster yet");
            emit finished();
            return;
        }
        const QByteArray bytes = file.readAll();
        int width = 0;
        int height = 0;
        const auto* data = reinterpret_cast<const uint8_t*>(bytes.constData());
        if (!WebPGetInfo(data, static_cast<size_t>(bytes.size()), &width, &height) || width <= 0 ||
            height <= 0 || width > 8192 || height > 8192)
        {
            error_ = QStringLiteral("damaged poster");
            emit finished();
            return;
        }
        QImage image(width, height, QImage::Format_RGBA8888);
        if (!WebPDecodeRGBAInto(data, static_cast<size_t>(bytes.size()), image.bits(),
                                static_cast<size_t>(image.sizeInBytes()),
                                static_cast<int>(image.bytesPerLine())))
        {
            error_ = QStringLiteral("damaged poster");
            emit finished();
            return;
        }
        if (requested_.isValid() && !requested_.isEmpty() &&
            (requested_.width() < width || requested_.height() < height))
        {
            image = image.scaled(requested_, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }
        image_ = std::move(image);
        emit finished();
    }

private:
    QString file_;
    QSize requested_;
    QImage image_;
    QString error_;
};

} // namespace

PosterProvider::PosterProvider(std::filesystem::path folder) : folder_(std::move(folder))
{
}

QQuickImageResponse* PosterProvider::requestImageResponse(const QString& id,
                                                          const QSize& requestedSize)
{
    bool ok = false;
    const qint64 video = id.section(u'?', 0, 0).toLongLong(&ok);
    const QString file =
        ok ? QFile::decodeName((folder_ / (std::to_string(video) + ".webp")).c_str()) : QString();
    auto* response = new PosterResponse(file, requestedSize);
    QThreadPool::globalInstance()->start(response);
    return response;
}

} // namespace fezbeky
