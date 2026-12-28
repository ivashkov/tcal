// The three tabs of the main window.
#pragma once

#include <gtk/gtk.h>

#include <functional>
#include <memory>
#include <vector>

#include "db.hpp"

namespace tcal {

inline GtkWidget *label(const char *text, const char *css_class = nullptr, float xalign = 0) {
    GtkWidget *w = gtk_label_new(text);
    gtk_label_set_xalign(GTK_LABEL(w), xalign);
    if (css_class) gtk_widget_add_css_class(w, css_class);
    return w;
}

// select: a route was highlighted. open: the user asked to see its details.
struct RouteActions {
    std::function<void(int64_t)> select, open;
};

class View {
public:
    virtual ~View() = default;
    virtual GtkWidget *widget() = 0;
};

class ListView : public View {
public:
    static std::unique_ptr<ListView> create(RouteActions actions);
    virtual void set_routes(const std::vector<Route> &routes) = 0;
};

class CalendarView : public View {
public:
    static std::unique_ptr<CalendarView> create(RouteActions actions);
    virtual void set_routes(const std::vector<Route> &routes) = 0;
};

class DetailView : public View {
public:
    static std::unique_ptr<DetailView> create();
    virtual void show_route(const Route *route) = 0;  // nullptr clears the view
};

}  // namespace tcal
