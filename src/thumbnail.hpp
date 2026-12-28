// Renders the 128x128 route image over OpenStreetMap tiles.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "fit.hpp"

typedef struct _SoupSession SoupSession;

namespace tcal {

inline constexpr int THUMBNAIL_SIZE = 128;
inline constexpr const char *USER_AGENT = "tcal/0.1";

class ThumbnailRenderer {
public:
    // Tiles are cached in cache_dir. With offline set, only cached tiles are used.
    explicit ThumbnailRenderer(std::string cache_dir, bool offline = false);
    ~ThumbnailRenderer();
    ThumbnailRenderer(const ThumbnailRenderer &) = delete;
    ThumbnailRenderer &operator=(const ThumbnailRenderer &) = delete;

    // Returns PNG bytes, or nothing if the samples carry no positions.
    // has_map is false if any tile was unavailable.
    std::vector<uint8_t> render(const std::vector<Sample> &samples, bool &has_map);

private:
    std::string cache_dir_;
    bool offline_;
    SoupSession *session_ = nullptr;
    std::string tile_path(int zoom, int x, int y);  // empty if unavailable
};

}  // namespace tcal
