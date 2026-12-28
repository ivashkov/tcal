#include <string>

#include "format.hpp"
#include "ui.hpp"

namespace tcal {
namespace {

const char *MONTHS[] = {"January", "February", "March",     "April",   "May",      "June",
                        "July",    "August",   "September", "October", "November", "December"};

struct Totals {
    int count = 0;
    double distance = 0, time = 0;
    void add(const Route &r) {
        count++;
        if (has(r.summary.distance)) distance += r.summary.distance;
        if (has(r.summary.moving_time)) time += r.summary.moving_time;
    }
    std::string text() const {
        return std::to_string(count) + (count == 1 ? " route · " : " routes · ") +
               number(distance / 1000, 1, "km") + " · " + duration(time);
    }
};

void clear_grid(GtkWidget *grid) {
    while (GtkWidget *child = gtk_widget_get_first_child(grid))
        gtk_grid_remove(GTK_GRID(grid), child);
}

class CalendarViewImpl : public CalendarView {
public:
    explicit CalendarViewImpl(RouteActions actions) : actions_(std::move(actions)) {
        const std::tm now = local_time(std::time(nullptr));
        year_ = now.tm_year + 1900;
        month_ = now.tm_mon;

        box_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
        gtk_widget_set_margin_start(box_, 12);
        gtk_widget_set_margin_end(box_, 12);
        gtk_widget_set_margin_top(box_, 8);
        gtk_widget_set_margin_bottom(box_, 8);

        GtkWidget *nav = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
        gtk_box_append(GTK_BOX(nav), button("«", -12, "Previous year"));
        gtk_box_append(GTK_BOX(nav), button("‹", -1, "Previous month"));
        title_ = label("", "title-2", 0.5);
        gtk_widget_set_size_request(title_, 240, -1);
        gtk_box_append(GTK_BOX(nav), title_);
        gtk_box_append(GTK_BOX(nav), button("›", 1, "Next month"));
        gtk_box_append(GTK_BOX(nav), button("»", 12, "Next year"));
        gtk_widget_set_halign(nav, GTK_ALIGN_CENTER);
        gtk_box_append(GTK_BOX(box_), nav);

        month_total_ = label("", "title-4", 0.5);
        gtk_box_append(GTK_BOX(box_), month_total_);

        GtkWidget *body = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 24);
        days_ = gtk_grid_new();
        gtk_grid_set_column_homogeneous(GTK_GRID(days_), TRUE);
        gtk_grid_set_row_spacing(GTK_GRID(days_), 4);
        gtk_grid_set_column_spacing(GTK_GRID(days_), 4);
        gtk_widget_set_hexpand(days_, TRUE);
        gtk_box_append(GTK_BOX(body), days_);

        GtkWidget *side = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
        year_title_ = label("", "title-4");
        year_total_ = label("");
        months_ = gtk_grid_new();
        gtk_grid_set_column_spacing(GTK_GRID(months_), 14);
        gtk_grid_set_row_spacing(GTK_GRID(months_), 2);
        gtk_box_append(GTK_BOX(side), year_title_);
        gtk_box_append(GTK_BOX(side), year_total_);
        gtk_box_append(GTK_BOX(side), months_);
        gtk_box_append(GTK_BOX(body), side);

        GtkWidget *scroll = gtk_scrolled_window_new();
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), body);
        gtk_widget_set_vexpand(scroll, TRUE);
        gtk_box_append(GTK_BOX(box_), scroll);
        rebuild();
    }

    GtkWidget *widget() override { return box_; }

    void set_routes(const std::vector<Route> &routes) override {
        // Jump to the latest route the first time there is something to show.
        if (routes_.empty() && !routes.empty()) {
            const std::tm tm = local_time(routes.front().summary.start_time);
            year_ = tm.tm_year + 1900;
            month_ = tm.tm_mon;
        }
        routes_ = routes;
        rebuild();
    }

