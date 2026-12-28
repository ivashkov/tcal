// The main window: tabs, folder selection and background import.
#pragma once

#include <gtk/gtk.h>

#include <atomic>
#include <memory>
#include <string>
#include <thread>

#include "ui.hpp"

namespace tcal {

struct Options {
    std::string db_file;
    std::string dir;        // overrides the saved folder when not empty
    std::string cache_dir;  // map tiles for thumbnails
    bool offline = false;   // no tile downloads for thumbnails
};

class MainWindow {
public:
    MainWindow(GtkApplication *app, const Options &options);
    ~MainWindow();  // stops a running import
    MainWindow(const MainWindow &) = delete;
    MainWindow &operator=(const MainWindow &) = delete;

    GtkWindow *window() { return window_; }
    void refresh();  // imports in the background
    bool importing() const { return importing_; }
    void show_tab(const char *name);  // "routes", "calendar" or "details"
    void open_route(int64_t id);

private:
    Options options_;
    std::unique_ptr<Database> db_;
    std::unique_ptr<ListView> list_;
    std::unique_ptr<CalendarView> calendar_;
    std::unique_ptr<DetailView> detail_;
    std::vector<Route> routes_;
    std::string dir_;
    int64_t selected_ = 0;

    GtkWindow *window_;
    GtkWidget *stack_, *status_, *spinner_, *refresh_button_, *folder_button_;
    std::thread worker_;
    std::atomic<bool> cancel_{false};
    bool importing_ = false;

    void reload();
    void show_selected();
    void choose_folder();
    void set_importing(bool importing);
    void set_status(const std::string &text, const std::string &details = "");
};

}  // namespace tcal
