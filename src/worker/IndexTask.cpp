// SPDX-License-Identifier: MIT
#include "worker/IndexTask.hpp"

#include "core/PictureStrip.hpp"
#include "db/Database.hpp"
#include "db/DerivedStore.hpp"
#include "decoder/VideoReader.hpp"
#include "library/SourceFile.hpp"

#include <QElapsedTimer>
#include <QFile>
#include <QSaveFile>

#include <exception>
#include <system_error>
#include <utility>
#include <vector>

namespace fezbeky
{

namespace
{

class Stages
{
public:
    static inline const QString kMetadata = QStringLiteral("metadata");
    static inline const QString kPoster = QStringLiteral("poster");
    static inline const QString kStrip = QStringLiteral("strip");

    static bool needed(DerivedStore& store, const IndexCandidate& video, const QString& stage,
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

IndexTask::IndexTask(Paths paths, PauseGate& gate) : paths_(std::move(paths)), gate_(gate)
{
}

void IndexTask::cancel()
{
    cancel_ = true;
}

void IndexTask::setHurry(bool hurry)
{
    hurry_ = hurry;
}

void IndexTask::run(const QHash<std::int64_t, QByteArray>& mounts)
{
    // cancel_ stays as it is. Found on 2026-12-25: it was reset here, so a cancel that came just
    // before the run was lost.
    canSavePictures_ = true;
    gate_.waitWhilePaused();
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
        std::vector<IndexCandidate> candidates;
        QSet<std::int64_t> inLibrary;
        {
            Database library(paths_.libraryDb, Database::Mode::ReadOnly);
            Statement query =
                library.prepare("SELECT video_id, volume_id, rel_path, mtime_ns FROM location "
                                "WHERE state = 'present' GROUP BY video_id ORDER BY video_id DESC");
            while (query.step())
            {
                candidates.push_back(IndexCandidate{query.integer(0), query.integer(1),
                                                    query.blob(2), query.integer(3)});
            }
            // Not from the video table, which also keeps the tags of videos whose files are gone.
            Statement all =
                library.prepare("SELECT DISTINCT video_id FROM location WHERE state != 'missing'");
            while (all.step())
            {
                inLibrary.insert(all.integer(0));
            }
        }
        removeLeftovers(derived, inLibrary);
        for (const IndexCandidate& video : candidates)
        {
            gate_.waitWhilePaused();
            // Found on 2026-12-25: a new video had to wait for all the older ones.
            if (cancel_ || hurry_)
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
            bool needInfo = Stages::needed(derived, video, Stages::kMetadata, triedNow);
            bool needPoster = Stages::needed(derived, video, Stages::kPoster, triedNow);
            std::error_code unknown; // then it counts as missing
            if (!needPoster && derived.stage(video.videoId, Stages::kPoster)->state == u"done" &&
                !std::filesystem::exists(thumbnail, unknown))
            {
                needPoster = true; // the thumbnail cache was cleared
            }
            needPoster = needPoster && canSavePictures_;
            if (!needInfo && !needPoster)
            {
                continue;
            }
            tried_.insert(video.videoId);
            const std::filesystem::path file =
                std::filesystem::path(mount->toStdString()) / video.relPath.toStdString();
            emit started(video.videoId, QByteArray::fromStdString(file.native()));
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
                VideoReader reader(file);
                if (needInfo)
                {
                    derived.saveVideoProperties(video.videoId, reader.properties());
                    derived.finishStage(video.videoId, Stages::kMetadata, true, {});
                    needInfo = false; // stays done, whatever happens to the poster
                }
                if (needPoster)
                {
                    const QByteArray image = reader.poster(kPosterSide);
                    if (image.isEmpty())
                    {
                        ok = false;
                        error = QStringLiteral("no picture could be decoded");
                        derived.finishStage(video.videoId, Stages::kPoster, false, error);
                    }
                    else if (savePicture(thumbnail, image))
                    {
                        derived.finishStage(video.videoId, Stages::kPoster, true, {});
                    }
                    else
                    {
                        derived.postponeStage(video.videoId, Stages::kPoster);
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
                // Found on 2026-12-25: when a drive was unplugged, its videos were blamed for it.
                const bool stillThere = SourceFile::stat(file).has_value();
                for (const auto& [needed, stage] : {std::pair(needInfo, Stages::kMetadata),
                                                    std::pair(needPoster, Stages::kPoster)})
                {
                    if (needed && stillThere)
                    {
                        derived.finishStage(video.videoId, stage, false, error);
                    }
                    else if (needed)
                    {
                        derived.postponeStage(video.videoId, stage);
                    }
                }
            }
            ++done;
            emit indexed(video.videoId, ok, error);
        }
        makeStrips(derived, candidates, mounts);
    }
    catch (const std::exception& failure)
    {
        qWarning("Indexing stopped: %s", failure.what());
    }
    emit idle(recovered, done, unreachable);
}

void IndexTask::makeStrips(DerivedStore& derived, const std::vector<IndexCandidate>& videos,
                           const QHash<std::int64_t, QByteArray>& mounts)
{
    std::vector<const IndexCandidate*> wanted;
    for (const IndexCandidate& video : videos)
    {
        // Files that couldn't be read for a poster aren't worth opening again.
        const auto poster = derived.stage(video.videoId, Stages::kPoster);
        if (!mounts.contains(video.volumeId) || !poster || poster->state != u"done")
        {
            continue;
        }
        const auto strip = derived.stage(video.videoId, Stages::kStrip);
        std::error_code unknown;
        const bool lost =
            strip && strip->state == u"done" &&
            !std::filesystem::exists(PictureStrip::file(paths_.thumbnails, video.videoId), unknown);
        if (lost ||
            Stages::needed(derived, video, Stages::kStrip, triedStrips_.contains(video.videoId)))
        {
            wanted.push_back(&video);
        }
    }
    int left = static_cast<int>(wanted.size());
    for (const IndexCandidate* video : wanted)
    {
        gate_.waitWhilePaused();
        if (cancel_ || hurry_ || !canSavePictures_)
        {
            return;
        }
        const std::int64_t id = video->videoId;
        triedStrips_.insert(id);
        const std::filesystem::path file =
            std::filesystem::path(mounts.value(video->volumeId).toStdString()) /
            video->relPath.toStdString();
        const QByteArray name = QByteArray::fromStdString(file.native());
        emit stripping(id, name, left);
        derived.startStage(id, Stages::kStrip, video->mtimeNs);
        QString error;
        bool postponed = false;
        try
        {
            VideoReader reader(file);
            QElapsedTimer sinceReport;
            sinceReport.start();
            const auto pictures = reader.strip(kStripSide,
                                               [&]
                                               {
                                                   gate_.waitWhilePaused();
                                                   if (sinceReport.elapsed() > 5000)
                                                   {
                                                       sinceReport.restart();
                                                       emit stripping(id, name, left);
                                                   }
                                                   return !cancel_;
                                               });
            if (!pictures)
            {
                derived.postponeStage(id, Stages::kStrip);
                return;
            }
            // Saved even without pictures, so that the video isn't read again for nothing.
            const QByteArray bytes = PictureStrip::pack(*pictures);
            if (!savePicture(PictureStrip::file(paths_.thumbnails, id), bytes))
            {
                postponed = true;
                error = QStringLiteral("it can't be saved");
            }
        }
        catch (const std::exception& failure)
        {
            error = QString::fromUtf8(failure.what());
            postponed = !SourceFile::stat(file);
        }
        if (postponed)
        {
            derived.postponeStage(id, Stages::kStrip);
        }
        else
        {
            derived.finishStage(id, Stages::kStrip, error.isEmpty(), error);
        }
        --left;
        emit stripped(id, error.isEmpty(), error);
    }
}

bool IndexTask::savePicture(const std::filesystem::path& file, const QByteArray& bytes)
{
    QSaveFile out(QFile::decodeName(file.c_str()));
    if (out.open(QIODevice::WriteOnly) && out.write(bytes) == bytes.size() && out.commit())
    {
        return true;
    }
    // Found on 2026-12-25: the videos were blamed for this, and given up on after a few starts. Now
    // they wait, and the rest of this run makes no more pictures, only reads details.
    canSavePictures_ = false;
    qWarning("Posters and picture strips have to wait, because %s can't be saved: %s", file.c_str(),
             qPrintable(out.errorString()));
    return false;
}

void IndexTask::removeLeftovers(DerivedStore& derived, const QSet<std::int64_t>& videoIds) const
{
    derived.keepOnly(videoIds);
    std::vector<std::filesystem::path> leftovers;
    std::error_code error;
    // Not a range-based for, which throws if the folder can't be read to its end.
    for (std::filesystem::directory_iterator entries(paths_.thumbnails, error), end;
         !error && entries != end; entries.increment(error))
    {
        const std::filesystem::directory_entry& entry = *entries;
        const std::filesystem::path extension = entry.path().extension();
        bool isNumber = false;
        const qint64 id =
            QByteArray::fromStdString(entry.path().stem().string()).toLongLong(&isNumber);
        if (isNumber && (extension == ".webp" || extension == ".strip") && !videoIds.contains(id))
        {
            leftovers.push_back(entry.path());
        }
    }
    for (const std::filesystem::path& file : leftovers)
    {
        std::filesystem::remove(file, error);
    }
}

} // namespace fezbeky
