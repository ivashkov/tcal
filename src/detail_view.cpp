#include <shumate/shumate.h>

// libshumate 1.6 beta declares shumate_set_user_agent without a C linkage guard,
// so bind to the C symbol under another name.
extern "C" void set_map_user_agent(const char *agent) __asm__("shumate_set_user_agent");

#include <algorithm>
#include <string>

#include "format.hpp"
#include "thumbnail.hpp"
#include "ui.hpp"

namespace tcal {
namespace {

constexpr double LEFT = 48, RIGHT = 12, TOP = 4, BOTTOM = 18;
constexpr double PAUSE = 60;  // a longer gap between samples breaks the line

struct Metric {
    const char *name;
    double Sample::*field;
    const char *light, *dark;  // categorical slots 1-3 of the reference palette
};

const Metric METRICS[] = {
    {"Speed", &Sample::speed, "#257de0", "#338ced"},
    {"Heart rate", &Sample::heart_rate, "#f47230", "#e76624"},
    {"Cadence", &Sample::cadence, "#00b894", "#00a888"},
};

double nice_step(double range, int ticks) {
    const double raw = range / ticks, mag = std::pow(10, std::floor(std::log10(raw)));
    for (double f : {1.0, 2.0, 5.0})
        if (raw <= f * mag) return f * mag;
    return 10 * mag;
}

class DetailViewImpl;

struct Chart {
    DetailViewImpl *owner = nullptr;
    const Metric *metric = nullptr;
    GtkWidget *area = nullptr, *title = nullptr;
    double scale = 1;
    std::string unit;
};

class DetailViewImpl : public DetailView {
public:
    DetailViewImpl() {
        box_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
        message_ = label("Select a route in the list to see its details.", "dim-label", 0.5);
        gtk_widget_set_vexpand(message_, TRUE);
        gtk_box_append(GTK_BOX(box_), message_);

        content_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
        gtk_widget_set_vexpand(content_, TRUE);
        gtk_widget_set_visible(content_, FALSE);
        gtk_box_append(GTK_BOX(box_), content_);

        stats_ = gtk_flow_box_new();
        gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(stats_), GTK_SELECTION_NONE);
        gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(stats_), 12);
        gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(stats_), 18);
        gtk_widget_set_margin_start(stats_, 12);
        gtk_widget_set_margin_end(stats_, 12);
        gtk_box_append(GTK_BOX(content_), stats_);

        GtkWidget *paned = gtk_paned_new(GTK_ORIENTATION_VERTICAL);
        gtk_widget_set_vexpand(paned, TRUE);
        gtk_box_append(GTK_BOX(content_), paned);
        build_map();
        gtk_paned_set_start_child(GTK_PANED(paned), GTK_WIDGET(map_));
        gtk_paned_set_end_child(GTK_PANED(paned), build_charts());
        gtk_paned_set_position(GTK_PANED(paned), 300);
        gtk_paned_set_shrink_start_child(GTK_PANED(paned), FALSE);
        gtk_paned_set_shrink_end_child(GTK_PANED(paned), FALSE);
    }

    GtkWidget *widget() override { return box_; }

    void show_route(const Route *route) override {
        if (route && route->id == shown_id_ && route->file_mtime == shown_mtime_) return;
        shown_id_ = route ? route->id : 0;
        shown_mtime_ = route ? route->file_mtime : 0;
        samples_.clear();
        hover_ = -1;
        gtk_widget_set_visible(content_, route != nullptr);
        gtk_widget_set_visible(message_, route == nullptr);
        if (!route) return;

        std::string problem;
        try {
            samples_ = load_fit(route->path).samples;
        } catch (const std::exception &e) {
            problem = std::string("Map and charts unavailable: ") + e.what();
            shown_id_ = 0;  // try again next time
        }
        gtk_widget_set_visible(message_, !problem.empty());
        gtk_label_set_text(GTK_LABEL(message_), problem.c_str());

        fill_stats(*route);
        const int sport = route->summary.sport;
        charts_[0].scale = 3.6;
        charts_[0].unit = "km/h";
        charts_[1].scale = 1;
        charts_[1].unit = "bpm";
        charts_[2].scale = cadence_factor(sport);
        charts_[2].unit = cadence_unit(sport);
        update_axis();
        show_track();
    }

