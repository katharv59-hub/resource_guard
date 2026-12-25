/* ResourceGuard GTK4 Application Controller — implementation.
 * Manages GtkApplication lifecycle, CSS initialization, and main window presentation. */

#include "app.h"
#include "window.h"
#include "style.h"
#include "concurrency_view.h"

static void on_startup(GApplication *app, gpointer user_data) {
    (void)app;
    (void)user_data;
    gui_style_init();
}

static void on_activate(GApplication *app, gpointer user_data) {
    (void)user_data;
    GtkApplication *gtk_app = GTK_APPLICATION(app);
    GtkWidget *win = gui_window_new(gtk_app);
    if (g_object_get_data(G_OBJECT(app), "demo-1d-spectrum")) {
        GuiModel *model = gui_window_get_model(win);
        if (model) {
            gui_model_init_draft_from_current(model);
            gui_model_set_draft_dimensions(model, 2, 1);
            gui_model_set_draft_total(model, 0, 10);
            gui_model_set_draft_alloc(model, 0, 0, 0);
            gui_model_set_draft_max(model, 0, 0, 9);
            gui_model_set_draft_alloc(model, 1, 0, 2);
            gui_model_set_draft_max(model, 1, 0, 3);
            gui_model_auto_calculate_draft_available(model);
            if (gui_model_commit_draft(model)) {
                int req[BANKER_MAX_RES] = {8};
                gui_model_submit_request(model, 0, req, NULL);
                gui_window_switch_to_page(win, "whynot");
            }
        }
    } else if (g_object_get_data(G_OBJECT(app), "demo-2d")) {
        GuiModel *model = gui_window_get_model(win);
        if (model) {
            gui_model_init_draft_from_current(model);
            gui_model_set_draft_dimensions(model, 3, 2);
            gui_model_set_draft_total(model, 0, 3);
            gui_model_set_draft_total(model, 1, 3);
            gui_model_set_draft_alloc(model, 0, 0, 0); gui_model_set_draft_max(model, 0, 0, 2);
            gui_model_set_draft_alloc(model, 0, 1, 0); gui_model_set_draft_max(model, 0, 1, 2);
            gui_model_set_draft_alloc(model, 1, 0, 2); gui_model_set_draft_max(model, 1, 0, 2);
            gui_model_set_draft_alloc(model, 1, 1, 0); gui_model_set_draft_max(model, 1, 1, 1);
            gui_model_set_draft_alloc(model, 2, 0, 0); gui_model_set_draft_max(model, 2, 0, 1);
            gui_model_set_draft_alloc(model, 2, 1, 2); gui_model_set_draft_max(model, 2, 1, 2);
            gui_model_auto_calculate_draft_available(model);
            if (gui_model_commit_draft(model)) {
                int req[BANKER_MAX_RES] = {1, 1};
                gui_model_submit_request(model, 0, req, NULL);
                gui_window_switch_to_page(win, "whynot");
            }
        }
    } else if (g_object_get_data(G_OBJECT(app), "demo-slice")) {
        GuiModel *model = gui_window_get_model(win);
        if (model) {
            int req[BANKER_MAX_RES] = {3, 3, 0};
            gui_model_submit_request(model, 4, req, NULL);
            gui_window_switch_to_page(win, "whynot");
        }
    } else if (g_object_get_data(G_OBJECT(app), "demo-history")) {
        GuiModel *model = gui_window_get_model(win);
        if (model) {
            gui_model_init_draft_from_current(model);
            gui_model_set_draft_total(model, 0, model->current_state.total[0] + 1);
            gui_model_auto_calculate_draft_available(model);
            gui_model_commit_draft(model);
            gui_model_reset_to_original(model);

            int req_unsafe[BANKER_MAX_RES] = {3, 3, 0};
            int req_grant[BANKER_MAX_RES]  = {1, 0, 2};
            int req_wait[BANKER_MAX_RES]   = {3, 3, 0};
            int req_need[BANKER_MAX_RES]   = {1, 3, 0};
            gui_model_submit_request(model, 4, req_unsafe, NULL);
            gui_model_submit_request(model, 1, req_grant, NULL);
            gui_model_submit_request(model, 4, req_wait, NULL);
            gui_model_submit_request(model, 1, req_need, NULL);
            gui_window_switch_to_page(win, "history");
        }
    } else if (g_object_get_data(G_OBJECT(app), "demo-concurrency")) {
        gui_window_switch_to_page(win, "concurrency");
        GtkWidget *stack = gui_window_get_stack(win);
        GtkWidget *conc_page = stack ? gtk_stack_get_child_by_name(GTK_STACK(stack), "concurrency") : NULL;
        ConcurrencyWidgets *cw = gui_concurrency_view_get_widgets(conc_page);
        if (cw) {
            gtk_drop_down_set_selected(GTK_DROP_DOWN(cw->dropdown_mode), 1);
            gtk_check_button_set_active(GTK_CHECK_BUTTON(cw->check_toctou_pair), TRUE);
            g_signal_emit_by_name(cw->btn_run, "clicked");
        }
    } else if (g_object_get_data(G_OBJECT(app), "demo-concurrency-8res")) {
        GuiModel *model = gui_window_get_model(win);
        if (model) {
            gui_model_init_draft_from_current(model);
            gui_model_set_draft_dimensions(model, 2, BANKER_MAX_RES);
            for (int r = 0; r < BANKER_MAX_RES; r++) {
                gui_model_set_draft_total(model, r, 4);
                gui_model_set_draft_alloc(model, 0, r, 0);
                gui_model_set_draft_max(model, 0, r, 3);
                gui_model_set_draft_alloc(model, 1, r, 0);
                gui_model_set_draft_max(model, 1, r, 3);
            }
            gui_model_auto_calculate_draft_available(model);
            gui_model_commit_draft(model);
        }
        gui_window_switch_to_page(win, "concurrency");
        GtkWidget *stack = gui_window_get_stack(win);
        GtkWidget *conc_page = stack ? gtk_stack_get_child_by_name(GTK_STACK(stack), "concurrency") : NULL;
        ConcurrencyWidgets *cw = gui_concurrency_view_get_widgets(conc_page);
        if (cw) {
            gtk_drop_down_set_selected(GTK_DROP_DOWN(cw->dropdown_mode), 1);
            gtk_check_button_set_active(GTK_CHECK_BUTTON(cw->check_toctou_pair), TRUE);
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(cw->spin_pid_a), 0.0);
            gtk_spin_button_set_value(GTK_SPIN_BUTTON(cw->spin_pid_b), 1.0);
            for (int r = 0; r < BANKER_MAX_RES; r++) {
                if (cw->spin_req_a[r]) gtk_spin_button_set_value(GTK_SPIN_BUTTON(cw->spin_req_a[r]), 3.0);
                if (cw->spin_req_b[r]) gtk_spin_button_set_value(GTK_SPIN_BUTTON(cw->spin_req_b[r]), 3.0);
            }
            g_signal_emit_by_name(cw->btn_run, "clicked");
        }
    }
    gtk_window_present(GTK_WINDOW(win));
}

GtkApplication *gui_app_new(void) {
    GtkApplication *app = gtk_application_new(
        "io.github.katharv59.resourceguard",
        G_APPLICATION_DEFAULT_FLAGS
    );

    g_signal_connect(app, "startup",  G_CALLBACK(on_startup),  NULL);
    g_signal_connect(app, "activate", G_CALLBACK(on_activate), NULL);

    return app;
}
