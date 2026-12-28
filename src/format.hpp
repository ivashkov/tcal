// Metric formatting of route values.
#pragma once

#include <cstdint>
#include <ctime>
#include <string>

#include "fit.hpp"

namespace tcal {

inline std::string number(double v, int decimals, const char *unit = "") {
    if (!has(v)) return "–";
    char buf[64];
    std::snprintf(buf, sizeof buf, "%.*f%s%s", decimals, v, *unit ? " " : "", unit);
    return buf;
}

inline std::string duration(double seconds) {
    if (!has(seconds)) return "–";
    const long t = std::lround(seconds);
    char buf[32];
    std::snprintf(buf, sizeof buf, "%ld:%02ld:%02ld", t / 3600, t / 60 % 60, t % 60);
    return buf;
}

inline std::tm local_time(int64_t unix_seconds) {
    const std::time_t t = std::time_t(unix_seconds);
    std::tm tm{};
    localtime_r(&t, &tm);
    return tm;
}

inline std::string date_time(int64_t unix_seconds, const char *format = "%Y-%m-%d %H:%M") {
    const std::tm tm = local_time(unix_seconds);
    char buf[64];
    return std::strftime(buf, sizeof buf, format, &tm) ? buf : "";
}

inline std::string sport_name(int sport) {
    switch (sport) {
        case 1: return "Running";
        case 2: return "Cycling";
        case 5: return "Swimming";
        case 11: return "Walking";
        case 17: return "Hiking";
        default: return "Activity";
    }
}

// Running and walking cadence is stored per leg; show steps per minute.
inline double cadence_factor(int sport) { return sport == 1 || sport == 11 || sport == 17 ? 2 : 1; }
inline const char *cadence_unit(int sport) { return cadence_factor(sport) == 2 ? "spm" : "rpm"; }

}  // namespace tcal
