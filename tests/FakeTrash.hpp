// SPDX-License-Identifier: MIT
#pragma once

#include "trash/FileTrash.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace fezbeky
{

// Stands in for the file manager: moves the files to a folder of its own.
class FakeTrash : public FileTrash
{
public:
    explicit FakeTrash(std::filesystem::path folder) : folder_(std::move(folder))
    {
    }

    void request(const std::vector<std::filesystem::path>& files) override
    {
        requests.push_back(files);
        if (broken)
        {
            emit asked(false, QStringLiteral("no file manager"));
            return;
        }
        for (const std::filesystem::path& file : files)
        {
            if (file != stuck)
            {
                std::filesystem::rename(file, folder_ / std::to_string(++count_));
            }
        }
        emit asked(true, {});
    }

    void show() override
    {
        ++shows;
        emit shown(!broken, broken ? QStringLiteral("no file manager") : QString());
    }

    int shows = 0;
    bool broken = false;
    std::filesystem::path stuck;
    std::vector<std::vector<std::filesystem::path>> requests;

private:
    std::filesystem::path folder_;
    int count_ = 0;
};

} // namespace fezbeky
