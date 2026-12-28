// Brings the database up to date with the .fit files in a directory.
#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <vector>

#include "db.hpp"
#include "thumbnail.hpp"

namespace tcal {

struct ImportResult {
    int added = 0, updated = 0, skipped = 0;
    std::vector<std::string> errors;  // "file name: reason"
    std::string summary() const;
};

// progress(done, total) is called before each file. Routes are never deleted:
// removing a file keeps its summary in the database.
ImportResult import_directory(Database &db, const std::string &dir, ThumbnailRenderer &renderer,
                              const std::function<void(int, int)> &progress = {},
                              const std::atomic<bool> *cancel = nullptr);

}  // namespace tcal
