// SPDX-License-Identifier: MIT
#include "worker/LookTask.hpp"

#include "decoder/VideoReader.hpp"

#include <exception>

namespace fezbeky
{

void LookTask::expect(std::int64_t job)
{
    wanted_ = job;
}

void LookTask::run(std::int64_t job, const std::filesystem::path& file,
                   const std::vector<std::int64_t>& timesMs)
{
    std::vector<QByteArray> pictures(timesMs.size());
    if (wanted_ == job)
    {
        try
        {
            pictures = VideoReader(file).picturesAt(kSide, timesMs,
                                                    [this, job]
                                                    {
                                                        return wanted_ == job;
                                                    });
        }
        catch (const std::exception& error)
        {
            qInfo("Cannot look at a video: %s", error.what());
        }
    }
    emit looked(job, pictures);
}

} // namespace fezbeky
