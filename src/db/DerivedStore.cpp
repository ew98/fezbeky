// SPDX-License-Identifier: MIT
#include "db/DerivedStore.hpp"

#include <string>

namespace fezbeky
{

namespace
{

const char* const kSchema = R"sql(
CREATE TABLE stage_run (
    video_id INTEGER NOT NULL,
    stage TEXT NOT NULL,
    state TEXT NOT NULL CHECK (state IN ('pending', 'running', 'done', 'failed', 'skipped')),
    attempts INTEGER NOT NULL DEFAULT 0,
    crashes INTEGER NOT NULL DEFAULT 0,
    error TEXT NOT NULL DEFAULT '',
    source_mtime INTEGER NOT NULL DEFAULT 0,
    PRIMARY KEY (video_id, stage)
);
CREATE TABLE video_properties (
    video_id INTEGER PRIMARY KEY,
    duration_ms INTEGER NOT NULL,
    width INTEGER NOT NULL,
    height INTEGER NOT NULL,
    video_codec TEXT NOT NULL,
    audio_codec TEXT NOT NULL,
    container TEXT NOT NULL,
    bit_rate INTEGER NOT NULL,
    title TEXT NOT NULL,
    creation_time TEXT NOT NULL
);
)sql";

} // namespace

DerivedStore::DerivedStore(const std::filesystem::path& file, Mode mode)
{
    if (mode == Mode::Reader)
    {
        std::error_code error;
        if (!std::filesystem::exists(file, error))
        {
            return;
        }
        db_.emplace(file, Database::Mode::ReadOnly);
        if (db_->userVersion() != kSchemaVersion)
        {
            db_.reset(); // being created or rebuilt
        }
        return;
    }
    db_.emplace(file, Database::Mode::ReadWrite);
    int version = db_->userVersion();
    if (version == 1)
    {
        renamePropertiesTable();
        version = kSchemaVersion;
    }
    const std::string setRevision = "PRAGMA application_id = " + std::to_string(kIndexerRevision);
    if (version == kSchemaVersion)
    {
        std::int64_t revision = 0;
        {
            Statement query = db_->prepare("PRAGMA application_id");
            revision = query.step() ? query.integer(0) : 0;
        }
        if (revision < kIndexerRevision)
        {
            Transaction retry(*db_);
            db_->exec("UPDATE stage_run SET state = 'pending', attempts = 0, crashes = 0 "
                      "WHERE state IN ('failed', 'skipped')");
            db_->exec(setRevision.c_str());
            retry.commit();
        }
        return;
    }
    // Made by another version of the app, or new. Derived data can be made again.
    Transaction transaction(*db_);
    db_->exec("DROP TABLE IF EXISTS stage_run; DROP TABLE IF EXISTS media_info; "
              "DROP TABLE IF EXISTS video_properties;");
    db_->exec(kSchema);
    db_->setUserVersion(kSchemaVersion);
    db_->exec(setRevision.c_str());
    transaction.commit();
}

void DerivedStore::renamePropertiesTable()
{
    Transaction transaction(*db_);
    // One is left over if an older version of the app was used again after this one.
    db_->exec("DROP TABLE IF EXISTS video_properties; "
              "ALTER TABLE media_info RENAME TO video_properties");
    db_->setUserVersion(2);
    transaction.commit();
}

int DerivedStore::recoverStages(bool workerCrashed)
{
    if (!workerCrashed)
    {
        db_->exec("UPDATE stage_run SET state = 'pending' WHERE state = 'running'");
        return 0;
    }
    const std::string limit = std::to_string(kMaxCrashes);
    db_->exec(("UPDATE stage_run SET crashes = crashes + 1, "
               "state = CASE WHEN crashes + 1 >= " +
               limit +
               " THEN 'skipped' ELSE 'pending' END, "
               "error = CASE WHEN crashes + 1 >= " +
               limit +
               " THEN 'The indexer crashed on this file' ELSE error END WHERE state = 'running'")
                  .c_str());
    return db_->changes();
}

