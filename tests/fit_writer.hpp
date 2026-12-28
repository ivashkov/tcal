// Writes synthetic FIT activity files for tests and demos.
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

#include "fit.hpp"

namespace tcal::test {

constexpr int64_t FIT_EPOCH = 631065600;

struct FitWriter {
    std::vector<uint8_t> body;

    void put(uint64_t v, int bytes, bool big = false) {
        for (int i = 0; i < bytes; i++)
            body.push_back(uint8_t(v >> (8 * (big ? bytes - 1 - i : i))));
    }

    struct Field { uint8_t num, size, type; };

    void define(int local, int global, const std::vector<Field> &fields, bool big = false) {
        body.push_back(uint8_t(0x40 | local));
        put(0, 1);
        put(big ? 1 : 0, 1);
        put(uint64_t(global), 2, big);
        put(fields.size(), 1);
        for (const Field &f : fields) body.insert(body.end(), {f.num, f.size, f.type});
    }

    std::vector<uint8_t> finish() const {
        std::vector<uint8_t> out{14, 0x20, 0x54, 0x08};
        for (int i = 0; i < 4; i++) out.push_back(uint8_t(body.size() >> (8 * i)));
        for (char c : {'.', 'F', 'I', 'T'}) out.push_back(uint8_t(c));
        out.insert(out.end(), {0, 0});  // header checksum is optional
        out.insert(out.end(), body.begin(), body.end());
        const uint16_t crc = fit_crc(out.data(), out.size());
        out.push_back(uint8_t(crc));
        out.push_back(uint8_t(crc >> 8));
        return out;
    }
};

// A loop ride of `seconds` samples, one per second, around the given centre.
inline std::vector<uint8_t> loop_ride(int64_t start, int seconds, double lat, double lon,
                                      double radius_m, int sport = 2) {
    FitWriter w;
    w.define(0, 20, {{253, 4, 0x86}, {0, 4, 0x85}, {1, 4, 0x85}, {5, 4, 0x86}, {6, 2, 0x84},
                     {3, 1, 0x02}, {4, 1, 0x02}});
    const double semi = 2147483648.0 / 180.0, pi = std::acos(-1.0);
    double distance = 0;
    const double base = 2 * pi * radius_m / seconds;
    for (int t = 0; t < seconds; t++) {
        const double a = 2 * pi * t / seconds;
        const double r = radius_m * (1 + 0.15 * std::sin(3 * a));
        const double speed = base * (1 + 0.3 * std::sin(7 * a));
        distance += speed;
        const double la = lat + r * std::sin(a) / 111320.0;
        const double lo = lon + r * std::cos(a) / (111320.0 * std::cos(lat * pi / 180));
        w.put(0, 1);
        w.put(uint64_t(start - FIT_EPOCH + t), 4);
        w.put(uint32_t(int32_t(la * semi)), 4);
        w.put(uint32_t(int32_t(lo * semi)), 4);
        w.put(uint64_t(distance * 100), 4);
        w.put(uint64_t(speed * 1000), 2);
        w.put(uint64_t(135 + 25 * std::sin(5 * a) + 3 * std::sin(61 * a)), 1);
        w.put(uint64_t(82 + 10 * std::sin(11 * a)), 1);
    }
    w.define(1, 18, {{253, 4, 0x86}, {2, 4, 0x86}, {7, 4, 0x86}, {8, 4, 0x86}, {9, 4, 0x86},
                     {5, 1, 0x00}});
    w.put(1, 1);
    w.put(uint64_t(start - FIT_EPOCH + seconds), 4);
    w.put(uint64_t(start - FIT_EPOCH), 4);
    w.put(uint64_t(seconds) * 1000, 4);
    w.put(uint64_t(seconds) * 1000, 4);
    w.put(uint64_t(distance * 100), 4);
    w.put(uint64_t(sport), 1);
    return w.finish();
}

}  // namespace tcal::test
