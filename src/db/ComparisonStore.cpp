// SPDX-License-Identifier: MIT
#include "db/ComparisonStore.hpp"

#include <QHash>

#include <string>
#include <system_error>
#include <vector>

namespace fezbeky
{

ComparisonStore::ComparisonStore(const std::filesystem::path& file, int revision)
{
    try
    {
        open(file, revision);
        return;
    }
    catch (const DatabaseError& error)
    {
        qWarning("Starting the saved comparisons again: %s", error.what());
    }
    db_.reset();
    for (const char* suffix : {"", "-wal", "-shm"})
    {
        std::error_code ignored;
        std::filesystem::remove(file.string() + suffix, ignored);
    }
    try
    {
        open(file, revision);
        return;
    }
    catch (const DatabaseError& error)
    {
        qWarning("Comparisons can't be saved: %s", error.what());
    }
    db_.reset();
    try
    {
        open(":memory:", revision);
    }
    catch (const DatabaseError&)
    {
        db_.reset(); // out of memory; everything is worked out every time then
    }
}

void ComparisonStore::open(const std::filesystem::path& file, int revision)
{
    db_.emplace(file, Database::Mode::ReadWrite);
    const int version = db_->userVersion();
    if (version != 0 && version != kSchemaVersion)
    {
        throw DatabaseError("it was made by another version of the app");
    }
    if (version == 0)
    {
        Transaction create(*db_);
        db_->exec("CREATE TABLE file_digest (path BLOB PRIMARY KEY, size INTEGER NOT NULL, "
                  "mtime_ns INTEGER NOT NULL, digest BLOB NOT NULL);"
                  "CREATE TABLE compared (part_id INTEGER NOT NULL, part_strip INTEGER NOT NULL, "
                  "whole_id INTEGER NOT NULL, whole_strip INTEGER NOT NULL, "
                  "revision INTEGER NOT NULL, percent INTEGER NOT NULL, "
                  "PRIMARY KEY (part_id, whole_id));");
        db_->setUserVersion(kSchemaVersion);
        create.commit();
    }
    // Also finds a damaged file now rather than halfway through a search.
    Statement check = db_->prepare("PRAGMA quick_check(1)");
    if (!check.step() || check.text(0) != u"ok")
    {
        throw DatabaseError("the file is damaged");
    }
    check.reset();
    db_->exec(("DELETE FROM compared WHERE revision != " + std::to_string(revision)).c_str());
    db_->exec(("CREATE TEMP TABLE current AS SELECT " + std::to_string(revision) + " AS revision")
                  .c_str());
}

QByteArray ComparisonStore::digest(const std::filesystem::path& path, std::int64_t size,
                                   std::int64_t mtimeNs)
{
    if (!db_)
    {
        return {};
    }
    try
    {
        Statement find = db_->prepare(
            "SELECT digest FROM file_digest WHERE path = ?1 AND size = ?2 AND mtime_ns = ?3");
        find.bindBlob(1, QByteArray::fromStdString(path.native())).bind(2, size).bind(3, mtimeNs);
        return find.step() ? find.blob(0) : QByteArray();
    }
    catch (const DatabaseError& error)
    {
        qWarning("Saved comparisons: %s", error.what());
        return {};
    }
}

void ComparisonStore::saveDigest(const std::filesystem::path& path, std::int64_t size,
                                 std::int64_t mtimeNs, const QByteArray& digest)
{
    if (!db_)
    {
        return;
    }
    try
    {
        Statement save = db_->prepare("INSERT OR REPLACE INTO file_digest (path, size, mtime_ns, "
                                      "digest) VALUES (?1, ?2, ?3, ?4)");
        save.bindBlob(1, QByteArray::fromStdString(path.native())).bind(2, size).bind(3, mtimeNs);
        save.bindBlob(4, digest).run();
    }
    catch (const DatabaseError& error)
    {
        qWarning("Saved comparisons: %s", error.what());
    }
}

std::map<ComparisonStore::Pair, int> ComparisonStore::percentages()
{
    std::map<Pair, int> result;
    if (!db_)
    {
        return result;
    }
    try
    {
        Statement all = db_->prepare(
            "SELECT part_id, part_strip, whole_id, whole_strip, percent FROM compared");
        while (all.step())
        {
            result[{all.integer(0), all.integer(1), all.integer(2), all.integer(3)}] =
                static_cast<int>(all.integer(4));
        }
    }
    catch (const DatabaseError& error)
    {
        qWarning("Saved comparisons: %s", error.what());
    }
    return result;
}

void ComparisonStore::savePercentage(const Pair& pair, int percent)
{
    if (!db_)
    {
        return;
    }
    try
    {
        Statement save = db_->prepare(
            "INSERT OR REPLACE INTO compared (part_id, part_strip, whole_id, whole_strip, "
            "revision, percent) VALUES (?1, ?2, ?3, ?4, (SELECT revision FROM current), ?5)");
        save.bind(1, pair[0]).bind(2, pair[1]).bind(3, pair[2]).bind(4, pair[3]);
        save.bind(5, percent).run();
    }
    catch (const DatabaseError& error)
    {
        qWarning("Saved comparisons: %s", error.what());
    }
}

void ComparisonStore::prune(const std::function<std::int64_t(std::int64_t)>& stripTime)
{
    if (!db_)
    {
        return;
    }
    try
    {
        QHash<std::int64_t, std::int64_t> times;
        const auto isCurrent = [&](std::int64_t id, std::int64_t time)
        {
            if (!times.contains(id))
            {
                times.insert(id, stripTime(id));
            }
            return times.value(id) == time;
        };
        std::vector<Pair> replaced;
        for (const auto& [pair, percent] : percentages())
        {
            if (!isCurrent(pair[0], pair[1]) || !isCurrent(pair[2], pair[3]))
            {
                replaced.push_back(pair);
            }
        }
        std::vector<QByteArray> deleted;
        {
            Statement all = db_->prepare("SELECT path FROM file_digest");
            while (all.step())
            {
                const std::filesystem::path path(all.blob(0).toStdString());
                std::error_code error;
                // With its folder out of sight too, the drive is only unplugged.
                if (!std::filesystem::exists(path, error) &&
                    std::filesystem::exists(path.parent_path(), error))
                {
                    deleted.push_back(all.blob(0));
                }
            }
        }
        Transaction transaction(*db_);
        Statement dropPair =
            db_->prepare("DELETE FROM compared WHERE part_id = ?1 AND whole_id = ?2");
        for (const Pair& pair : replaced)
        {
            dropPair.bind(1, pair[0]).bind(2, pair[2]).run();
        }
        Statement dropFile = db_->prepare("DELETE FROM file_digest WHERE path = ?1");
        for (const QByteArray& path : deleted)
        {
            dropFile.bindBlob(1, path).run();
        }
        transaction.commit();
    }
    catch (const DatabaseError& error)
    {
        qWarning("Saved comparisons: %s", error.what());
    }
}

} // namespace fezbeky