private:
    GtkWidget *box_, *content_, *message_, *stats_, *axis_choice_;
    ShumateSimpleMap *map_;
    ShumatePathLayer *path_;
    ShumateMarkerLayer *markers_;
    ShumateMarker *cursor_;
    Chart charts_[3];
    std::vector<Sample> samples_;
    std::vector<double> x_;  // km or seconds, one per sample, non-decreasing
    bool by_distance_ = true;
    int hover_ = -1;
    int64_t shown_id_ = 0, shown_mtime_ = 0;

    void build_map() {
        set_map_user_agent(USER_AGENT);
        map_ = shumate_simple_map_new();
        g_autoptr(ShumateMapSourceRegistry) registry =
            shumate_map_source_registry_new_with_defaults();
        ShumateMapSource *source =
            shumate_map_source_registry_get_by_id(registry, SHUMATE_MAP_SOURCE_OSM_MAPNIK);
        shumate_simple_map_set_map_source(map_, source);
        ShumateViewport *viewport = shumate_simple_map_get_viewport(map_);
        path_ = shumate_path_layer_new(viewport);
        GdkRGBA line{0.85f, 0.11f, 0.38f, 1.0f};
        shumate_path_layer_set_stroke_color(path_, &line);
        shumate_path_layer_set_stroke_width(path_, 3.5);
        shumate_simple_map_add_overlay_layer(map_, SHUMATE_LAYER(path_));
        markers_ = shumate_marker_layer_new(viewport);
        shumate_simple_map_add_overlay_layer(map_, SHUMATE_LAYER(markers_));
        cursor_ = shumate_marker_new();
        GtkWidget *dot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_add_css_class(dot, "map-cursor");
        gtk_widget_set_size_request(dot, 14, 14);
        shumate_marker_set_child(cursor_, dot);
        gtk_widget_set_visible(GTK_WIDGET(cursor_), FALSE);
        shumate_marker_layer_add_marker(markers_, cursor_);
        gtk_widget_set_size_request(GTK_WIDGET(map_), -1, 180);
        // The zoom that fits the route depends on the map's size, known once it is shown.
        g_signal_connect(map_, "map", G_CALLBACK(+[](GtkWidget *, gpointer self) {
                             g_idle_add_once(
                                 [](gpointer s) { static_cast<DetailViewImpl *>(s)->fit_map(); },
                                 self);
                         }),
                         this);
    }

    GtkWidget *build_charts() {
        GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_widget_set_halign(bar, GTK_ALIGN_END);
        gtk_widget_set_margin_end(bar, 12);
        const char *choices[] = {"Distance", "Time", nullptr};
        axis_choice_ = gtk_drop_down_new_from_strings(choices);
        g_signal_connect(axis_choice_, "notify::selected",
                         G_CALLBACK(+[](GtkDropDown *, GParamSpec *, gpointer self) {
                             static_cast<DetailViewImpl *>(self)->update_axis();
                         }),
                         this);
        gtk_box_append(GTK_BOX(bar), label("Chart by"));
        gtk_box_append(GTK_BOX(bar), axis_choice_);
        gtk_box_append(GTK_BOX(box), bar);

        for (int i = 0; i < 3; i++) {
            Chart &c = charts_[i];
            c.owner = this;
            c.metric = &METRICS[i];
            c.title = label("", "heading");
            gtk_widget_set_margin_start(c.title, 12);
            c.area = gtk_drawing_area_new();
            gtk_widget_set_vexpand(c.area, TRUE);
            gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(c.area), 80);
            gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(c.area), draw, &c, nullptr);
            GtkEventController *motion = gtk_event_controller_motion_new();
            g_signal_connect(motion, "motion",
                             G_CALLBACK(+[](GtkEventControllerMotion *, double x, double,
                                            gpointer data) {
                                 auto *chart = static_cast<Chart *>(data);
                                 chart->owner->hover(x, gtk_widget_get_width(chart->area));
                             }),
                             &c);
            g_signal_connect(motion, "leave",
                             G_CALLBACK(+[](GtkEventControllerMotion *, gpointer self) {
                                 static_cast<DetailViewImpl *>(self)->set_hover(-1);
                             }),
                             this);
            gtk_widget_add_controller(c.area, motion);
            gtk_box_append(GTK_BOX(box), c.title);
            gtk_box_append(GTK_BOX(box), c.area);
        }
        return box;
    }

    void fill_stats(const Route &route) {
        gtk_flow_box_remove_all(GTK_FLOW_BOX(stats_));
        const Summary &s = route.summary;
        const double f = cadence_factor(s.sport);
        const std::pair<const char *, std::string> items[] = {
            {"Date", date_time(s.start_time)},
            {"Sport", sport_name(s.sport)},
            {"Distance", number(s.distance / 1000, 2, "km")},
            {"Moving time", duration(s.moving_time)},
            {"Elapsed", duration(s.elapsed_time)},
            {"Avg speed", number(s.avg_speed * 3.6, 1, "km/h")},
            {"Max speed", number(s.max_speed * 3.6, 1, "km/h")},
            {"Avg heart rate", number(s.avg_hr, 0, "bpm")},
            {"Max heart rate", number(s.max_hr, 0, "bpm")},
            {"Avg cadence", number(s.avg_cadence * f, 0, cadence_unit(s.sport))},
            {"Max cadence", number(s.max_cadence * f, 0, cadence_unit(s.sport))},
        };
        for (const auto &[name, value] : items) {
            GtkWidget *cell = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
            gtk_box_append(GTK_BOX(cell), label(name, "dim-label"));
            gtk_box_append(GTK_BOX(cell), label(value.c_str(), "title-4"));
            gtk_flow_box_append(GTK_FLOW_BOX(stats_), cell);
        }
    }

    void show_track() {
        shumate_path_layer_remove_all(path_);
        gtk_widget_set_visible(GTK_WIDGET(cursor_), FALSE);
        std::vector<const Sample *> fixes;
        for (const Sample &s : samples_)
            if (has(s.lat)) fixes.push_back(&s);
        const size_t stride = fixes.size() / 2000 + 1;
        for (size_t i = 0; i < fixes.size(); i++) {
            if (i % stride && i + 1 != fixes.size()) continue;
            ShumateCoordinate *node = shumate_coordinate_new_full(fixes[i]->lat, fixes[i]->lon);
            shumate_path_layer_add_node(path_, SHUMATE_LOCATION(node));
        }
        fit_map();
    }

    void fit_map() {
        double south = 90, north = -90, west = 180, east = -180;
        for (const Sample &s : samples_) {
            if (!has(s.lat)) continue;
            south = std::min(south, s.lat);
            north = std::max(north, s.lat);
            west = std::min(west, s.lon);
            east = std::max(east, s.lon);
        }
        if (south > north) return;
        int width = gtk_widget_get_width(GTK_WIDGET(map_));
        int height = gtk_widget_get_height(GTK_WIDGET(map_));
        if (width <= 0 || height <= 0) width = 800, height = 300;
        auto mercator = [](double lat) {
            return (1 - std::asinh(std::tan(lat * G_PI / 180)) / G_PI) / 2;
        };
        const double w = std::max((east - west) / 360, 1e-7);
        const double h = std::max(mercator(south) - mercator(north), 1e-7);
        const double zoom =
            std::floor(std::log2(std::min(width * 0.9 / (256 * w), height * 0.85 / (256 * h))));
        ShumateViewport *viewport = shumate_simple_map_get_viewport(map_);
        shumate_viewport_set_zoom_level(viewport, std::clamp(zoom, 1.0, 17.0));
        shumate_location_set_location(SHUMATE_LOCATION(viewport), (south + north) / 2,
                                      (west + east) / 2);
    }

    void update_axis() {
        const bool any_distance = std::any_of(samples_.begin(), samples_.end(), [](const Sample &s) {
            return has(s.distance) && s.distance > 0;
        });
        by_distance_ = any_distance && gtk_drop_down_get_selected(GTK_DROP_DOWN(axis_choice_)) == 0;
        x_.clear();
        double last = 0;
        for (const Sample &s : samples_) {
            double v = by_distance_ ? s.distance / 1000 : double(s.time - samples_.front().time);
            if (has(v)) last = std::max(last, v);
            x_.push_back(last);
        }
        set_hover(-1);
    }

    void hover(double px, int width) {
        if (x_.empty() || width <= LEFT + RIGHT) return;
        const double target =
            std::clamp((px - LEFT) / (width - LEFT - RIGHT), 0.0, 1.0) * x_.back();
        size_t i = std::lower_bound(x_.begin(), x_.end(), target) - x_.begin();
        set_hover(int(std::min(i, x_.size() - 1)));
    }

    void set_hover(int index) {
        hover_ = index;
        std::string where;
        if (index >= 0)
            where = by_distance_ ? number(x_[index], 2, "km") : duration(x_[index]);
        for (Chart &c : charts_) {
            std::string title = std::string(c.metric->name) + " (" + c.unit + ")";
            if (index >= 0)
                title += "   " + number(samples_[index].*c.metric->field * c.scale,
                                        c.scale == 3.6 ? 1 : 0, c.unit.c_str()) +
                         " at " + where;
            gtk_label_set_text(GTK_LABEL(c.title), title.c_str());
            gtk_widget_queue_draw(c.area);
        }
        const bool located = index >= 0 && has(samples_[index].lat);
        if (located)
            shumate_location_set_location(SHUMATE_LOCATION(cursor_), samples_[index].lat,
                                          samples_[index].lon);
        gtk_widget_set_visible(GTK_WIDGET(cursor_), located);
    }

    static void draw(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer data) {
        const Chart &c = *static_cast<Chart *>(data);
        const DetailViewImpl &v = *c.owner;
        const double pw = width - LEFT - RIGHT, ph = height - TOP - BOTTOM;
        if (pw <= 0 || ph <= 0) return;

        GdkRGBA ink;
        gtk_widget_get_color(GTK_WIDGET(area), &ink);
        const bool dark = ink.red + ink.green + ink.blue > 1.5;
        auto set_ink = [&](double alpha) {
            cairo_set_source_rgba(cr, ink.red, ink.green, ink.blue, alpha);
        };
        cairo_set_font_size(cr, 11);

        std::vector<double> values;
        double max = 0, min = HUGE_VAL;
        for (const Sample &s : v.samples_) {
            const double y = s.*c.metric->field * c.scale;
            values.push_back(y);
            if (has(y)) max = std::max(max, y), min = std::min(min, y);
        }
        if (min > max) {
            set_ink(0.6);
            cairo_move_to(cr, LEFT, height / 2.0);
            cairo_show_text(cr, "Not recorded");
            return;
        }
        // Heart rate never nears zero, so its axis starts just below the data.
        const bool from_zero = c.metric->field != &Sample::heart_rate;
        const double step = nice_step(std::max(max - (from_zero ? 0 : min), 1.0), 3);
        const double lo = from_zero ? 0 : std::floor(min / step) * step;
        const double hi = std::max(std::ceil(max / step) * step, lo + step);
        const double xmax = std::max(v.x_.back(), 1e-9);
        auto sx = [&](double x) { return LEFT + x / xmax * pw; };
        auto sy = [&](double y) { return TOP + (hi - y) / (hi - lo) * ph; };

        cairo_set_line_width(cr, 1);
        for (double y = lo; y <= hi + step / 2; y += step) {
            set_ink(0.12);
            cairo_move_to(cr, LEFT, std::round(sy(y)) + 0.5);
            cairo_line_to(cr, LEFT + pw, std::round(sy(y)) + 0.5);
            cairo_stroke(cr);
            set_ink(0.6);
            const std::string text = number(y, 0);
            cairo_text_extents_t e;
            cairo_text_extents(cr, text.c_str(), &e);
            cairo_move_to(cr, LEFT - 6 - e.x_advance, sy(y) + 4);
            cairo_show_text(cr, text.c_str());
        }
        const int ticks = std::max(2, int(pw / 110));
        const double unit = v.by_distance_ ? 1 : 60;  // label time in minutes
        const double xstep = nice_step(xmax / unit, ticks);
        for (double x = 0; x * unit <= xmax; x += xstep) {
            const std::string text = number(x, xstep < 1 ? 1 : 0, v.by_distance_ ? "km" : "min");
            cairo_text_extents_t e;
            cairo_text_extents(cr, text.c_str(), &e);
            set_ink(0.6);
            cairo_move_to(cr, std::min(sx(x * unit) - e.x_advance / 2, width - e.x_advance),
                          height - 4);
            cairo_show_text(cr, text.c_str());
        }

        GdkRGBA color;
        gdk_rgba_parse(&color, dark ? c.metric->dark : c.metric->light);
        gdk_cairo_set_source_rgba(cr, &color);
        cairo_set_line_width(cr, 2);
        cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        // One averaged point per two pixels keeps long recordings readable.
        double sum = 0, xsum = 0;
        int count = 0, bucket = -1;
        bool pen = false;
        auto flush = [&] {
            if (!count) return;
            const double px = sx(xsum / count), py = sy(sum / count);
            if (pen) cairo_line_to(cr, px, py);
            else cairo_move_to(cr, px, py);
            pen = true;
            sum = xsum = 0;
            count = 0;
        };
        for (size_t i = 0; i < values.size(); i++) {
            const bool paused = i && v.samples_[i].time - v.samples_[i - 1].time > PAUSE;
            const int b = int((sx(v.x_[i]) - LEFT) / 2);
            if (paused || !has(values[i])) {
                flush();
                pen = false;
                if (!has(values[i])) continue;
            }
            if (b != bucket) flush(), bucket = b;
            sum += values[i];
            xsum += v.x_[i];
            count++;
        }
        flush();
        cairo_stroke(cr);

        if (v.hover_ >= 0) {
            const double px = std::round(sx(v.x_[v.hover_])) + 0.5;
            set_ink(0.45);
            cairo_set_line_width(cr, 1);
            cairo_move_to(cr, px, TOP);
            cairo_line_to(cr, px, TOP + ph);
            cairo_stroke(cr);
            if (has(values[v.hover_])) {
                gdk_cairo_set_source_rgba(cr, &color);
                cairo_arc(cr, px, sy(values[v.hover_]), 4, 0, 2 * G_PI);
                cairo_fill(cr);
            }
        }
    }
};

}  // namespace

std::unique_ptr<DetailView> DetailView::create() { return std::make_unique<DetailViewImpl>(); }

}  // namespace tcal
