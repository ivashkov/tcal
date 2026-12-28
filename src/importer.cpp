#include "importer.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>

namespace fs = std::filesystem;

namespace tcal {
namespace {

bool is_fit(const fs::path &p) {
    std::string ext = p.extension().string();
    for (char &c : ext) c = char(std::tolower(static_cast<unsigned char>(c)));
    return ext == ".fit";
}

}  // namespace

std::string ImportResult::summary() const {
    std::string s = std::to_string(added) + " added";
    if (updated) s += ", " + std::to_string(updated) + " updated";
    if (skipped) s += ", " + std::to_string(skipped) + " unchanged";
    if (!errors.empty()) s += ", " + std::to_string(errors.size()) + " failed";
    return s;
}

ImportResult import_directory(Database &db, const std::string &dir, ThumbnailRenderer &renderer,
                              const std::function<void(int, int)> &progress,
                              const std::atomic<bool> *cancel) {
    ImportResult result;
    std::vector<fs::path> files;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code type_error;
        if (it->is_regular_file(type_error) && is_fit(it->path())) files.push_back(it->path());
    }
    if (ec) {
        result.errors.push_back(dir + ": " + ec.message());
        return result;
    }
    std::sort(files.begin(), files.end());

    int done = 0;
    for (const fs::path &file : files) {
        if (cancel && *cancel) break;
        if (progress) progress(done++, int(files.size()));
        try {
            const std::string path = fs::absolute(file).string();
            const auto size = int64_t(fs::file_size(file));
            const auto mtime = int64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                                           fs::last_write_time(file).time_since_epoch())
                                           .count());
            auto known = db.find_by_path(path);
            const bool unchanged = known && known->file_size == size && known->file_mtime == mtime;
            // Retry thumbnails that were drawn while map tiles were unavailable.
            if (unchanged && (known->has_map || known->thumbnail.empty())) {
                result.skipped++;
                continue;
            }

            const Activity activity = load_fit(path);
            if (!known) {
                // The same recording under another name is not a second route.
                known = db.find_by_start(activity.summary.start_time);
                if (known && fs::exists(known->path)) {
                    result.skipped++;
                    continue;
                }
            }
            Route route;
            route.id = known ? known->id : 0;
            route.path = path;
            route.file_size = size;
            route.file_mtime = mtime;
            route.summary = activity.summary;
            route.thumbnail = renderer.render(activity.samples, route.has_map);
            db.save(route);
            if (!known) result.added++;
            else if (unchanged) result.skipped++;
            else result.updated++;
        } catch (const std::exception &e) {
            result.errors.push_back(file.filename().string() + ": " + e.what());
        }
    }
    return result;
}

}  // namespace tcal
