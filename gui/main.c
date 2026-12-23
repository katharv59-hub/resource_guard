/* ResourceGuard GTK4 Desktop Application — main entry point.
 * Dispatches to standard GtkApplication lifecycle or headless smoke test. */

#include "app.h"
#include "smoke.h"
#include <string.h>

int main(int argc, char *argv[]) {
    bool demo_1d_spectrum = false;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--smoke-test") == 0) {
            return gui_smoke_test_main(argc, argv);
        }
        if (strcmp(argv[i], "--demo-1d-spectrum") == 0) {
            demo_1d_spectrum = true;
        }
    }

    GtkApplication *app = gui_app_new();
    if (demo_1d_spectrum) {
        g_object_set_data(G_OBJECT(app), "demo-1d-spectrum", GINT_TO_POINTER(1));
    }
    int status = g_application_run(G_APPLICATION(app), demo_1d_spectrum ? 1 : argc, argv);
    g_object_unref(app);
    return status;
}
