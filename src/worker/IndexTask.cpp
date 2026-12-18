// SPDX-License-Identifier: MIT
#include "worker/IndexTask.h"

#include "db/DerivedStore.h"
#include "db/LibraryStore.h"
#include "media/MediaProbe.h"

#include <QFile>
#include <QSaveFile>

#include <exception>
#include <utility>
#include <vector>

namespace fezbeky
{

namespace
{

struct Candidate
{
    std::int64_t videoId = 0;
    std::int64_t volumeId = 0;
    QByteArray relPath;
    std::int64_t mtimeNs = 0;
};

class Stages
{
public:
    static inline const QString kMetadata = QStringLiteral("metadata");
    static inline const QString kPoster = QStringLiteral("poster");

    static bool needed(DerivedStore& store, const Candidate& video, const QString& stage,
                       bool triedNow)
    {
        const auto state = store.stage(video.videoId, stage);
        if (!state || state->state == u"pending")
        {
            return true;
        }
        if (state->state == u"done")
        {
            return false;
        }
        if (state->sourceMtimeNs != video.mtimeNs)
        {
            return true; // failed or skipped, but the file has changed since
        }
        // A failure can be temporary, such as a drive unplugged while reading, or be fixed by a
        // newer version of the app. One more try each time the indexer starts, up to a limit.
        return state->state == u"failed" && !triedNow && state->attempts < IndexTask::kMaxAttempts;
    }
};

} // namespace

IndexTask::IndexTask(Paths paths) : paths_(std::move(paths))
{
}

void IndexTask::cancel()
{
    cancel_ = true;
}

void IndexTask::run(const QHash<std::int64_t, QByteArray>& mounts)
{
    cancel_ = false;
    int recovered = 0;
    int done = 0;
    int unreachable = 0;
    try
    {
        DerivedStore derived(paths_.derivedDb, DerivedStore::Mode::Writer);
        if (!recovered_)
        {
            recovered = derived.recoverStages(paths_.previousCrashed);
            recovered_ = true;
        }
        std::vector<Candidate> candidates;
        {
            Database library(paths_.libraryDb, Database::Mode::ReadOnly);
            Statement query =
                library.prepare("SELECT video_id, volume_id, rel_path, mtime_ns FROM location "
                                "WHERE state = 'present' GROUP BY video_id ORDER BY video_id DESC");
            while (query.step())
            {
                candidates.push_back(
                    Candidate{query.integer(0), query.integer(1), query.blob(2), query.integer(3)});
            }
        }
        for (const Candidate& video : candidates)
        {
            if (cancel_)
            {
                break;
            }
            const auto mount = mounts.constFind(video.volumeId);
            if (mount == mounts.cend())
            {
                ++unreachable;
                continue;
            }
            const std::filesystem::path thumbnail =
                paths_.thumbnails / (std::to_string(video.videoId) + ".webp");
            const bool triedNow = tried_.contains(video.videoId);
            const bool needInfo = Stages::needed(derived, video, Stages::kMetadata, triedNow);
            bool needPoster = Stages::needed(derived, video, Stages::kPoster, triedNow);
            if (!needPoster && derived.stage(video.videoId, Stages::kPoster)->state == u"done" &&
                !std::filesystem::exists(thumbnail))
            {
                needPoster = true; // the thumbnail cache was cleared
            }
            if (!needInfo && !needPoster)
            {
                continue;
            }
            tried_.insert(video.videoId);
            emit started(video.videoId);
            const std::filesystem::path file =
                std::filesystem::path(mount->toStdString()) / video.relPath.toStdString();
            QString error;
            bool ok = true;
            if (needInfo)
            {
                derived.startStage(video.videoId, Stages::kMetadata, video.mtimeNs);
            }
            if (needPoster)
            {
                derived.startStage(video.videoId, Stages::kPoster, video.mtimeNs);
            }
            try
            {
                MediaFile media(file);
                if (needInfo)
                {
                    derived.saveMediaInfo(video.videoId, media.info());
                    derived.finishStage(video.videoId, Stages::kMetadata, true, {});
                }
                if (needPoster)
                {
                    const QByteArray image = media.poster(kPosterSide);
                    if (image.isEmpty())
                    {
                        ok = false;
                        error = QStringLiteral("no picture could be decoded");
                        derived.finishStage(video.videoId, Stages::kPoster, false, error);
                    }
                    else
                    {
                        QSaveFile out(QFile::decodeName(thumbnail.c_str()));
                        if (!out.open(QIODevice::WriteOnly) || out.write(image) != image.size() ||
                            !out.commit())
                        {
                            throw std::runtime_error("cannot save the thumbnail");
                        }
                        derived.finishStage(video.videoId, Stages::kPoster, true, {});
                    }
                }
            }
            catch (const DatabaseError&)
            {
                throw;
            }
            catch (const std::exception& failure)
            {
                ok = false;
                error = QString::fromUtf8(failure.what());
                if (needInfo)
                {
                    derived.finishStage(video.videoId, Stages::kMetadata, false, error);
                }
                if (needPoster)
                {
                    derived.finishStage(video.videoId, Stages::kPoster, false, error);
                }
            }
            ++done;
            emit indexed(video.videoId, ok, error);
        }
    }
    catch (const DatabaseError& failure)
    {
        qWarning("Indexing stopped: %s", failure.what());
    }
    emit idle(recovered, done, unreachable);
}

} // namespace fezbeky
