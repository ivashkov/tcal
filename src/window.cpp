#include "window.hpp"

#include <algorithm>
#include <functional>

#include "importer.hpp"

namespace tcal {
namespace {

const char *CSS =
    ".day { border: 1px solid alpha(currentColor, 0.15); border-radius: 6px; padding: 3px; }"
    ".route-day { padding: 2px; min-height: 0; font-size: 0.85em; }"
    ".current-month { font-weight: bold; }"
    ".map-cursor { background: #191919; border: 3px solid white; border-radius: 99px; }";

// Runs f on the UI thread.
void post(std::function<void()> f) {
    g_idle_add_once(
        [](gpointer data) {
            std::unique_ptr<std::function<void()>> fn(static_cast<std::function<void()> *>(data));
            (*fn)();
        },
        new std::function<void()>(std::move(f)));
}

}  // namespace

MainWindow::MainWindow(GtkApplication *app, const Options &options) : options_(options) {
    db_ = std::make_unique<Database>(options_.db_file);
    dir_ = options_.dir.empty() ? db_->setting("directory") : options_.dir;
    if (dir_.empty()) {
        g_autofree char *fallback =
            g_build_filename(g_get_home_dir(), "Desktop", "fits", nullptr);
        dir_ = fallback;
    }

    g_autoptr(GtkCssProvider) css = gtk_css_provider_new();
    gtk_css_provider_load_from_string(css, CSS);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(), GTK_STYLE_PROVIDER(css),
                                               GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

    window_ = GTK_WINDOW(gtk_application_window_new(app));
    gtk_window_set_title(window_, "tcal");
    gtk_window_set_icon_name(window_, "tcal");
    gtk_window_set_default_size(window_, 1150, 800);
    g_signal_connect(window_, "close-request", G_CALLBACK(+[](GtkWindow *, gpointer self) {
                         static_cast<MainWindow *>(self)->cancel_ = true;
                         return FALSE;  // let the window close
                     }),
                     this);

    const RouteActions actions{
        [this](int64_t id) {
            selected_ = id;
            show_selected();
        },
        [this](int64_t id) { open_route(id); }};
    list_ = ListView::create(actions);
    calendar_ = CalendarView::create(actions);
    detail_ = DetailView::create();

    stack_ = gtk_stack_new();
    gtk_stack_add_titled(GTK_STACK(stack_), list_->widget(), "routes", "Routes");
    gtk_stack_add_titled(GTK_STACK(stack_), calendar_->widget(), "calendar", "Calendar");
    gtk_stack_add_titled(GTK_STACK(stack_), detail_->widget(), "details", "Details");
    g_signal_connect(stack_, "notify::visible-child",
                     G_CALLBACK(+[](GtkStack *, GParamSpec *, gpointer self) {
                         static_cast<MainWindow *>(self)->show_selected();
                     }),
                     this);

    GtkWidget *header = gtk_header_bar_new();
    GtkWidget *switcher = gtk_stack_switcher_new();
    gtk_stack_switcher_set_stack(GTK_STACK_SWITCHER(switcher), GTK_STACK(stack_));
    gtk_header_bar_set_title_widget(GTK_HEADER_BAR(header), switcher);
    folder_button_ = gtk_button_new_from_icon_name("folder-open-symbolic");
    gtk_widget_set_tooltip_text(folder_button_, "Choose the folder with .fit files");
    g_signal_connect_swapped(folder_button_, "clicked", G_CALLBACK(+[](MainWindow *self) {
                                 self->choose_folder();
                             }),
                             this);
    refresh_button_ = gtk_button_new_from_icon_name("view-refresh-symbolic");
    gtk_widget_set_tooltip_text(refresh_button_, "Import new files");
    g_signal_connect_swapped(refresh_button_, "clicked",
                             G_CALLBACK(+[](MainWindow *self) { self->refresh(); }), this);
    spinner_ = gtk_spinner_new();
    gtk_header_bar_pack_start(GTK_HEADER_BAR(header), folder_button_);
    gtk_header_bar_pack_start(GTK_HEADER_BAR(header), refresh_button_);
    gtk_header_bar_pack_start(GTK_HEADER_BAR(header), spinner_);
    status_ = gtk_label_new("");
    gtk_label_set_ellipsize(GTK_LABEL(status_), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(status_), 40);
    gtk_header_bar_pack_end(GTK_HEADER_BAR(header), status_);
    gtk_window_set_titlebar(window_, header);
    gtk_window_set_child(window_, stack_);

    reload();
}

MainWindow::~MainWindow() {
    cancel_ = true;
    if (worker_.joinable()) worker_.join();
    // Drop callbacks the worker queued before this object goes away.
    while (g_main_context_iteration(nullptr, FALSE)) {}
}

void MainWindow::show_tab(const char *name) {
    gtk_stack_set_visible_child_name(GTK_STACK(stack_), name);
}

void MainWindow::open_route(int64_t id) {
    selected_ = id;
    show_tab("details");
    show_selected();
}

void MainWindow::show_selected() {
    // Parsing a file is only worth it while the details tab is visible.
    const char *tab = gtk_stack_get_visible_child_name(GTK_STACK(stack_));
    if (g_strcmp0(tab, "details") != 0) return;
    const auto it = std::find_if(routes_.begin(), routes_.end(),
                                 [this](const Route &r) { return r.id == selected_; });
    detail_->show_route(it == routes_.end() ? nullptr : &*it);
}

void MainWindow::reload() {
    try {
        routes_ = db_->routes();
    } catch (const std::exception &e) {
        set_status("Database error", e.what());
        return;
    }
    list_->set_routes(routes_);
    calendar_->set_routes(routes_);
    show_selected();
}

void MainWindow::set_status(const std::string &text, const std::string &details) {
    gtk_label_set_text(GTK_LABEL(status_), text.c_str());
    gtk_widget_set_tooltip_text(status_, details.empty() ? nullptr : details.c_str());
}

void MainWindow::set_importing(bool importing) {
    importing_ = importing;
    gtk_widget_set_sensitive(refresh_button_, !importing);
    gtk_widget_set_sensitive(folder_button_, !importing);
    gtk_spinner_set_spinning(GTK_SPINNER(spinner_), importing);
}

void MainWindow::refresh() {
    if (importing_) return;
    if (!g_file_test(dir_.c_str(), G_FILE_TEST_IS_DIR)) {
        set_status("Folder not found: " + dir_, dir_ + " does not exist. Choose a folder.");
        return;
    }
    set_importing(true);
    if (worker_.joinable()) worker_.join();
    worker_ = std::thread([this, dir = dir_, options = options_] {
        ImportResult result;
        std::string failure;
        try {
            Database db(options.db_file);
            ThumbnailRenderer renderer(options.cache_dir, options.offline);
            result = import_directory(
                db, dir, renderer,
                [this](int done, int total) {
                    post([this, done, total] {
                        if (cancel_) return;  // the window is closing
                        set_status("Importing " + std::to_string(done + 1) + " of " +
                                   std::to_string(total));
                    });
                },
                &cancel_);
        } catch (const std::exception &e) {
            failure = e.what();
        }
        post([this, result, failure, dir] {
            if (cancel_) return;
            set_importing(false);
            std::string details = dir;
            for (const std::string &error : result.errors) details += "\n" + error;
            if (failure.empty()) set_status(result.summary(), details);
            else set_status("Import failed", failure);
            reload();
        });
    });
}

void MainWindow::choose_folder() {
    GtkFileDialog *dialog = gtk_file_dialog_new();
    gtk_file_dialog_set_title(dialog, "Folder with .fit files");
    gtk_file_dialog_select_folder(
        dialog, window_, nullptr,
        [](GObject *source, GAsyncResult *res, gpointer self) {
            g_autoptr(GFile) folder =
                gtk_file_dialog_select_folder_finish(GTK_FILE_DIALOG(source), res, nullptr);
            if (!folder) return;
            g_autofree char *path = g_file_get_path(folder);
            if (!path) return;
            auto *window = static_cast<MainWindow *>(self);
            window->dir_ = path;
            try {
                window->db_->set_setting("directory", path);
            } catch (const std::exception &e) {
                g_warning("%s", e.what());
            }
            window->refresh();
        },
        this);
    g_object_unref(dialog);
}

}  // namespace tcal
