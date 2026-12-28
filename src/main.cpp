#include <cstdio>
#include <cstring>
#include <memory>

#include "window.hpp"

namespace {

struct State {
    tcal::Options options;
    std::unique_ptr<tcal::MainWindow> window;
};

const char *USAGE =
    "Usage: tcal [--dir FOLDER] [--db FILE] [--offline]\n"
    "  --dir FOLDER  folder with .fit files (default: the last chosen, or ~/Desktop/fits)\n"
    "  --db FILE     database (default: ~/.local/share/tcal/tcal.db)\n"
    "  --offline     do not download map tiles for route images\n";

}  // namespace

int main(int argc, char **argv) {
    State state;
    g_autofree char *data_dir = g_build_filename(g_get_user_data_dir(), "tcal", nullptr);
    g_autofree char *db = g_build_filename(data_dir, "tcal.db", nullptr);
    g_autofree char *cache = g_build_filename(g_get_user_cache_dir(), "tcal", "tiles", nullptr);
    state.options.db_file = db;
    state.options.cache_dir = cache;

    for (int i = 1; i < argc; i++) {
        if (!std::strcmp(argv[i], "--dir") && i + 1 < argc) {
            state.options.dir = argv[++i];
        } else if (!std::strcmp(argv[i], "--db") && i + 1 < argc) {
            state.options.db_file = argv[++i];
        } else if (!std::strcmp(argv[i], "--offline")) {
            state.options.offline = true;
        } else {
            const bool help = !std::strcmp(argv[i], "--help");
            std::fputs(USAGE, help ? stdout : stderr);
            return help ? 0 : 2;
        }
    }
    g_mkdir_with_parents(data_dir, 0700);

    g_autoptr(GtkApplication) app =
        gtk_application_new("io.github.tcal", G_APPLICATION_NON_UNIQUE);
    g_signal_connect(app, "activate", G_CALLBACK(+[](GtkApplication *a, gpointer data) {
                         auto *s = static_cast<State *>(data);
                         try {
                             s->window = std::make_unique<tcal::MainWindow>(a, s->options);
                         } catch (const std::exception &e) {
                             std::fprintf(stderr, "tcal: %s\n", e.what());
                             return;
                         }
                         gtk_window_present(s->window->window());
                         s->window->refresh();
                     }),
                     &state);
    const int status = g_application_run(G_APPLICATION(app), 0, nullptr);
    const bool started = state.window != nullptr;
    state.window.reset();
    return started ? status : 1;
}
