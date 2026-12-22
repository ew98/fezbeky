// SPDX-License-Identifier: MIT
#pragma once

#include <QQuickAsyncImageProvider>

#include <filesystem>

namespace fezbeky
{

// Serves pictures from the thumbnail folder, reading and decoding them off the GUI thread:
// posters as image://poster/<video id>, and those of a picture strip as
// image://strip/<video id>/<number>. Anything after a ? only tells versions apart.
class PosterProvider : public QQuickAsyncImageProvider
{
public:
    enum class Kind
    {
        Poster,
        Strip
    };

    PosterProvider(std::filesystem::path folder, Kind kind);

    QQuickImageResponse* requestImageResponse(const QString& id,
                                              const QSize& requestedSize) override;

private:
    std::filesystem::path folder_;
    Kind kind_;
};

} // namespace fezbeky
