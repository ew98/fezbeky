// SPDX-License-Identifier: MIT
#include "db/Database.hpp"

#include <sqlite3.h>

#include <string>

namespace fezbeky
{

namespace
{

class Check
{
public:
    static void result(sqlite3* db, int code, const char* what)
    {
        if (code != SQLITE_OK && code != SQLITE_DONE && code != SQLITE_ROW)
        {
            throw DatabaseError(std::string(what) + ": " +
                                (db ? sqlite3_errmsg(db) : sqlite3_errstr(code)));
        }
    }
};

} // namespace

Database::Database(const std::filesystem::path& file, Mode mode)
{
    const int flags = (mode == Mode::ReadOnly ? SQLITE_OPEN_READONLY
                                              : SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE) |
                      SQLITE_OPEN_NOMUTEX | SQLITE_OPEN_EXRESCODE;
    const int code = sqlite3_open_v2(file.c_str(), &db_, flags, nullptr);
    if (code != SQLITE_OK)
    {
        const std::string message = db_ ? sqlite3_errmsg(db_) : sqlite3_errstr(code);
        sqlite3_close(db_);
        db_ = nullptr;
        throw DatabaseError("Cannot open " + file.string() + ": " + message);
    }
    sqlite3_busy_timeout(db_, 5000);
    exec("PRAGMA foreign_keys = ON");
    if (mode == Mode::ReadWrite)
    {
        exec("PRAGMA journal_mode = WAL; PRAGMA synchronous = NORMAL");
    }
}

Database::~Database()
{
    sqlite3_close_v2(db_);
}

void Database::exec(const char* sql)
{
    char* error = nullptr;
    if (sqlite3_exec(db_, sql, nullptr, nullptr, &error) != SQLITE_OK)
    {
        const std::string message = error ? error : "unknown error";
        sqlite3_free(error);
        throw DatabaseError(message);
    }
}

Statement Database::prepare(const char* sql)
{
    return Statement(db_, sql);
}

std::int64_t Database::lastInsertId() const
{
    return sqlite3_last_insert_rowid(db_);
}

int Database::changes() const
{
    return sqlite3_changes(db_);
}

int Database::userVersion()
{
    Statement query = prepare("PRAGMA user_version");
    query.step();
    return static_cast<int>(query.integer(0));
}

void Database::setUserVersion(int version)
{
    exec(("PRAGMA user_version = " + std::to_string(version)).c_str());
}

sqlite3* Database::handle() const
{
    return db_;
}

Statement::Statement(sqlite3* db, const char* sql) : db_(db)
{
    Check::result(db_, sqlite3_prepare_v2(db_, sql, -1, &stmt_, nullptr), sql);
}

Statement::~Statement()
{
    sqlite3_finalize(stmt_);
}

Statement::Statement(Statement&& other) noexcept : db_(other.db_), stmt_(other.stmt_)
{
    other.stmt_ = nullptr;
}

Statement& Statement::bind(int index, std::int64_t value)
{
    Check::result(db_, sqlite3_bind_int64(stmt_, index, value), "bind");
    return *this;
}

Statement& Statement::bind(int index, int value)
{
    return bind(index, static_cast<std::int64_t>(value));
}

Statement& Statement::bind(int index, double value)
{
    Check::result(db_, sqlite3_bind_double(stmt_, index, value), "bind");
    return *this;
}

Statement& Statement::bind(int index, const QString& text)
{
    const QByteArray utf8 = text.toUtf8();
    Check::result(db_,
                  sqlite3_bind_text(stmt_, index, utf8.constData(), utf8.size(), SQLITE_TRANSIENT),
                  "bind");
    return *this;
}

Statement& Statement::bindBlob(int index, const QByteArray& bytes)
{
    // A zero-length blob, not NULL, for an empty path.
    Check::result(db_,
                  sqlite3_bind_blob(stmt_, index, bytes.constData() ? bytes.constData() : "",
                                    bytes.size(), SQLITE_TRANSIENT),
                  "bind");
    return *this;
}

Statement& Statement::bindNull(int index)
{
    Check::result(db_, sqlite3_bind_null(stmt_, index), "bind");
    return *this;
}

bool Statement::step()
{
    const int code = sqlite3_step(stmt_);
    Check::result(db_, code, sqlite3_sql(stmt_));
    return code == SQLITE_ROW;
}

void Statement::run()
{
    while (step())
    {
    }
    reset();
}

void Statement::reset()
{
    sqlite3_reset(stmt_);
    sqlite3_clear_bindings(stmt_);
}

bool Statement::isNull(int column) const
{
    return sqlite3_column_type(stmt_, column) == SQLITE_NULL;
}

std::int64_t Statement::integer(int column) const
{
    return sqlite3_column_int64(stmt_, column);
}

double Statement::real(int column) const
{
    return sqlite3_column_double(stmt_, column);
}

QString Statement::text(int column) const
{
    const auto* data = reinterpret_cast<const char*>(sqlite3_column_text(stmt_, column));
    return QString::fromUtf8(data, sqlite3_column_bytes(stmt_, column));
}

QByteArray Statement::blob(int column) const
{
    const auto* data = static_cast<const char*>(sqlite3_column_blob(stmt_, column));
    return QByteArray(data, sqlite3_column_bytes(stmt_, column));
}

Transaction::Transaction(Database& db) : db_(db)
{
    db_.exec("BEGIN IMMEDIATE");
}

Transaction::~Transaction()
{
    if (!done_)
    {
        try
        {
            db_.exec("ROLLBACK");
        }
        catch (const DatabaseError&)
        {
        }
    }
}

void Transaction::commit()
{
    db_.exec("COMMIT");
    done_ = true;
}

} // namespace fezbeky
