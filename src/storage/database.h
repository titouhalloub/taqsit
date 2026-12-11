#pragma once

#include <sqlite3.h>
#include <cstdint>
#include <string>

namespace taqsit {

class Database {
public:
    explicit Database(const std::string& path);
    ~Database();

    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    void migrate();
    void execute(const std::string& sql);
    std::int64_t scalarInt(const std::string& sql) const;

    // A .taqsit file is a portable SQLite snapshot. It can be moved manually
    // between supported Windows and Android builds using the same schema.
    void backupTo(const std::string& path) const;
    void restoreFrom(const std::string& path);
    static void validateBackup(const std::string& path);
    sqlite3* handle() noexcept { return db_; }

private:
    sqlite3* db_ = nullptr;
};

} // namespace taqsit
