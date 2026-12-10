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
    sqlite3* handle() noexcept { return db_; }

private:
    sqlite3* db_ = nullptr;
};

} // namespace taqsit
