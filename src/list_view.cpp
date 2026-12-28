#include <string>

#include "format.hpp"
#include "thumbnail.hpp"
#include "ui.hpp"

namespace tcal {
namespace {

const Route &route_of(gpointer item) {
    return *static_cast<Route *>(g_object_get_data(G_OBJECT(item), "route"));
}

GObject *wrap(const Route &route) {
    auto *object = static_cast<GObject *>(g_object_new(G_TYPE_OBJECT, nullptr));
    g_object_set_data_full(object, "route", new Route(route),
                           [](gpointer p) { delete static_cast<Route *>(p); });
    return object;
}

struct Column {
    const char *title;
    std::string (*text)(const Route &);
    double (*key)(const Route &);  // sort key
};

const Column COLUMNS[] = {
    {"Date", [](const Route &r) { return date_time(r.summary.start_time); },
     [](const Route &r) { return double(r.summary.start_time); }},
    {"Sport", [](const Route &r) { return sport_name(r.summary.sport); },
     [](const Route &r) { return double(r.summary.sport); }},
    {"Distance", [](const Route &r) { return number(r.summary.distance / 1000, 2, "km"); },
     [](const Route &r) { return r.summary.distance; }},
    {"Moving time", [](const Route &r) { return duration(r.summary.moving_time); },
     [](const Route &r) { return r.summary.moving_time; }},
    {"Elapsed", [](const Route &r) { return duration(r.summary.elapsed_time); },
     [](const Route &r) { return r.summary.elapsed_time; }},
    {"Speed avg / max\nkm/h",
     [](const Route &r) {
         return number(r.summary.avg_speed * 3.6, 1) + " / " + number(r.summary.max_speed * 3.6, 1);
     },
     [](const Route &r) { return r.summary.avg_speed; }},
    {"Heart rate avg / max\nbpm",
     [](const Route &r) {
         return number(r.summary.avg_hr, 0) + " / " + number(r.summary.max_hr, 0);
     },
     [](const Route &r) { return r.summary.avg_hr; }},
    {"Cadence avg / max\nrpm, spm on foot",
     [](const Route &r) {
         const double f = cadence_factor(r.summary.sport);
         return number(r.summary.avg_cadence * f, 0) + " / " +
                number(r.summary.max_cadence * f, 0);
     },
     [](const Route &r) { return r.summary.avg_cadence * cadence_factor(r.summary.sport); }},
};

int compare(gconstpointer a, gconstpointer b, gpointer data) {
    const auto *column = static_cast<const Column *>(data);
    double x = column->key(route_of(const_cast<gpointer>(a)));
    double y = column->key(route_of(const_cast<gpointer>(b)));
    if (!has(x)) x = -1;
    if (!has(y)) y = -1;
    return x < y ? GTK_ORDERING_SMALLER : x > y ? GTK_ORDERING_LARGER : GTK_ORDERING_EQUAL;
}

class ListViewImpl : public ListView {
public:
    explicit ListViewImpl(RouteActions actions) : actions_(std::move(actions)) {
        store_ = g_list_store_new(G_TYPE_OBJECT);
        view_ = GTK_COLUMN_VIEW(gtk_column_view_new(nullptr));
        add_map_column();
        for (const Column &c : COLUMNS) add_column(c);

        auto *sorted = gtk_sort_list_model_new(
            G_LIST_MODEL(g_object_ref(store_)),
            GTK_SORTER(g_object_ref(gtk_column_view_get_sorter(view_))));
        selection_ = gtk_single_selection_new(G_LIST_MODEL(sorted));
        gtk_column_view_set_model(view_, GTK_SELECTION_MODEL(selection_));
        g_object_unref(selection_);

        g_signal_connect(selection_, "notify::selected-item",
                         G_CALLBACK(+[](GtkSingleSelection *s, GParamSpec *, gpointer self) {
                             auto *view = static_cast<ListViewImpl *>(self);
                             gpointer item = gtk_single_selection_get_selected_item(s);
                             if (item && !view->loading_) view->actions_.select(route_of(item).id);
                         }),
                         this);
        g_signal_connect(view_, "activate",
                         G_CALLBACK(+[](GtkColumnView *v, guint position, gpointer self) {
                             auto *view = static_cast<ListViewImpl *>(self);
                             GListModel *model = G_LIST_MODEL(gtk_column_view_get_model(v));
                             g_autoptr(GObject) item =
                                 G_OBJECT(g_list_model_get_item(model, position));
                             if (item) view->actions_.open(route_of(item).id);
                         }),
                         this);

        GtkWidget *scroll = gtk_scrolled_window_new();
        gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), GTK_WIDGET(view_));
        gtk_widget_set_vexpand(scroll, TRUE);

