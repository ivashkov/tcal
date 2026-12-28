#include "fit.hpp"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <stdexcept>

namespace tcal {
namespace {

constexpr int64_t FIT_EPOCH = 631065600;  // 1989-12-31T00:00:00Z
constexpr double SEMICIRCLE = 180.0 / 2147483648.0;
constexpr int MSG_SESSION = 18, MSG_RECORD = 20;
constexpr int F_TIMESTAMP = 253;

struct Field { uint8_t num, size, type; };
struct Definition {
    bool big_endian = false;
    uint16_t global = 0;
    std::vector<Field> fields;
    size_t developer_bytes = 0;
    bool valid = false;
};

using Values = std::map<int, double>;  // field number -> raw value, invalid ones omitted

// Decodes the first element of a numeric field; false if it is the invalid marker.
bool decode(const uint8_t *p, const Field &f, bool big_endian, double &out) {
    int width;
    bool is_signed = false, zero_invalid = false;
    switch (f.type & 0x1F) {
        case 0x00: case 0x02: case 0x0D: width = 1; break;
        case 0x01: width = 1; is_signed = true; break;
        case 0x0A: width = 1; zero_invalid = true; break;
        case 0x03: width = 2; is_signed = true; break;
        case 0x04: width = 2; break;
        case 0x0B: width = 2; zero_invalid = true; break;
        case 0x05: width = 4; is_signed = true; break;
        case 0x06: width = 4; break;
        case 0x0C: width = 4; zero_invalid = true; break;
        default: return false;  // strings, floats and 64-bit fields are not needed
    }
    if (f.size < width) return false;
    uint32_t v = 0;
    for (int i = 0; i < width; i++)
        v |= uint32_t(p[i]) << (8 * (big_endian ? width - 1 - i : i));
    const uint32_t all = width == 4 ? 0xFFFFFFFFu : (1u << (8 * width)) - 1;
    if (zero_invalid) {
        if (v == 0) return false;
    } else if (is_signed) {
        if (v == (all >> 1)) return false;
    } else if (v == all) {
        return false;
    }
    if (is_signed) {
        const uint32_t sign = 1u << (8 * width - 1);
        out = double(int64_t(v ^ sign) - int64_t(sign));
    } else {
        out = double(v);
    }
    return true;
}

double get(const Values &v, int num, double scale = 1.0) {
    auto it = v.find(num);
    return it == v.end() ? NONE : it->second / scale;
}

double first_of(double a, double b) { return has(a) ? a : b; }

struct Accumulator {
    double sum = 0, max = NONE;
    int count = 0;
    void add(double v) {
        if (!has(v)) return;
        sum += v;
        count++;
        if (!has(max) || v > max) max = v;
    }
    double avg() const { return count ? sum / count : NONE; }
};

// Combines the sessions of a multisport file into one route.
struct SessionTotals {
    int sessions = 0;
    Summary total;
    double hr_weight = 0, hr_sum = 0, cad_weight = 0, cad_sum = 0;

    static void add(double &to, double v) { if (has(v)) to = has(to) ? to + v : v; }
    static void top(double &to, double v) { if (has(v) && (!has(to) || v > to)) to = v; }

