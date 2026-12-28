#include <glib.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <stdexcept>

#include "db.hpp"
#include "fit_writer.hpp"
#include "importer.hpp"

using namespace tcal;
namespace fs = std::filesystem;

static int failures = 0;
#define CHECK(x)                                                            \
    do {                                                                    \
        if (!(x)) std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x), failures++; \
    } while (0)
#define NEAR(a, b, tolerance) CHECK(std::fabs((a) - (b)) <= (tolerance))

static bool rejects(const std::vector<uint8_t> &bytes) {
    try {
        parse_fit(bytes.data(), bytes.size());
    } catch (const std::runtime_error &) {
        return true;
    }
    return false;
}

static void write(const fs::path &p, const std::vector<uint8_t> &bytes) {
    std::ofstream(p, std::ios::binary)
        .write(reinterpret_cast<const char *>(bytes.data()), std::streamsize(bytes.size()));
}

static void test_parse() {
    const int64_t start = 1796115600;
    const auto bytes = test::loop_ride(start, 600, 51.5, -0.16, 500);
    const Activity a = parse_fit(bytes.data(), bytes.size());
    const Summary &s = a.summary;
    CHECK(a.samples.size() == 600);
    CHECK(s.start_time == start);
    CHECK(s.sport == 2);
    NEAR(s.distance, 2 * 3.14159265 * 500, 5);
    NEAR(s.elapsed_time, 600, 1e-6);
    NEAR(s.moving_time, 600, 1e-6);
    NEAR(s.avg_speed, s.distance / 600, 1e-6);
    NEAR(s.max_speed, 2 * 3.14159265 * 500 / 600 * 1.3, 0.01);
    NEAR(s.max_hr, 162, 2);
    NEAR(s.avg_hr, 135, 1);
    NEAR(s.avg_cadence, 81.5, 1);
    NEAR(a.samples[0].lat, 51.5, 1e-5);
}

static void test_encodings() {
    // Big-endian definitions, invalid markers, compressed timestamps, developer fields.
    test::FitWriter w;
    w.define(0, 20, {{253, 4, 0x86}, {3, 1, 0x02}}, true);
    w.put(0, 1);
    w.put(1000000000, 4, true);
    w.put(0xFF, 1);  // heart rate not recorded
    w.define(1, 20, {{3, 1, 0x02}});
    w.body.push_back(0x80 | (1 << 5) | 5);  // compressed header, offset 5
    w.put(150, 1);
    w.body.insert(w.body.end(), {0x62, 0, 0, 20, 0, 1, 3, 1, 0x02, 1, 0, 2, 0});
    w.body.insert(w.body.end(), {0x02, 120, 0xAA, 0xBB});
    const auto bytes = w.finish();
    const Activity a = parse_fit(bytes.data(), bytes.size());
    CHECK(a.samples.size() == 2);  // the last record has no timestamp
    CHECK(!has(a.samples[0].heart_rate));
    CHECK(a.samples[1].heart_rate == 150);
    CHECK(a.samples[1].time - a.samples[0].time == 5);  // 1000000000 & 31 == 0
    CHECK(!has(a.summary.distance));
    CHECK(a.summary.max_hr == 150);
}

static void test_bad_input() {
    auto good = test::loop_ride(1796115600, 60, 51.5, -0.16, 100);
    CHECK(rejects({}));
    CHECK(rejects({1, 2, 3}));
    CHECK(rejects(std::vector<uint8_t>(good.begin(), good.end() - 10)));
    auto corrupt = good;
    corrupt[40] ^= 0xFF;
    CHECK(rejects(corrupt));
    // Damaged records behind a valid checksum must not read out of bounds.
    for (size_t i = 14; i < good.size() - 2; i += 7) {
        auto fuzz = good;
        fuzz[i] ^= 0xFF;
        const uint16_t crc = fit_crc(fuzz.data(), fuzz.size() - 2);
        fuzz[fuzz.size() - 2] = uint8_t(crc);
        fuzz[fuzz.size() - 1] = uint8_t(crc >> 8);
        rejects(fuzz);
    }
}

static void test_import(const fs::path &root) {
    const fs::path fits = root / "fits";
    fs::create_directories(fits);
    write(fits / "a.fit", test::loop_ride(1796115600, 600, 51.5, -0.16, 500));
    write(fits / "B.FIT", test::loop_ride(1796215600, 900, 51.5, -0.16, 800));
    write(fits / "broken.fit", {1, 2, 3});
    write(fits / "notes.txt", {1});

    Database db((root / "tcal.db").string());
    ThumbnailRenderer renderer((root / "tiles").string(), /*offline=*/true);
    ImportResult r = import_directory(db, fits.string(), renderer);
    CHECK(r.added == 2);
    CHECK(r.errors.size() == 1);

    auto routes = db.routes();
    CHECK(routes.size() == 2);
    CHECK(routes[0].summary.start_time == 1796215600);  // newest first
    CHECK(!routes[0].has_map);                          // offline
    CHECK(routes[0].thumbnail.size() > 100 && routes[0].thumbnail[1] == 'P');
    CHECK(has(routes[0].summary.max_hr));

    fs::copy_file(fits / "a.fit", fits / "copy.fit");
    r = import_directory(db, fits.string(), renderer);
    CHECK(r.added == 0 && r.updated == 0);
    CHECK(db.routes().size() == 2);

    fs::remove(fits / "a.fit");  // renamed: the route follows the file
    r = import_directory(db, fits.string(), renderer);
    CHECK(db.routes().size() == 2);
    CHECK(db.find_by_start(1796115600)->path == fs::absolute(fits / "copy.fit").string());

    fs::remove(fits / "B.FIT");  // deleted: the summary stays
    import_directory(db, fits.string(), renderer);
    CHECK(db.routes().size() == 2);

    db.set_setting("directory", "/x");
    CHECK(db.setting("directory") == "/x");
    CHECK(!import_directory(db, (root / "missing").string(), renderer).errors.empty());
}

int main() {
    g_autofree char *tmp = g_dir_make_tmp("tcal-test-XXXXXX", nullptr);
    test_parse();
    test_encodings();
    test_bad_input();
    test_import(tmp);
    fs::remove_all(tmp);
    std::printf(failures ? "%d checks failed\n" : "all tests passed\n", failures);
    return failures != 0;
}
