#include "db.hpp"

#include <stdexcept>

namespace tcal {
namespace {

constexpr const char *COLUMNS =
    "path, file_size, file_mtime, start_time, sport, distance_m, moving_s, elapsed_s, "
    "max_hr, avg_hr, max_speed_mps, avg_speed_mps, max_cadence, avg_cadence, thumbnail, has_map";

void bind_text(sqlite3_stmt *st, int i, const std::string &s) {
    sqlite3_bind_text(st, i, s.c_str(), -1, SQLITE_TRANSIENT);
}

void bind_value(sqlite3_stmt *st, int i, double v) {
    if (has(v)) sqlite3_bind_double(st, i, v);
    else sqlite3_bind_null(st, i);
}

double column_value(sqlite3_stmt *st, int i) {
    return sqlite3_column_type(st, i) == SQLITE_NULL ? NONE : sqlite3_column_double(st, i);
}

}  // namespace

Database::Database(const std::string &file) {
    if (sqlite3_open(file.c_str(), &db_) != SQLITE_OK) {
        const std::string error = db_ ? sqlite3_errmsg(db_) : "out of memory";
        sqlite3_close(db_);
        throw std::runtime_error("cannot open database " + file + ": " + error);
    }
    sqlite3_busy_timeout(db_, 5000);
    exec("CREATE TABLE IF NOT EXISTS routes ("
         " id INTEGER PRIMARY KEY,"
         " path TEXT NOT NULL UNIQUE,"
         " file_size INTEGER NOT NULL, file_mtime INTEGER NOT NULL,"
         " start_time INTEGER NOT NULL, sport INTEGER NOT NULL,"
         " distance_m REAL, moving_s REAL, elapsed_s REAL,"
         " max_hr REAL, avg_hr REAL, max_speed_mps REAL, avg_speed_mps REAL,"
         " max_cadence REAL, avg_cadence REAL,"
         " thumbnail BLOB, has_map INTEGER NOT NULL DEFAULT 0);"
         "CREATE INDEX IF NOT EXISTS routes_start ON routes(start_time);"
         "CREATE TABLE IF NOT EXISTS settings (key TEXT PRIMARY KEY, value TEXT NOT NULL);");
}

Database::~Database() { sqlite3_close(db_); }

void Database::exec(const char *sql) {
    if (sqlite3_exec(db_, sql, nullptr, nullptr, nullptr) != SQLITE_OK) {
        const std::string error = sqlite3_errmsg(db_);
        throw std::runtime_error("database: " + error);
    }
}

sqlite3_stmt *Database::prepare(const std::string &sql) {
    sqlite3_stmt *st = nullptr;
    if (sqlite3_prepare_v2(db_, sql.c_str(), -1, &st, nullptr) != SQLITE_OK)
        throw std::runtime_error(std::string("database: ") + sqlite3_errmsg(db_));
    return st;
}

void Database::finish(sqlite3_stmt *st) {
    const int rc = sqlite3_step(st);
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE && rc != SQLITE_ROW)
        throw std::runtime_error(std::string("database: ") + sqlite3_errmsg(db_));
}

std::vector<Route> Database::select(sqlite3_stmt *st) {
    std::vector<Route> out;
    int rc;
    while ((rc = sqlite3_step(st)) == SQLITE_ROW) {
        Route r;
        r.id = sqlite3_column_int64(st, 0);
        r.path = reinterpret_cast<const char *>(sqlite3_column_text(st, 1));
        r.file_size = sqlite3_column_int64(st, 2);
        r.file_mtime = sqlite3_column_int64(st, 3);
        Summary &s = r.summary;
        s.start_time = sqlite3_column_int64(st, 4);
        s.sport = sqlite3_column_int(st, 5);
        double *values[] = {&s.distance, &s.moving_time, &s.elapsed_time, &s.max_hr, &s.avg_hr,
                            &s.max_speed, &s.avg_speed, &s.max_cadence, &s.avg_cadence};
        for (int i = 0; i < 9; i++) *values[i] = column_value(st, 6 + i);
        const auto *blob = static_cast<const uint8_t *>(sqlite3_column_blob(st, 15));
        if (blob) r.thumbnail.assign(blob, blob + sqlite3_column_bytes(st, 15));
        r.has_map = sqlite3_column_int(st, 16) != 0;
        out.push_back(std::move(r));
    }
    sqlite3_finalize(st);
    if (rc != SQLITE_DONE)
        throw std::runtime_error(std::string("database: ") + sqlite3_errmsg(db_));
    return out;
}

std::vector<Route> Database::routes() {
    return select(prepare(std::string("SELECT id, ") + COLUMNS +
                          " FROM routes ORDER BY start_time DESC"));
}

std::optional<Route> Database::find_by_path(const std::string &path) {
    auto *st = prepare(std::string("SELECT id, ") + COLUMNS + " FROM routes WHERE path = ?");
    bind_text(st, 1, path);
    auto rows = select(st);
    if (rows.empty()) return std::nullopt;
    return rows.front();
}

std::optional<Route> Database::find_by_start(int64_t start_time) {
    auto *st = prepare(std::string("SELECT id, ") + COLUMNS + " FROM routes WHERE start_time = ?");
    sqlite3_bind_int64(st, 1, start_time);
    auto rows = select(st);
    if (rows.empty()) return std::nullopt;
    return rows.front();
}

void Database::save(const Route &r) {
    auto *st = prepare(
        r.id ? std::string("UPDATE routes SET (") + COLUMNS +
                   ") = (?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13,?14,?15,?16) WHERE id = ?17"
             : std::string("INSERT INTO routes (") + COLUMNS +
                   ") VALUES (?1,?2,?3,?4,?5,?6,?7,?8,?9,?10,?11,?12,?13,?14,?15,?16)");
    const Summary &s = r.summary;
    bind_text(st, 1, r.path);
    sqlite3_bind_int64(st, 2, r.file_size);
    sqlite3_bind_int64(st, 3, r.file_mtime);
    sqlite3_bind_int64(st, 4, s.start_time);
    sqlite3_bind_int(st, 5, s.sport);
    const double values[] = {s.distance, s.moving_time, s.elapsed_time, s.max_hr, s.avg_hr,
                             s.max_speed, s.avg_speed, s.max_cadence, s.avg_cadence};
    for (int i = 0; i < 9; i++) bind_value(st, 6 + i, values[i]);
    if (r.thumbnail.empty()) sqlite3_bind_null(st, 15);
    else sqlite3_bind_blob(st, 15, r.thumbnail.data(), int(r.thumbnail.size()), SQLITE_TRANSIENT);
    sqlite3_bind_int(st, 16, r.has_map);
    if (r.id) sqlite3_bind_int64(st, 17, r.id);
    finish(st);
}

std::string Database::setting(const std::string &key) {
    auto *st = prepare("SELECT value FROM settings WHERE key = ?");
    bind_text(st, 1, key);
    std::string value;
    if (sqlite3_step(st) == SQLITE_ROW)
        value = reinterpret_cast<const char *>(sqlite3_column_text(st, 0));
    sqlite3_finalize(st);
    return value;
}

void Database::set_setting(const std::string &key, const std::string &value) {
    auto *st = prepare("INSERT OR REPLACE INTO settings (key, value) VALUES (?, ?)");
    bind_text(st, 1, key);
    bind_text(st, 2, value);
    finish(st);
}

}  // namespace tcal