    void session(const Values &v) {
        const double start = get(v, 2);
        const double elapsed = get(v, 7, 1000), timer = get(v, 8, 1000);
        const double moving = first_of(get(v, 59, 1000), NONE);
        if (has(start) && (!total.start_time || int64_t(start) + FIT_EPOCH < total.start_time))
            total.start_time = int64_t(start) + FIT_EPOCH;
        if (!sessions) total.sport = int(first_of(get(v, 5), 0));
        add(total.distance, get(v, 9, 100));
        add(total.elapsed_time, first_of(elapsed, timer));
        add(total.moving_time, has(moving) && moving > 0 ? moving : timer);
        top(total.max_hr, get(v, 17));
        top(total.max_speed, first_of(get(v, 125, 1000), get(v, 15, 1000)));
        top(total.max_cadence, get(v, 19));
        const double weight = first_of(timer, 1);
        if (has(get(v, 16))) { hr_sum += get(v, 16) * weight; hr_weight += weight; }
        if (has(get(v, 18))) { cad_sum += get(v, 18) * weight; cad_weight += weight; }
        if (!sessions) total.avg_speed = first_of(get(v, 124, 1000), get(v, 14, 1000));
        else total.avg_speed = NONE;  // recomputed from distance and time
        sessions++;
    }
};

// Fills whatever the session messages lacked from the individual samples.
Summary summarize(const SessionTotals &st, const std::vector<Sample> &samples) {
    Summary s = st.total;
    if (st.hr_weight > 0) s.avg_hr = st.hr_sum / st.hr_weight;
    if (st.cad_weight > 0) s.avg_cadence = st.cad_sum / st.cad_weight;

    Accumulator hr, speed, cadence;
    double distance = NONE, moving = 0;
    for (size_t i = 0; i < samples.size(); i++) {
        const Sample &p = samples[i];
        hr.add(p.heart_rate);
        speed.add(p.speed);
        if (has(p.cadence) && p.cadence > 0) cadence.add(p.cadence);  // coasting excluded
        if (has(p.distance)) distance = p.distance;
        if (i && has(p.speed) && p.speed > 0.5) {
            const int64_t dt = p.time - samples[i - 1].time;
            if (dt > 0 && dt <= 30) moving += double(dt);
        }
    }
    if (!samples.empty()) {
        if (!s.start_time) s.start_time = samples.front().time;
        const double span = double(samples.back().time - samples.front().time);
        s.elapsed_time = first_of(s.elapsed_time, span);
        s.moving_time = first_of(s.moving_time, moving > 0 ? moving : span);
    }
    s.distance = first_of(s.distance, distance);
    s.max_hr = first_of(s.max_hr, hr.max);
    s.avg_hr = first_of(s.avg_hr, hr.avg());
    s.max_speed = first_of(s.max_speed, speed.max);
    s.max_cadence = first_of(s.max_cadence, cadence.max);
    s.avg_cadence = first_of(s.avg_cadence, cadence.avg());
    if (!has(s.avg_speed) && has(s.distance) && has(s.moving_time) && s.moving_time > 0)
        s.avg_speed = s.distance / s.moving_time;
    return s;
}

// Parses one FIT segment starting at data; returns the number of bytes it used.
size_t parse_segment(const uint8_t *data, size_t size, Activity &out, SessionTotals &totals) {
    if (size < 12 || (data[0] != 12 && data[0] != 14) || size < data[0] ||
        std::memcmp(data + 8, ".FIT", 4) != 0)
        throw std::runtime_error("not a FIT file");
    const size_t header = data[0];
    const size_t body = size_t(data[4]) | size_t(data[5]) << 8 | size_t(data[6]) << 16 |
                        size_t(data[7]) << 24;
    if (body > size - header || size - header - body < 2)
        throw std::runtime_error("truncated FIT file");
    const size_t end = header + body;
    const uint16_t stored = uint16_t(data[end] | data[end + 1] << 8);
    if (stored != fit_crc(data, end)) throw std::runtime_error("FIT checksum mismatch");

    Definition defs[16];
    uint32_t last_timestamp = 0;
    size_t pos = header;
    auto need = [&](size_t n) {
        if (n > end - pos) throw std::runtime_error("corrupt FIT record");
    };

    while (pos < end) {
        const uint8_t head = data[pos++];
        const bool compressed = head & 0x80;
        const int local = compressed ? (head >> 5) & 0x3 : head & 0x0F;

        if (!compressed && (head & 0x40)) {  // definition message
            Definition &d = defs[local];
            d = Definition{};
            need(5);
            d.big_endian = data[pos + 1] != 0;
            d.global = d.big_endian ? uint16_t(data[pos + 2] << 8 | data[pos + 3])
                                    : uint16_t(data[pos + 3] << 8 | data[pos + 2]);
            const int count = data[pos + 4];
            pos += 5;
            need(size_t(count) * 3);
            for (int i = 0; i < count; i++, pos += 3)
                d.fields.push_back({data[pos], data[pos + 1], data[pos + 2]});
            if (head & 0x20) {
                need(1);
                const int developer = data[pos++];
                need(size_t(developer) * 3);
                for (int i = 0; i < developer; i++, pos += 3) d.developer_bytes += data[pos + 1];
            }
            d.valid = true;
            continue;
        }

        const Definition &d = defs[local];
        if (!d.valid) throw std::runtime_error("FIT data without definition");
        Values values;
        for (const Field &f : d.fields) {
            need(f.size);
            double v;
            if (decode(data + pos, f, d.big_endian, v)) values[f.num] = v;
            pos += f.size;
        }
        need(d.developer_bytes);
        pos += d.developer_bytes;

        if (compressed) {
            const uint32_t offset = head & 0x1F;
            uint32_t t = (last_timestamp & ~0x1Fu) + offset;
            if (offset < (last_timestamp & 0x1F)) t += 0x20;
            values[F_TIMESTAMP] = last_timestamp = t;
        } else if (values.count(F_TIMESTAMP)) {
            last_timestamp = uint32_t(values[F_TIMESTAMP]);
        }

        if (d.global == MSG_SESSION) {
            totals.session(values);
        } else if (d.global == MSG_RECORD && values.count(F_TIMESTAMP)) {
            Sample s;
            s.time = int64_t(values[F_TIMESTAMP]) + FIT_EPOCH;
            const double lat = get(values, 0), lon = get(values, 1);
            if (has(lat) && has(lon) && (lat != 0 || lon != 0)) {
                const double la = lat * SEMICIRCLE, lo = lon * SEMICIRCLE;
                if (std::fabs(la) <= 85.0 && std::fabs(lo) <= 180.0) s.lat = la, s.lon = lo;
            }
            s.heart_rate = get(values, 3);
            s.cadence = get(values, 4);
            s.distance = get(values, 5, 100);
            s.speed = first_of(get(values, 73, 1000), get(values, 6, 1000));
            out.samples.push_back(s);
        }
    }
    return end + 2;
}

}  // namespace

uint16_t fit_crc(const uint8_t *data, size_t size) {
    static const uint16_t table[16] = {
        0x0000, 0xCC01, 0xD801, 0x1400, 0xF001, 0x3C00, 0x2800, 0xE401,
        0xA001, 0x6C00, 0x7800, 0xB401, 0x5000, 0x9C01, 0x8801, 0x4400};
    uint16_t crc = 0;
    for (size_t i = 0; i < size; i++) {
        uint16_t tmp = table[crc & 0xF];
        crc = uint16_t((crc >> 4) & 0x0FFF) ^ tmp ^ table[data[i] & 0xF];
        tmp = table[crc & 0xF];
        crc = uint16_t((crc >> 4) & 0x0FFF) ^ tmp ^ table[(data[i] >> 4) & 0xF];
    }
    return crc;
}

Activity parse_fit(const uint8_t *data, size_t size) {
    Activity activity;
    SessionTotals totals;
    size_t pos = parse_segment(data, size, activity, totals);
    // A file may hold several FIT segments back to back.
    while (size - pos >= 14 && std::memcmp(data + pos + 8, ".FIT", 4) == 0)
        pos += parse_segment(data + pos, size - pos, activity, totals);
    if (!totals.sessions && activity.samples.empty())
        throw std::runtime_error("no activity data");
    activity.summary = summarize(totals, activity.samples);
    return activity;
}

Activity load_fit(const std::string &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open " + path);
    const std::vector<uint8_t> bytes{std::istreambuf_iterator<char>(in),
                                     std::istreambuf_iterator<char>()};
    return parse_fit(bytes.data(), bytes.size());
}

}  // namespace tcal