        empty_ = label("No routes yet. Choose a folder with .fit files.", "dim-label", 0.5);
        gtk_widget_set_vexpand(empty_, TRUE);

        box_ = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_box_append(GTK_BOX(box_), scroll);
        gtk_box_append(GTK_BOX(box_), empty_);
        GtkWidget *credit =
            label("Map images © OpenStreetMap contributors · double-click a route for details",
                  "dim-label", 1);
        gtk_widget_set_margin_end(credit, 8);
        gtk_box_append(GTK_BOX(box_), credit);
        scroll_ = scroll;
    }

    GtkWidget *widget() override { return box_; }

    void set_routes(const std::vector<Route> &routes) override {
        gpointer selected = gtk_single_selection_get_selected_item(selection_);
        const int64_t keep = selected ? route_of(selected).id : 0;
        loading_ = true;
        g_list_store_remove_all(store_);
        for (const Route &r : routes) {
            g_autoptr(GObject) object = wrap(r);
            g_list_store_append(store_, object);
        }
        GListModel *model = G_LIST_MODEL(selection_);
        for (guint i = 0; i < g_list_model_get_n_items(model); i++) {
            g_autoptr(GObject) item = G_OBJECT(g_list_model_get_item(model, i));
            if (route_of(item).id == keep) gtk_single_selection_set_selected(selection_, i);
        }
        loading_ = false;
        gtk_widget_set_visible(scroll_, !routes.empty());
        gtk_widget_set_visible(empty_, routes.empty());
        gpointer now = gtk_single_selection_get_selected_item(selection_);
        actions_.select(now ? route_of(now).id : 0);
    }

private:
    RouteActions actions_;
    GListStore *store_;
    GtkColumnView *view_;
    GtkSingleSelection *selection_;
    GtkWidget *box_, *scroll_, *empty_;
    bool loading_ = false;

    void append(const char *title, GtkListItemFactory *factory, GtkSorter *sorter, bool expand) {
        GtkColumnViewColumn *column = gtk_column_view_column_new(title, factory);
        gtk_column_view_column_set_expand(column, expand);
        gtk_column_view_column_set_resizable(column, TRUE);
        if (sorter) {
            gtk_column_view_column_set_sorter(column, sorter);
            g_object_unref(sorter);
        }
        gtk_column_view_append_column(view_, column);
        g_object_unref(column);
    }

    void add_map_column() {
        GtkListItemFactory *factory = gtk_signal_list_item_factory_new();
        g_signal_connect(factory, "setup",
                         G_CALLBACK(+[](GtkListItemFactory *, GtkListItem *item, gpointer) {
                             GtkWidget *image = gtk_image_new();
                             gtk_image_set_pixel_size(GTK_IMAGE(image), THUMBNAIL_SIZE);
                             gtk_list_item_set_child(item, image);
                         }),
                         nullptr);
        g_signal_connect(
            factory, "bind", G_CALLBACK(+[](GtkListItemFactory *, GtkListItem *item, gpointer) {
                GtkImage *image = GTK_IMAGE(gtk_list_item_get_child(item));
                const Route &r = route_of(gtk_list_item_get_item(item));
                if (r.thumbnail.empty()) {
                    gtk_image_set_from_icon_name(image, "find-location-symbolic");
                    return;
                }
                g_autoptr(GBytes) bytes = g_bytes_new(r.thumbnail.data(), r.thumbnail.size());
                g_autoptr(GdkTexture) texture = gdk_texture_new_from_bytes(bytes, nullptr);
                gtk_image_set_from_paintable(image, GDK_PAINTABLE(texture));
            }),
            nullptr);
        append("Route", factory, nullptr, false);
    }

    void add_column(const Column &column) {
        GtkListItemFactory *factory = gtk_signal_list_item_factory_new();
        g_signal_connect(factory, "setup",
                         G_CALLBACK(+[](GtkListItemFactory *, GtkListItem *item, gpointer) {
                             gtk_list_item_set_child(item, label("", "numeric"));
                         }),
                         nullptr);
        g_signal_connect(factory, "bind",
                         G_CALLBACK(+[](GtkListItemFactory *, GtkListItem *item, gpointer data) {
                             const auto *c = static_cast<const Column *>(data);
                             const std::string text = c->text(route_of(gtk_list_item_get_item(item)));
                             gtk_label_set_text(GTK_LABEL(gtk_list_item_get_child(item)),
                                                text.c_str());
                         }),
                         const_cast<Column *>(&column));
        GtkSorter *sorter = GTK_SORTER(
            gtk_custom_sorter_new(compare, const_cast<Column *>(&column), nullptr));
        append(column.title, factory, sorter, true);
    }
};

}  // namespace

std::unique_ptr<ListView> ListView::create(RouteActions actions) {
    return std::make_unique<ListViewImpl>(std::move(actions));
}

}  // namespace tcal
