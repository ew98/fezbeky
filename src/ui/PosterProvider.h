// SPDX-License-Identifier: MIT
#pragma once

#include <QQuickAsyncImageProvider>

#include <filesystem>

namespace fezbeky
{

// Serves posters from the thumbnail cache as image://poster/<video id>, decoding off the GUI
// thread.
class PosterProvider : public QQuickAsyncImageProvider
{
public:
    explicit PosterProvider(std::filesystem::path folder);

    QQuickImageResponse* requestImageResponse(const QString& id,
                                              const QSize& requestedSize) override;

private:
    std::filesystem::path folder_;
};

} // namespace fezbeky