private:
    RouteActions actions_;
    std::vector<Route> routes_;
    int year_, month_;  // month is 0-11
    GtkWidget *box_, *title_, *month_total_, *days_, *year_title_, *year_total_, *months_;

    GtkWidget *button(const char *text, int step, const char *tooltip) {
        GtkWidget *b = gtk_button_new_with_label(text);
        gtk_widget_set_tooltip_text(b, tooltip);
        g_object_set_data(G_OBJECT(b), "step", GINT_TO_POINTER(step));
        g_signal_connect(b, "clicked", G_CALLBACK(+[](GtkButton *button, gpointer self) {
                             auto *view = static_cast<CalendarViewImpl *>(self);
                             const int step = GPOINTER_TO_INT(
                                 g_object_get_data(G_OBJECT(button), "step"));
                             const int m = view->year_ * 12 + view->month_ + step;
                             view->year_ = m / 12;
                             view->month_ = m % 12;
                             view->rebuild();
                         }),
                         this);
        return b;
    }

    GtkWidget *route_button(const Route &r) {
        const std::string text = number(r.summary.distance / 1000, 1, "km") + "\n" +
                                 duration(r.summary.moving_time);
        GtkWidget *b = gtk_button_new_with_label(text.c_str());
        gtk_widget_add_css_class(b, "route-day");
        const std::string tip = date_time(r.summary.start_time) + " " + sport_name(r.summary.sport);
        gtk_widget_set_tooltip_text(b, tip.c_str());
        g_object_set_data(G_OBJECT(b), "route", GINT_TO_POINTER(int(r.id)));
        g_signal_connect(b, "clicked", G_CALLBACK(+[](GtkButton *button, gpointer self) {
                             auto *view = static_cast<CalendarViewImpl *>(self);
                             view->actions_.open(
                                 GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "route")));
                         }),
                         this);
        return b;
    }

    void rebuild() {
        Totals month, year, per_month[12];
        std::vector<const Route *> by_day[32];
        for (auto it = routes_.rbegin(); it != routes_.rend(); ++it) {  // oldest first
            const std::tm tm = local_time(it->summary.start_time);
            if (tm.tm_year + 1900 != year_) continue;
            year.add(*it);
            per_month[tm.tm_mon].add(*it);
            if (tm.tm_mon == month_) {
                month.add(*it);
                by_day[tm.tm_mday].push_back(&*it);
            }
        }

        const std::string title = std::string(MONTHS[month_]) + " " + std::to_string(year_);
        gtk_label_set_text(GTK_LABEL(title_), title.c_str());
        gtk_label_set_text(GTK_LABEL(month_total_), month.text().c_str());

        clear_grid(days_);
        const char *weekdays[] = {"Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun"};
        for (int i = 0; i < 7; i++)
            gtk_grid_attach(GTK_GRID(days_), label(weekdays[i], "dim-label", 0.5), i, 0, 1, 1);
        std::tm first{};
        first.tm_year = year_ - 1900;
        first.tm_mon = month_;
        first.tm_mday = 1;
        first.tm_hour = 12;
        timegm(&first);  // fills tm_wday
        const int offset = (first.tm_wday + 6) % 7;
        const int length = g_date_get_days_in_month(GDateMonth(month_ + 1), GDateYear(year_));
        for (int day = 1; day <= length; day++) {
            GtkWidget *cell = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
            gtk_widget_add_css_class(cell, "day");
            gtk_widget_set_size_request(cell, 84, 84);
            gtk_box_append(GTK_BOX(cell), label(std::to_string(day).c_str(), "dim-label"));
            for (const Route *r : by_day[day]) gtk_box_append(GTK_BOX(cell), route_button(*r));
            const int slot = offset + day - 1;
            gtk_grid_attach(GTK_GRID(days_), cell, slot % 7, slot / 7 + 1, 1, 1);
        }

        const std::string year_title = std::to_string(year_) + " total";
        gtk_label_set_text(GTK_LABEL(year_title_), year_title.c_str());
        gtk_label_set_text(GTK_LABEL(year_total_), year.text().c_str());

        clear_grid(months_);
        const char *headers[] = {"Month", "Routes", "Distance", "Moving time"};
        for (int i = 0; i < 4; i++)
            gtk_grid_attach(GTK_GRID(months_), label(headers[i], "dim-label", i ? 1 : 0), i, 0, 1,
                            1);
        for (int m = 0; m < 12; m++) {
            const Totals &t = per_month[m];
            GtkWidget *name = gtk_button_new_with_label(MONTHS[m]);
            gtk_widget_add_css_class(name, "flat");
            if (m == month_) gtk_widget_add_css_class(name, "current-month");
            gtk_label_set_xalign(GTK_LABEL(gtk_button_get_child(GTK_BUTTON(name))), 0);
            g_object_set_data(G_OBJECT(name), "month", GINT_TO_POINTER(m));
            // Deferred: rebuilding would destroy the button while it is handling the click.
            g_signal_connect(name, "clicked", G_CALLBACK(+[](GtkButton *button, gpointer self) {
                                 auto *view = static_cast<CalendarViewImpl *>(self);
                                 view->month_ = GPOINTER_TO_INT(
                                     g_object_get_data(G_OBJECT(button), "month"));
                                 g_idle_add_once(
                                     [](gpointer v) { static_cast<CalendarViewImpl *>(v)->rebuild(); },
                                     view);
                             }),
                             this);
            gtk_grid_attach(GTK_GRID(months_), name, 0, m + 1, 1, 1);
            const std::string cells[] = {std::to_string(t.count), number(t.distance / 1000, 1, "km"),
                                         duration(t.time)};
            for (int i = 0; i < 3; i++)
                gtk_grid_attach(GTK_GRID(months_),
                                label(cells[i].c_str(), t.count ? "numeric" : "dim-label", 1),
                                i + 1, m + 1, 1, 1);
        }
    }
};

}  // namespace

std::unique_ptr<CalendarView> CalendarView::create(RouteActions actions) {
    return std::make_unique<CalendarViewImpl>(std::move(actions));
}

}  // namespace tcal
