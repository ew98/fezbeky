// SPDX-License-Identifier: MIT
#pragma once

#include "core/VideoProperties.hpp"
#include "db/Database.hpp"

#include <QHash>
#include <QSet>
#include <QString>

#include <cstdint>
#include <filesystem>
#include <optional>
#include <vector>

namespace fezbeky
{

// Data the app can always rebuild, in derived.db. Only the worker writes it; deleting the file
// and the thumbnail folder clears it without touching user data.
class DerivedStore
{
public:
    static constexpr int kSchemaVersion = 2;
    static constexpr int kMaxCrashes = 3;
    // Raise this when the indexer learns to read files it used to fail or crash on: everything
    // that didn't work is then tried again. Kept in the file as SQLite's application_id.
    // 2: videos were blamed for unplugged drives and for pictures that couldn't be saved.
    static constexpr int kIndexerRevision = 2;

    enum class Mode
    {
        Writer,
        Reader // returns nothing if the file does not exist yet
    };

    struct StageState
    {
        QString state;
        int attempts = 0;
        int crashes = 0;
        std::int64_t sourceMtimeNs = 0;
    };

    DerivedStore(const std::filesystem::path& file, Mode mode);

    // Stages left running by the last worker go back to pending. If that worker crashed, it counts
    // as a crash of the file, and a file that crashed it kMaxCrashes times is skipped.
    int recoverStages(bool workerCrashed);

    std::optional<StageState> stage(std::int64_t videoId, const QString& stage);
    void startStage(std::int64_t videoId, const QString& stage, std::int64_t sourceMtimeNs);
    void finishStage(std::int64_t videoId, const QString& stage, bool ok, const QString& error);

    // Back to waiting: the work was stopped, which is not the file's fault and not counted as an
    // attempt.
    void postponeStage(std::int64_t videoId, const QString& stage);
    // Forgets every video that isn't listed: they have left the library.
    void keepOnly(const QSet<std::int64_t>& videoIds);

    void saveVideoProperties(std::int64_t videoId, const VideoProperties& info);
    QHash<std::int64_t, VideoProperties> videoProperties();

private:
    // Version 1 called the table media_info. Renaming it keeps everything already indexed.
    void renamePropertiesTable();

    std::optional<Database> db_;
};

} // namespace fezbeky
