/* ResourceGuard GTK4 Desktop Application — main entry point.
 * Dispatches to standard GtkApplication lifecycle or headless smoke test. */

#include "app.h"
#include "smoke.h"
#include <string.h>

int main(int argc, char *argv[]) {
    bool demo_1d_spectrum = false;
    bool demo_2d = false;
    bool demo_slice = false;
    bool demo_history = false;
    bool demo_concurrency = false;
    bool demo_concurrency_8res = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--smoke-test") == 0) {
            return gui_smoke_test_main(argc, argv);
        }
        if (strcmp(argv[i], "--benchmark") == 0) {
            return gui_benchmark_main(argc, argv);
        }
        if (strcmp(argv[i], "--bench-history") == 0) {
            return gui_history_benchmark_main(argc, argv);
        }
        if (strcmp(argv[i], "--demo-1d-spectrum") == 0) {
            demo_1d_spectrum = true;
        } else if (strcmp(argv[i], "--demo-2d") == 0) {
            demo_2d = true;
        } else if (strcmp(argv[i], "--demo-slice") == 0) {
            demo_slice = true;
        } else if (strcmp(argv[i], "--demo-history") == 0) {
            demo_history = true;
        } else if (strcmp(argv[i], "--demo-concurrency") == 0) {
            demo_concurrency = true;
        } else if (strcmp(argv[i], "--demo-concurrency-8res") == 0) {
            demo_concurrency_8res = true;
        }
    }

    GtkApplication *app = gui_app_new();
    if (demo_1d_spectrum) {
        g_object_set_data(G_OBJECT(app), "demo-1d-spectrum", GINT_TO_POINTER(1));
    } else if (demo_2d) {
        g_object_set_data(G_OBJECT(app), "demo-2d", GINT_TO_POINTER(1));
    } else if (demo_slice) {
        g_object_set_data(G_OBJECT(app), "demo-slice", GINT_TO_POINTER(1));
    } else if (demo_history) {
        g_object_set_data(G_OBJECT(app), "demo-history", GINT_TO_POINTER(1));
    } else if (demo_concurrency) {
        g_object_set_data(G_OBJECT(app), "demo-concurrency", GINT_TO_POINTER(1));
    } else if (demo_concurrency_8res) {
        g_object_set_data(G_OBJECT(app), "demo-concurrency-8res", GINT_TO_POINTER(1));
    }
    bool has_demo_flag = demo_1d_spectrum || demo_2d || demo_slice || demo_history || demo_concurrency || demo_concurrency_8res;
    int status = g_application_run(G_APPLICATION(app), has_demo_flag ? 1 : argc, argv);
    g_object_unref(app);
    return status;
}
