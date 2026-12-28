// Minimal decoder for Garmin FIT activity files.
#pragma once

#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace tcal {

inline constexpr double NONE = NAN;  // marks a value the file did not provide
inline bool has(double v) { return !std::isnan(v); }

struct Sample {
    int64_t time = 0;  // Unix seconds
    double lat = NONE, lon = NONE;  // degrees
    double distance = NONE;         // metres from start
    double speed = NONE;            // m/s
    double heart_rate = NONE;       // bpm
    double cadence = NONE;          // rpm
};

struct Summary {
    int64_t start_time = 0;  // Unix seconds
    int sport = 0;           // FIT sport enum
    double distance = NONE;  // metres
    double moving_time = NONE, elapsed_time = NONE;  // seconds
    double max_hr = NONE, avg_hr = NONE;
    double max_speed = NONE, avg_speed = NONE;  // m/s
    double max_cadence = NONE, avg_cadence = NONE;
};

struct Activity {
    Summary summary;
    std::vector<Sample> samples;
};

// Both throw std::runtime_error on unreadable or malformed input.
Activity parse_fit(const uint8_t *data, size_t size);
Activity load_fit(const std::string &path);

uint16_t fit_crc(const uint8_t *data, size_t size);

}  // namespace tcal