std::optional<DerivedStore::StageState> DerivedStore::stage(std::int64_t videoId,
                                                            const QString& stage)
{
    if (!db_)
    {
        return std::nullopt;
    }
    Statement query = db_->prepare("SELECT state, attempts, crashes, source_mtime FROM stage_run "
                                   "WHERE video_id = ?1 AND stage = ?2");
    query.bind(1, videoId).bind(2, stage);
    if (!query.step())
    {
        return std::nullopt;
    }
    return StageState{query.text(0), static_cast<int>(query.integer(1)),
                      static_cast<int>(query.integer(2)), query.integer(3)};
}

void DerivedStore::startStage(std::int64_t videoId, const QString& stage,
                              std::int64_t sourceMtimeNs)
{
    Statement start = db_->prepare(
        "INSERT INTO stage_run (video_id, stage, state, attempts, source_mtime) "
        "VALUES (?1, ?2, 'running', 1, ?3) ON CONFLICT DO UPDATE SET state = 'running', "
        "attempts = CASE WHEN source_mtime = excluded.source_mtime THEN attempts + 1 ELSE 1 END, "
        "source_mtime = excluded.source_mtime, "
        "crashes = CASE WHEN source_mtime = excluded.source_mtime THEN crashes ELSE 0 END");
    start.bind(1, videoId).bind(2, stage).bind(3, sourceMtimeNs).run();
}

void DerivedStore::finishStage(std::int64_t videoId, const QString& stage, bool ok,
                               const QString& error)
{
    Statement finish = db_->prepare(
        "UPDATE stage_run SET state = ?3, error = ?4 WHERE video_id = ?1 AND stage = ?2");
    finish.bind(1, videoId).bind(2, stage);
    finish.bind(3, ok ? QStringLiteral("done") : QStringLiteral("failed")).bind(4, error).run();
}

void DerivedStore::postponeStage(std::int64_t videoId, const QString& stage)
{
    Statement postpone =
        db_->prepare("UPDATE stage_run SET state = 'pending', attempts = max(attempts - 1, 0) "
                     "WHERE video_id = ?1 AND stage = ?2");
    postpone.bind(1, videoId).bind(2, stage).run();
}

void DerivedStore::keepOnly(const QSet<std::int64_t>& videoIds)
{
    std::vector<std::int64_t> gone;
    {
        Statement known = db_->prepare(
            "SELECT video_id FROM stage_run UNION SELECT video_id FROM video_properties");
        while (known.step())
        {
            if (!videoIds.contains(known.integer(0)))
            {
                gone.push_back(known.integer(0));
            }
        }
    }
    if (gone.empty())
    {
        return;
    }
    Transaction transaction(*db_);
    for (const char* sql : {"DELETE FROM stage_run WHERE video_id = ?1",
                            "DELETE FROM video_properties WHERE video_id = ?1"})
    {
        for (const std::int64_t id : gone)
        {
            Statement forget = db_->prepare(sql);
            forget.bind(1, id).run();
        }
    }
    transaction.commit();
}

void DerivedStore::saveVideoProperties(std::int64_t videoId, const VideoProperties& info)
{
    Statement save = db_->prepare("INSERT OR REPLACE INTO video_properties (video_id, duration_ms, "
                                  "width, height, video_codec, "
                                  "audio_codec, container, bit_rate, title, creation_time) "
                                  "VALUES (?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10)");
    save.bind(1, videoId).bind(2, info.durationMs).bind(3, info.width).bind(4, info.height);
    save.bind(5, info.videoCodec).bind(6, info.audioCodec).bind(7, info.container);
    save.bind(8, info.bitRate).bind(9, info.title).bind(10, info.creationTime);
    save.run();
}

QHash<std::int64_t, VideoProperties> DerivedStore::videoProperties()
{
    QHash<std::int64_t, VideoProperties> result;
    if (!db_)
    {
        return result;
    }
    Statement query = db_->prepare(
        "SELECT video_id, duration_ms, width, height, video_codec, audio_codec, container, "
        "bit_rate, title, creation_time FROM video_properties");
    while (query.step())
    {
        VideoProperties info;
        info.durationMs = query.integer(1);
        info.width = static_cast<int>(query.integer(2));
        info.height = static_cast<int>(query.integer(3));
        info.videoCodec = query.text(4);
        info.audioCodec = query.text(5);
        info.container = query.text(6);
        info.bitRate = query.integer(7);
        info.title = query.text(8);
        info.creationTime = query.text(9);
        result.insert(query.integer(0), info);
    }
    return result;
}

} // namespace fezbeky
