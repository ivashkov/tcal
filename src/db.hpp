// SQLite storage of route summaries and thumbnails.
#pragma once

#include <sqlite3.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "fit.hpp"

namespace tcal {

struct Route {
    int64_t id = 0;
    std::string path;
    int64_t file_size = 0, file_mtime = 0;
    Summary summary;
    std::vector<uint8_t> thumbnail;  // PNG, empty if the route has no GPS data
    bool has_map = false;            // false while the thumbnail still lacks map tiles
};

// One connection; use a separate Database per thread. Methods throw std::runtime_error.
class Database {
public:
    explicit Database(const std::string &file);
    ~Database();
    Database(const Database &) = delete;
    Database &operator=(const Database &) = delete;

    std::vector<Route> routes();  // newest first
    std::optional<Route> find_by_path(const std::string &path);
    std::optional<Route> find_by_start(int64_t start_time);
    void save(const Route &route);  // inserts when route.id is 0, else updates

    std::string setting(const std::string &key);
    void set_setting(const std::string &key, const std::string &value);

private:
    sqlite3 *db_ = nullptr;
    void exec(const char *sql);
    sqlite3_stmt *prepare(const std::string &sql);
    void finish(sqlite3_stmt *st);
    std::vector<Route> select(sqlite3_stmt *st);
};

}  // namespace tcal
