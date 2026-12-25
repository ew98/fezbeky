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
    Counts counts;
    try
    {
        DerivedStore derived(paths_.derivedDb, DerivedStore::Mode::Writer);
        if (!recovered_)
        {
            recovered = derived.recoverStages(paths_.previousCrashed);
            recovered_ = true;
        }
        const LibraryVideos library = readLibrary();
        removeLeftovers(derived, library.known);
        readVideos(derived, library.present, mounts, counts);
        makeStrips(derived, library.present, mounts);
    }
    catch (const std::exception& failure)
    {
        qWarning("Indexing stopped: %s", failure.what());
    }
    emit idle(recovered, counts.read, counts.unreachable);
}

IndexTask::LibraryVideos IndexTask::readLibrary() const
{
    LibraryVideos result;
    Database library(paths_.libraryDb, Database::Mode::ReadOnly);
    Statement present =
        library.prepare("SELECT video_id, volume_id, rel_path, mtime_ns FROM location "
                        "WHERE state = 'present' GROUP BY video_id ORDER BY video_id DESC");
    while (present.step())
    {
        result.present.push_back(IndexCandidate{present.integer(0), present.integer(1),
                                                present.blob(2), present.integer(3)});
    }
    // Not from the video table, which also keeps the tags of videos whose files are gone.
    Statement known =
        library.prepare("SELECT DISTINCT video_id FROM location WHERE state != 'missing'");
    while (known.step())
    {
        result.known.insert(known.integer(0));
    }
    return result;
}

std::filesystem::path IndexTask::fileOf(const IndexCandidate& video, const QByteArray& mount)
{
    return std::filesystem::path(mount.toStdString()) / video.relPath.toStdString();
}

std::filesystem::path IndexTask::posterFile(std::int64_t videoId) const
{
    return paths_.thumbnails / (std::to_string(videoId) + ".webp");
}

bool IndexTask::isPictureNeeded(DerivedStore& derived, const IndexCandidate& video,
                                const QString& stage, const std::filesystem::path& picture,
                                bool triedNow)
{
    if (Stages::needed(derived, video, stage, triedNow))
    {
        return true;
    }
    // Made before, but the thumbnail cache was cleared. If that can't be told, it counts as gone.
    std::error_code unknown;
    return derived.stage(video.videoId, stage)->state == u"done" &&
           !std::filesystem::exists(picture, unknown);
}

void IndexTask::readVideos(DerivedStore& derived, const std::vector<IndexCandidate>& videos,
                           const QHash<std::int64_t, QByteArray>& mounts, Counts& counts)
{
    for (const IndexCandidate& video : videos)
    {
        gate_.waitWhilePaused();
        // Found on 2026-12-25: a new video had to wait for all the older ones.
        if (cancel_ || hurry_)
        {
            return;
        }
        const auto mount = mounts.constFind(video.volumeId);
        if (mount == mounts.cend())
        {
            ++counts.unreachable;
            continue;
        }
        const bool triedNow = tried_.contains(video.videoId);
        const Needs needs{.details = Stages::needed(derived, video, Stages::kMetadata, triedNow),
                          .poster = canSavePictures_ &&
                                    isPictureNeeded(derived, video, Stages::kPoster,
                                                    posterFile(video.videoId), triedNow)};
        if (needs.details || needs.poster)
        {
            tried_.insert(video.videoId);
            readVideo(derived, video, fileOf(video, *mount), needs);
            ++counts.read;
        }
    }
}

void IndexTask::readVideo(DerivedStore& derived, const IndexCandidate& video,
                          const std::filesystem::path& file, Needs needs)
{
    const std::int64_t id = video.videoId;
    emit started(id, QByteArray::fromStdString(file.native()));
    if (needs.details)
    {
        derived.startStage(id, Stages::kMetadata, video.mtimeNs);
    }
    if (needs.poster)
    {
        derived.startStage(id, Stages::kPoster, video.mtimeNs);
    }
    QString error;
    try
    {
        VideoReader reader(file);
        if (needs.details)
        {
            derived.saveVideoProperties(id, reader.properties());
            derived.finishStage(id, Stages::kMetadata, true, {});
            needs.details = false; // stays done, whatever happens to the poster
        }
        if (needs.poster)
        {
            error = makePoster(derived, reader, id);
        }
    }
    catch (const DatabaseError&)
    {
        throw;
    }
    catch (const std::exception& failure)
    {
        error = QString::fromUtf8(failure.what());
        if (needs.details)
        {
            recordFailure(derived, id, Stages::kMetadata, file, error);
        }
        if (needs.poster)
        {
            recordFailure(derived, id, Stages::kPoster, file, error);
        }
    }
    emit indexed(id, error.isEmpty(), error);
}

