#include "thumbnail.hpp"

#include <cairo.h>
#include <glib/gstdio.h>
#include <libsoup/soup.h>

#include <algorithm>
#include <cmath>
#include <ctime>

namespace tcal {
namespace {

constexpr int TILE = 256;
constexpr int MARGIN = 10;
constexpr int MAX_ZOOM = 17;
constexpr time_t TILE_LIFETIME = 30 * 24 * 3600;

struct Point { double x, y; };

// Web Mercator, in fractions of the world width.
Point project(double lat, double lon) {
    const double rad = lat * G_PI / 180.0;
    return {(lon + 180.0) / 360.0, (1.0 - std::asinh(std::tan(rad)) / G_PI) / 2.0};
}

cairo_status_t append(void *closure, const unsigned char *data, unsigned int length) {
    auto *out = static_cast<std::vector<uint8_t> *>(closure);
    out->insert(out->end(), data, data + length);
    return CAIRO_STATUS_SUCCESS;
}

}  // namespace

ThumbnailRenderer::ThumbnailRenderer(std::string cache_dir, bool offline)
    : cache_dir_(std::move(cache_dir)), offline_(offline) {
    session_ = soup_session_new_with_options("user-agent", USER_AGENT, "timeout", 10, nullptr);
}

ThumbnailRenderer::~ThumbnailRenderer() { g_object_unref(session_); }

std::string ThumbnailRenderer::tile_path(int zoom, int x, int y) {
    g_autofree char *dir = g_strdup_printf("%s/%d/%d", cache_dir_.c_str(), zoom, x);
    g_autofree char *path = g_strdup_printf("%s/%d.png", dir, y);
    GStatBuf info;
    const bool cached = g_stat(path, &info) == 0;
    if (cached && (offline_ || std::time(nullptr) - info.st_mtime < TILE_LIFETIME)) return path;
    if (offline_) return "";

    g_autofree char *url =
        g_strdup_printf("https://tile.openstreetmap.org/%d/%d/%d.png", zoom, x, y);
    g_autoptr(SoupMessage) message = soup_message_new("GET", url);
    g_autoptr(GError) error = nullptr;
    g_autoptr(GBytes) body = soup_session_send_and_read(session_, message, nullptr, &error);
    if (!body || soup_message_get_status(message) != SOUP_STATUS_OK) {
        offline_ = true;  // don't hammer the server or wait on a dead network again
        return cached ? path : "";
    }
    gsize size = 0;
    const auto *data = static_cast<const char *>(g_bytes_get_data(body, &size));
    g_mkdir_with_parents(dir, 0700);
    if (!g_file_set_contents(path, data, gssize(size), nullptr)) return "";
    return path;
}

std::vector<uint8_t> ThumbnailRenderer::render(const std::vector<Sample> &samples, bool &has_map) {
    has_map = false;
    std::vector<Point> points;
    for (const Sample &s : samples)
        if (has(s.lat)) points.push_back(project(s.lat, s.lon));
    if (points.empty()) return {};

    Point lo = points[0], hi = points[0];
    for (const Point &p : points) {
        lo = {std::min(lo.x, p.x), std::min(lo.y, p.y)};
        hi = {std::max(hi.x, p.x), std::max(hi.y, p.y)};
    }
    const double span = std::max(hi.x - lo.x, hi.y - lo.y);
    int zoom = MAX_ZOOM;
    while (zoom > 0 && span * TILE * (1 << zoom) > THUMBNAIL_SIZE - 2 * MARGIN) zoom--;
    const double world = double(TILE) * (1 << zoom);
    const double left = (lo.x + hi.x) / 2 * world - THUMBNAIL_SIZE / 2.0;
    const double top = (lo.y + hi.y) / 2 * world - THUMBNAIL_SIZE / 2.0;

    cairo_surface_t *surface =
        cairo_image_surface_create(CAIRO_FORMAT_ARGB32, THUMBNAIL_SIZE, THUMBNAIL_SIZE);
    cairo_t *cr = cairo_create(surface);
    cairo_set_source_rgb(cr, 0.91, 0.90, 0.87);
    cairo_paint(cr);

    has_map = true;
    const int tiles = 1 << zoom;
    for (int ty = int(std::floor(top / TILE)); ty * TILE < top + THUMBNAIL_SIZE; ty++) {
        for (int tx = int(std::floor(left / TILE)); tx * TILE < left + THUMBNAIL_SIZE; tx++) {
            if (ty < 0 || ty >= tiles) continue;
            const std::string path = tile_path(zoom, ((tx % tiles) + tiles) % tiles, ty);
            cairo_surface_t *tile =
                path.empty() ? nullptr : cairo_image_surface_create_from_png(path.c_str());
            if (!tile || cairo_surface_status(tile) != CAIRO_STATUS_SUCCESS) {
                has_map = false;
            } else {
                cairo_set_source_surface(cr, tile, std::round(tx * TILE - left),
                                         std::round(ty * TILE - top));
                cairo_paint(cr);
            }
            if (tile) cairo_surface_destroy(tile);
        }
    }

    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    for (const Point &p : points) cairo_line_to(cr, p.x * world - left, p.y * world - top);
    cairo_set_source_rgb(cr, 1, 1, 1);
    cairo_set_line_width(cr, 4.5);
    cairo_stroke_preserve(cr);
    cairo_set_source_rgb(cr, 0.85, 0.11, 0.38);
    cairo_set_line_width(cr, 2.5);
    cairo_stroke(cr);

    std::vector<uint8_t> png;
    cairo_surface_write_to_png_stream(surface, append, &png);
    cairo_destroy(cr);
    cairo_surface_destroy(surface);
    return png;
}

}  // namespace tcal
