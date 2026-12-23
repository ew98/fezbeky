// SPDX-License-Identifier: MIT
#pragma once

#include "core/LabelKind.hpp"
#include "core/LocationState.hpp"

#include <QList>
#include <QString>

#include <cstdint>
#include <filesystem>
#include <vector>

namespace fezbeky
{

struct TileData
{
    std::int64_t id = 0;
    QString title;
    QString folder;             // for display and grouping
    std::filesystem::path path; // empty unless state is Present
    LocationState state = LocationState::Present;
    std::int64_t durationMs = 0;
    int width = 0;
    int height = 0;
    bool hasPoster = false;
    std::int64_t addedAt = 0;
    std::int64_t positionMs = 0;
    QList<std::int64_t> labelIds;
};

struct LabelData
{
    std::int64_t id = 0;
    LabelKind kind = LabelKind::Tag;
    QString name;
    int count = 0;
};

// What the library held at one moment. The library thread makes it, and the window only reads it.
struct LibrarySnapshot
{
    // Changes when the library is replaced by a restore, after which a video number can mean
    // another video, so the window mustn't reuse posters it loaded before.
    int generation = 0;
    std::vector<TileData> videos;
    std::vector<LabelData> labels;
};

} // namespace fezbeky