QString IndexTask::makePoster(DerivedStore& derived, VideoReader& reader, std::int64_t videoId)
{
    const QByteArray image = reader.poster(kPosterSide);
    if (image.isEmpty())
    {
        const QString error = QStringLiteral("no picture could be decoded");
        derived.finishStage(videoId, Stages::kPoster, false, error);
        return error;
    }
    if (savePicture(posterFile(videoId), image))
    {
        derived.finishStage(videoId, Stages::kPoster, true, {});
    }
    else
    {
        derived.postponeStage(videoId, Stages::kPoster);
    }
    return {};
}

void IndexTask::recordFailure(DerivedStore& derived, std::int64_t videoId, const QString& stage,
                              const std::filesystem::path& file, const QString& error)
{
    // Found on 2026-12-25: when a drive was unplugged, its videos were blamed for it.
    if (SourceFile::stat(file))
    {
        derived.finishStage(videoId, stage, false, error);
    }
    else
    {
        derived.postponeStage(videoId, stage);
    }
}

std::vector<IndexCandidate>
IndexTask::videosWithoutStrip(DerivedStore& derived, const std::vector<IndexCandidate>& videos,
                              const QHash<std::int64_t, QByteArray>& mounts) const
{
    std::vector<IndexCandidate> result;
    for (const IndexCandidate& video : videos)
    {
        // Files that couldn't be read for a poster aren't worth opening again.
        const auto poster = derived.stage(video.videoId, Stages::kPoster);
        if (mounts.contains(video.volumeId) && poster && poster->state == u"done" &&
            isPictureNeeded(derived, video, Stages::kStrip,
                            PictureStrip::file(paths_.thumbnails, video.videoId),
                            triedStrips_.contains(video.videoId)))
        {
            result.push_back(video);
        }
    }
    return result;
}

void IndexTask::makeStrips(DerivedStore& derived, const std::vector<IndexCandidate>& videos,
                           const QHash<std::int64_t, QByteArray>& mounts)
{
    const std::vector<IndexCandidate> wanted = videosWithoutStrip(derived, videos, mounts);
    int left = static_cast<int>(wanted.size());
    for (const IndexCandidate& video : wanted)
    {
        gate_.waitWhilePaused();
        if (cancel_ || hurry_ || !canSavePictures_)
        {
            return;
        }
        triedStrips_.insert(video.videoId);
        makeStrip(derived, video, fileOf(video, mounts.value(video.volumeId)), left);
        --left;
    }
}

void IndexTask::makeStrip(DerivedStore& derived, const IndexCandidate& video,
                          const std::filesystem::path& file, int left)
{
    const std::int64_t id = video.videoId;
    const QByteArray name = QByteArray::fromStdString(file.native());
    emit stripping(id, name, left);
    derived.startStage(id, Stages::kStrip, video.mtimeNs);
    QElapsedTimer sinceReport;
    sinceReport.start();
    const auto keepGoing = [&]
    {
        gate_.waitWhilePaused();
        if (sinceReport.elapsed() > 5000)
        {
            sinceReport.restart();
            emit stripping(id, name, left);
        }
        return !cancel_;
    };
    QString error;
    try
    {
        VideoReader reader(file);
        const auto pictures = reader.strip(kStripSide, keepGoing);
        if (!pictures)
        {
            derived.postponeStage(id, Stages::kStrip); // cancelled
            return;
        }
        // Saved even without pictures, so that the video isn't read again for nothing.
        if (savePicture(PictureStrip::file(paths_.thumbnails, id), PictureStrip::pack(*pictures)))
        {
            derived.finishStage(id, Stages::kStrip, true, {});
        }
        else
        {
            derived.postponeStage(id, Stages::kStrip);
            error = QStringLiteral("it can't be saved");
        }
    }
    catch (const DatabaseError&)
    {
        throw;
    }
    catch (const std::exception& failure)
    {
        error = QString::fromUtf8(failure.what());
        recordFailure(derived, id, Stages::kStrip, file, error);
    }
    emit stripped(id, error.isEmpty(), error);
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
