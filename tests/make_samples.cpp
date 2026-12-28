// Fills a folder with a few synthetic activities: make_samples <folder>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

#include "fit_writer.hpp"

int main(int argc, char **argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: make_samples <folder>\n");
        return 2;
    }
    std::filesystem::create_directories(argv[1]);
    // 2026-12-01 09:00 UTC, then every few days going back; loops in Hyde Park, London.
    const int64_t first = 1796115600;
    const int days[] = {0, 3, 9, 18, -12, -40, -75, -200};
    for (int i = 0; i < 8; i++) {
        const auto bytes = tcal::test::loop_ride(first + days[i] * 86400LL, 1800 + 420 * i,
                                                 51.5073, -0.1657, 500 + 150 * i, i % 3 ? 2 : 1);
        std::ofstream out(std::string(argv[1]) + "/sample" + std::to_string(i + 1) + ".fit",
                          std::ios::binary);
        out.write(reinterpret_cast<const char *>(bytes.data()), std::streamsize(bytes.size()));
        if (!out) return 1;
    }
    return 0;
}
