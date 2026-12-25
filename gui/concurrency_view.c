/* ResourceGuard GTK4 Concurrency Lab Page — implementation.
 * Executes ThreadSim runs via lab_runner inside a single GTask, holds the
 * GApplication until completion, never accesses GuiModel/widgets off-thread,
 * and safely handles mid-run window close or stack removal. */

#include "concurrency_view.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static gint g_active_lab_tasks = 0;

int gui_concurrency_active_task_count(void) {
    return (int)g_atomic_int_get(&g_active_lab_tasks);
}

/* ------------------------------------------------------------------ */
/*  Thread-Safe Lifetime Token & GTask Data                            */
/* ------------------------------------------------------------------ */

static ConcurrencyViewToken *view_token_new(ConcurrencyWidgets *w) {
    ConcurrencyViewToken *tok = g_new0(ConcurrencyViewToken, 1);
    tok->ref_count = 1;
    tok->widgets = w;
    return tok;
}

static ConcurrencyViewToken *view_token_ref(ConcurrencyViewToken *tok) {
    if (tok) {
        g_atomic_int_inc(&tok->ref_count);
    }
    return tok;
}

static void view_token_unref(ConcurrencyViewToken *tok) {
    if (tok && g_atomic_int_dec_and_test(&tok->ref_count)) {
        g_free(tok);
    }
}

typedef struct {
    LabRunRequest req;
    LabRunResult  res;
    GApplication *app;
    uint64_t      state_version;
    bool          held;
} LabTaskData;

static void lab_task_data_free(gpointer data) {
    LabTaskData *td = (LabTaskData *)data;
    if (!td) return;
    if (td->held && td->app) {
        g_application_release(td->app);
        td->held = false;
    }
    if (td->app) {
        g_object_unref(td->app);
        td->app = NULL;
    }
    lab_run_result_clear(&td->res);
    g_free(td);
}

/* ------------------------------------------------------------------ */
/*  GObject List Item Wrapper for GtkListView                          */
/* ------------------------------------------------------------------ */

typedef struct {
    GObject parent_instance;
    ThreadSimEvent ev;
} ConcEventItem;

typedef struct {
    GObjectClass parent_class;
} ConcEventItemClass;

GType conc_event_item_get_type(void);
G_DEFINE_TYPE(ConcEventItem, conc_event_item, G_TYPE_OBJECT)

static void conc_event_item_class_init(ConcEventItemClass *klass) {
    (void)klass;
}

static void conc_event_item_init(ConcEventItem *self) {
    memset(&self->ev, 0, sizeof(self->ev));
}

static ConcEventItem *conc_event_item_new(const ThreadSimEvent *ev) {
    ConcEventItem *item = g_object_new(conc_event_item_get_type(), NULL);
    if (ev) {
        item->ev = *ev;
    }
    return item;
}

typedef struct {
    GtkWidget *badge_id;
    GtkWidget *badge_time;
    GtkWidget *badge_pid;
    GtkWidget *badge_type;
    GtkWidget *label_detail;
} ConcRowWidgets;

/* ------------------------------------------------------------------ */
/*  Formatting & UI Helpers                                            */
/* ------------------------------------------------------------------ */

static void format_vec(const int *vec, int m, char *out, size_t out_len) {
    if (!out || out_len == 0) return;
    if (!vec || m <= 0) {
        snprintf(out, out_len, "[]");
        return;
    }
    size_t pos = 0;
    pos += (size_t)snprintf(out + pos, out_len - pos, "[");
    for (int j = 0; j < m && pos + 10 < out_len; j++) {
        pos += (size_t)snprintf(out + pos, out_len - pos, "%s%d",
                                (j > 0) ? ", " : "", vec[j]);
    }
    snprintf(out + pos, out_len - pos, "]");
}

static const char *badge_css_for_event(ThreadSimEventType t) {
    switch (t) {
        case TSIM_VIOLATION_INVALID:
        case TSIM_VIOLATION_UNSAFE:
            return "badge-rose";
        case TSIM_TOCTOU_SPLIT:
        case TSIM_TOCTOU_BLIND_COMMIT:
        case TSIM_DENIED_UNSAFE:
        case TSIM_DENIED_WAIT:
            return "badge-amber";
        case TSIM_GRANTED:
        case TSIM_RELEASE:
            return "badge-emerald";
        default:
            return "badge-muted";
    }
}

static GtkWidget *make_wrapped_label(const char *text, const char *css_class) {
    GtkWidget *lbl = gtk_label_new(text ? text : "");
    gtk_label_set_xalign(GTK_LABEL(lbl), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(lbl), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(lbl), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_width_chars(GTK_LABEL(lbl), 10);
    if (css_class) {
        gtk_widget_add_css_class(lbl, css_class);
    }
    return lbl;
}

static GtkWidget *make_badge(const char *text, const char *css_class) {
    GtkWidget *lbl = gtk_label_new(text ? text : "");
    gtk_widget_add_css_class(lbl, "badge");
    if (css_class) {
        gtk_widget_add_css_class(lbl, css_class);
    }
    return lbl;
}

static GtkWidget *make_metric_tile(const char *title, GtkWidget **out_value_label) {
    GtkWidget *tile = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_add_css_class(tile, "card");
    gtk_widget_add_css_class(tile, "metric-tile");

    GtkWidget *lbl_t = make_wrapped_label(title, "card-subtitle");
    GtkWidget *lbl_v = make_wrapped_label("0", "card-title");
    gtk_box_append(GTK_BOX(tile), lbl_t);
    gtk_box_append(GTK_BOX(tile), lbl_v);
    if (out_value_label) *out_value_label = lbl_v;
    return tile;
}

/* ------------------------------------------------------------------ */
/*  GtkSignalListItemFactory Callbacks                                 */
/* ------------------------------------------------------------------ */

static void on_factory_setup(GtkSignalListItemFactory *factory,
                             GtkListItem *list_item,
                             gpointer user_data) {
    (void)factory;
    ConcurrencyWidgets *w = (ConcurrencyWidgets *)user_data;

    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_add_css_class(row, "card");

    GtkWidget *top_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);

    ConcRowWidgets *rw = g_new0(ConcRowWidgets, 1);
    rw->badge_id     = make_badge("", "badge-muted");
    rw->badge_time   = make_badge("", "badge-muted");
    rw->badge_pid    = make_badge("", "badge-teal");
    rw->badge_type   = make_badge("", "badge-muted");
    rw->label_detail = make_wrapped_label("", "card-body");

    gtk_box_append(GTK_BOX(top_bar), rw->badge_id);
    gtk_box_append(GTK_BOX(top_bar), rw->badge_time);
    gtk_box_append(GTK_BOX(top_bar), rw->badge_pid);
    gtk_box_append(GTK_BOX(top_bar), rw->badge_type);

    gtk_box_append(GTK_BOX(row), top_bar);
    gtk_box_append(GTK_BOX(row), rw->label_detail);

    g_object_set_data_full(G_OBJECT(row), "conc_row_widgets", rw, g_free);
    gtk_list_item_set_child(list_item, row);

    if (w) w->setup_row_count++;
}

static void on_factory_bind(GtkSignalListItemFactory *factory,
                            GtkListItem *list_item,
                            gpointer user_data) {
    (void)factory;
    ConcurrencyWidgets *w = (ConcurrencyWidgets *)user_data;
    ConcEventItem *item = (ConcEventItem *)gtk_list_item_get_item(list_item);
    GtkWidget *row = gtk_list_item_get_child(list_item);
    if (!item || !row) return;

    ConcRowWidgets *rw = (ConcRowWidgets *)g_object_get_data(G_OBJECT(row), "conc_row_widgets");
    if (!rw) return;

    const ThreadSimEvent *ev = &item->ev;
    char buf[64];

    snprintf(buf, sizeof(buf), "#%lu", (unsigned long)ev->event_id);
    gtk_label_set_text(GTK_LABEL(rw->badge_id), buf);

    snprintf(buf, sizeof(buf), "%.3f ms", (double)ev->timestamp_us / 1000.0);
    gtk_label_set_text(GTK_LABEL(rw->badge_time), buf);

    snprintf(buf, sizeof(buf), "P%d", ev->process_id);
    gtk_label_set_text(GTK_LABEL(rw->badge_pid), buf);

    gtk_label_set_text(GTK_LABEL(rw->badge_type), tsim_event_type_str(ev->type));

    gtk_widget_remove_css_class(rw->badge_type, "badge-emerald");
    gtk_widget_remove_css_class(rw->badge_type, "badge-rose");
    gtk_widget_remove_css_class(rw->badge_type, "badge-amber");
    gtk_widget_remove_css_class(rw->badge_type, "badge-muted");
    gtk_widget_add_css_class(rw->badge_type, badge_css_for_event(ev->type));

    char vec_buf[96], avail_buf[96], detail_buf[256];
    format_vec(ev->vector, ev->m, vec_buf, sizeof(vec_buf));
    format_vec(ev->available, ev->m, avail_buf, sizeof(avail_buf));

    if (ev->type == TSIM_THREAD_START || ev->type == TSIM_THREAD_END) {
        snprintf(detail_buf, sizeof(detail_buf), "Worker P%d %s",
                 ev->process_id,
                 (ev->type == TSIM_THREAD_START) ? "started execution" : "finished execution");
    } else {
        snprintf(detail_buf, sizeof(detail_buf), "Vector %s | Available %s",
                 vec_buf, avail_buf);
    }
    gtk_label_set_text(GTK_LABEL(rw->label_detail), detail_buf);

    if (w) w->bound_row_count++;
}

static void on_factory_unbind(GtkSignalListItemFactory *factory,
                              GtkListItem *list_item,
                              gpointer user_data) {
    (void)factory;
    (void)list_item;
    ConcurrencyWidgets *w = (ConcurrencyWidgets *)user_data;
    if (w && w->bound_row_count > 0) w->bound_row_count--;
}

static void on_factory_teardown(GtkSignalListItemFactory *factory,
                                GtkListItem *list_item,
                                gpointer user_data) {
    (void)factory;
    (void)list_item;
    ConcurrencyWidgets *w = (ConcurrencyWidgets *)user_data;
    if (w && w->setup_row_count > 0) w->setup_row_count--;
}

/* ------------------------------------------------------------------ */
/*  UI Synchronization & Validation                                    */
/* ------------------------------------------------------------------ */

static void clear_flow_box(GtkWidget *flow) {
    GtkWidget *child = gtk_widget_get_first_child(flow);
    while (child) {
        GtkWidget *next = gtk_widget_get_next_sibling(child);
        gtk_flow_box_remove(GTK_FLOW_BOX(flow), child);
        child = next;
    }
}

static void rebuild_pair_spin_grids(ConcurrencyWidgets *w) {
    if (!w || !w->model) return;
    int n = w->model->is_loaded ? w->model->current_state.n : 5;
    int m = w->model->is_loaded ? w->model->current_state.m : 3;
    if (n == w->configured_procs && m == w->configured_res) return;

    w->updating_ui = true;

    gtk_spin_button_set_range(GTK_SPIN_BUTTON(w->spin_procs), 1.0, (double)n);
    if ((int)gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->spin_procs)) > n) {
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(w->spin_procs), (double)n);
    }

    int max_pid = (n > 1) ? (n - 1) : 0;
    gtk_spin_button_set_range(GTK_SPIN_BUTTON(w->spin_pid_a), 0.0, (double)max_pid);
    gtk_spin_button_set_range(GTK_SPIN_BUTTON(w->spin_pid_b), 0.0, (double)max_pid);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(w->spin_pid_a), (n > 1) ? 1.0 : 0.0);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(w->spin_pid_b), (n > 4) ? 4.0 : (double)max_pid);

    clear_flow_box(w->flow_req_a);
    clear_flow_box(w->flow_req_b);
    for (int j = 0; j < BANKER_MAX_RES; j++) {
        w->spin_req_a[j] = NULL;
        w->spin_req_b[j] = NULL;
    }

    for (int j = 0; j < m; j++) {
        char lbl_buf[16];
        snprintf(lbl_buf, sizeof(lbl_buf), "R%d:", j);

        GtkWidget *box_a = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        gtk_box_append(GTK_BOX(box_a), gtk_label_new(lbl_buf));
        w->spin_req_a[j] = gtk_spin_button_new_with_range(0.0, (double)BANKER_MAX_VALUE, 1.0);
        int def_a = (n == 5 && m == 3 && j == 0) ? 1 : ((n == 5 && m == 3 && j == 1) ? 2 : 0);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(w->spin_req_a[j]), (double)def_a);
        gtk_box_append(GTK_BOX(box_a), w->spin_req_a[j]);
        gtk_flow_box_insert(GTK_FLOW_BOX(w->flow_req_a), box_a, -1);

        GtkWidget *box_b = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        gtk_box_append(GTK_BOX(box_b), gtk_label_new(lbl_buf));
        w->spin_req_b[j] = gtk_spin_button_new_with_range(0.0, (double)BANKER_MAX_VALUE, 1.0);
        int def_b = (n == 5 && m == 3 && j == 0) ? 3 : ((n == 5 && m == 3 && j == 1) ? 2 : 0);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(w->spin_req_b[j]), (double)def_b);
        gtk_box_append(GTK_BOX(box_b), w->spin_req_b[j]);
        gtk_flow_box_insert(GTK_FLOW_BOX(w->flow_req_b), box_b, -1);
    }

    w->configured_procs = n;
    w->configured_res   = m;
    w->updating_ui      = false;
}

static void concurrency_update_controls(ConcurrencyWidgets *w) {
    if (!w) return;

    bool loaded    = (w->model && w->model->is_loaded);
    bool has_draft = loaded ? gui_model_has_uncommitted_draft(w->model) : false;
    bool safe      = loaded ? gui_model_is_safe(w->model, NULL, NULL, NULL) : false;

    bool can_run = (!w->is_running) && loaded && !has_draft && safe;
    gtk_widget_set_sensitive(w->btn_run, can_run ? TRUE : FALSE);

    guint mode_sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(w->dropdown_mode));
    bool toctou_mode = (mode_sel == 1);
    gtk_widget_set_sensitive(w->spin_gap_us, toctou_mode && !w->is_running);
    gtk_widget_set_sensitive(w->check_toctou_pair, toctou_mode && !w->is_running);

    bool pair_active = toctou_mode &&
        gtk_check_button_get_active(GTK_CHECK_BUTTON(w->check_toctou_pair));
    gtk_widget_set_visible(w->box_pair_section, pair_active);

    gtk_label_set_text(GTK_LABEL(w->badge_mode),
                       toctou_mode ? "Mode: Split TOCTOU" : "Mode: Safe Mutex");

    if (w->is_running) {
        gtk_widget_remove_css_class(w->badge_status, "badge-emerald");
        gtk_widget_remove_css_class(w->badge_status, "badge-rose");
        gtk_widget_add_css_class(w->badge_status, "badge-amber");
        gtk_label_set_text(GTK_LABEL(w->badge_status), "RUNNING");
        gtk_widget_set_visible(w->banner_prereq, TRUE);
        gtk_label_set_text(GTK_LABEL(w->banner_prereq),
                           "Simulation is executing in a background worker task...");
    } else if (!loaded) {
        gtk_widget_remove_css_class(w->badge_status, "badge-emerald");
        gtk_widget_remove_css_class(w->badge_status, "badge-amber");
        gtk_widget_add_css_class(w->badge_status, "badge-rose");
        gtk_label_set_text(GTK_LABEL(w->badge_status), "NO SCENARIO");
        gtk_widget_set_visible(w->banner_prereq, TRUE);
        gtk_label_set_text(GTK_LABEL(w->banner_prereq),
                           "Run disabled: no scenario is currently loaded.");
    } else if (has_draft) {
        gtk_widget_remove_css_class(w->badge_status, "badge-emerald");
        gtk_widget_remove_css_class(w->badge_status, "badge-rose");
        gtk_widget_add_css_class(w->badge_status, "badge-amber");
        gtk_label_set_text(GTK_LABEL(w->badge_status), "UNCOMMITTED DRAFT");
        gtk_widget_set_visible(w->banner_prereq, TRUE);
        gtk_label_set_text(GTK_LABEL(w->banner_prereq),
                           "Run disabled: commit or discard your draft on System Resources first.");
    } else if (!safe) {
        gtk_widget_remove_css_class(w->badge_status, "badge-emerald");
        gtk_widget_remove_css_class(w->badge_status, "badge-amber");
        gtk_widget_add_css_class(w->badge_status, "badge-rose");
        gtk_label_set_text(GTK_LABEL(w->badge_status), "UNSAFE STATE");
        gtk_widget_set_visible(w->banner_prereq, TRUE);
        gtk_label_set_text(GTK_LABEL(w->banner_prereq),
                           "Run disabled: current committed state is already unsafe.");
    } else if (w->has_last_result && w->last_result_summary.ok &&
               (w->last_result_summary.results.invariant_violations > 0 ||
                w->last_result_summary.results.unsafe_states_observed > 0)) {
        gtk_widget_remove_css_class(w->badge_status, "badge-emerald");
        gtk_widget_remove_css_class(w->badge_status, "badge-amber");
        gtk_widget_add_css_class(w->badge_status, "badge-rose");
        gtk_label_set_text(GTK_LABEL(w->badge_status),
                           (w->last_result_summary.results.invariant_violations > 0)
                           ? "VIOLATION DETECTED" : "UNSAFE OBSERVED");
        gtk_widget_set_visible(w->banner_prereq, FALSE);
    } else {
        gtk_widget_remove_css_class(w->badge_status, "badge-rose");
        gtk_widget_remove_css_class(w->badge_status, "badge-amber");
        gtk_widget_add_css_class(w->badge_status, "badge-emerald");
        gtk_label_set_text(GTK_LABEL(w->badge_status), "READY");
        gtk_widget_set_visible(w->banner_prereq, FALSE);
    }

    bool stale_results = w->has_shown_results &&
        (!loaded || w->model->state_version != w->last_result_state_version);
    if (w->banner_stale) {
        if (stale_results) {
            char sbuf[160];
            if (loaded) {
                snprintf(sbuf, sizeof(sbuf),
                         "Results shown are from an earlier system state (v%lu; current state is v%lu). Re-run to refresh.",
                         (unsigned long)w->last_result_state_version,
                         (unsigned long)w->model->state_version);
            } else {
                snprintf(sbuf, sizeof(sbuf),
                         "Results shown are from an earlier system state (v%lu; no scenario currently loaded).",
                         (unsigned long)w->last_result_state_version);
            }
            gtk_label_set_text(GTK_LABEL(w->banner_stale), sbuf);
            gtk_widget_set_visible(w->banner_stale, TRUE);
        } else {
            gtk_widget_set_visible(w->banner_stale, FALSE);
        }
    }
}

static void concurrency_apply_result_to_ui(ConcurrencyWidgets *w,
                                         const LabRunResult *res,
                                         uint64_t state_version) {
    if (!w || !res) return;
    w->has_last_result = true;
    w->last_result_summary.ok               = res->ok;
    w->last_result_summary.mode             = res->mode;
    w->last_result_summary.used_toctou_pair = res->used_toctou_pair;
    w->last_result_summary.results          = res->results;
    w->last_result_summary.event_count      = res->event_count;

    if (!res->ok) {
        gtk_widget_set_visible(w->banner_error, TRUE);
        gtk_label_set_text(GTK_LABEL(w->banner_error),
                           res->error[0] ? res->error : "Concurrency run failed.");
        return;
    }

    w->has_shown_results = true;
    w->last_result_state_version = state_version;
    gtk_widget_set_visible(w->banner_error, FALSE);

    char buf[64];
    snprintf(buf, sizeof(buf), "%d", res->results.total_requests);
    gtk_label_set_text(GTK_LABEL(w->label_total_req), buf);

    snprintf(buf, sizeof(buf), "%d", res->results.granted);
    gtk_label_set_text(GTK_LABEL(w->label_granted), buf);

    snprintf(buf, sizeof(buf), "%d", res->results.denied_unsafe);
    gtk_label_set_text(GTK_LABEL(w->label_denied_unsafe), buf);

    snprintf(buf, sizeof(buf), "%d", res->results.denied_wait);
    gtk_label_set_text(GTK_LABEL(w->label_denied_wait), buf);

    snprintf(buf, sizeof(buf), "%d", res->results.releases);
    gtk_label_set_text(GTK_LABEL(w->label_releases), buf);

    snprintf(buf, sizeof(buf), "%d", res->results.invariant_violations);
    gtk_label_set_text(GTK_LABEL(w->label_invalid_count), buf);

    snprintf(buf, sizeof(buf), "%d", res->results.unsafe_states_observed);
    gtk_label_set_text(GTK_LABEL(w->label_unsafe_count), buf);

    if (!res->results.final_state_valid) {
        gtk_label_set_text(GTK_LABEL(w->label_final_state), "INVALID");
        gtk_widget_remove_css_class(w->label_final_state, "badge-emerald");
        gtk_widget_add_css_class(w->label_final_state, "badge-rose");
    } else if (!res->results.final_state_safe) {
        gtk_label_set_text(GTK_LABEL(w->label_final_state), "VALID (UNSAFE)");
        gtk_widget_remove_css_class(w->label_final_state, "badge-rose");
        gtk_widget_add_css_class(w->label_final_state, "badge-amber");
    } else {
        gtk_label_set_text(GTK_LABEL(w->label_final_state), "VALID & SAFE");
        gtk_widget_remove_css_class(w->label_final_state, "badge-rose");
        gtk_widget_remove_css_class(w->label_final_state, "badge-amber");
        gtk_widget_add_css_class(w->label_final_state, "badge-emerald");
    }

    if (w->store) {
        guint old_len = g_list_model_get_n_items(G_LIST_MODEL(w->store));
        if (res->event_count > 0 && res->events) {
            gpointer *items = g_new0(gpointer, (size_t)res->event_count);
            for (int i = 0; i < res->event_count; i++) {
                items[i] = conc_event_item_new(&res->events[i]);
            }
            g_list_store_splice(w->store, 0, old_len, items, (guint)res->event_count);
            for (int i = 0; i < res->event_count; i++) {
                g_object_unref(items[i]);
            }
            g_free(items);
            gtk_widget_set_visible(w->empty_box, FALSE);
            gtk_widget_set_visible(w->list_scrolled, TRUE);
        } else {
            if (old_len > 0) g_list_store_remove_all(w->store);
            gtk_widget_set_visible(w->empty_box, TRUE);
            gtk_widget_set_visible(w->list_scrolled, FALSE);
        }
    }
}

static void concurrency_refresh(ConcurrencyWidgets *w) {
    if (!w) return;
    rebuild_pair_spin_grids(w);
    concurrency_update_controls(w);
}

/* ------------------------------------------------------------------ */
/*  GTask Worker & Main-Thread Completion                              */
/* ------------------------------------------------------------------ */

static void lab_task_worker(GTask *task,
                            gpointer source_object,
                            gpointer task_data,
                            GCancellable *cancellable) {
    (void)source_object;
    (void)cancellable;
    LabTaskData *td = (LabTaskData *)task_data;
    bool ok = lab_execute_run(&td->req, &td->res);
    g_task_return_boolean(task, ok ? TRUE : FALSE);
}

static void on_lab_task_completed(GObject *source_object,
                                  GAsyncResult *async_res,
                                  gpointer user_data) {
    (void)source_object;
    ConcurrencyViewToken *tok = (ConcurrencyViewToken *)user_data;
    GTask *task = G_TASK(async_res);
    LabTaskData *td = (LabTaskData *)g_task_get_task_data(task);

    if (tok && tok->widgets && td) {
        ConcurrencyWidgets *w = tok->widgets;
        w->is_running = false;
        concurrency_apply_result_to_ui(w, &td->res, td->state_version);
        concurrency_update_controls(w);
    }

    if (td && td->held && td->app) {
        g_application_release(td->app);
        td->held = false;
    }

    g_atomic_int_dec_and_test(&g_active_lab_tasks);
    view_token_unref(tok);
}

static void build_run_request_from_ui(ConcurrencyWidgets *w, LabRunRequest *req) {
    memset(req, 0, sizeof(*req));
    req->initial = w->model->current_state;
    guint mode_sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(w->dropdown_mode));
    req->mode = (mode_sel == 1) ? TSIM_MODE_TOCTOU : TSIM_MODE_SAFE;

    req->config.active_processes     = (int)gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->spin_procs));
    req->config.requests_per_process = (int)gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->spin_reqs));
    req->config.seed                 = (uint64_t)gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->spin_seed));
    req->config.think_time_us        = (int)gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->spin_think_us));
    req->config.gap_time_us          = (int)gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->spin_gap_us));
    req->config.release_pct          = (int)gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->spin_release_pct));

    req->use_toctou_pair = (req->mode == TSIM_MODE_TOCTOU) &&
        gtk_check_button_get_active(GTK_CHECK_BUTTON(w->check_toctou_pair));

    if (req->use_toctou_pair) {
        req->pair.pid_a = (int)gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->spin_pid_a));
        req->pair.pid_b = (int)gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->spin_pid_b));
        int m = req->initial.m;
        for (int j = 0; j < m && j < BANKER_MAX_RES; j++) {
            req->pair.request_a[j] = w->spin_req_a[j]
                ? (int)gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->spin_req_a[j])) : 0;
            req->pair.request_b[j] = w->spin_req_b[j]
                ? (int)gtk_spin_button_get_value(GTK_SPIN_BUTTON(w->spin_req_b[j])) : 0;
        }
    }
}

static void on_run_clicked(GtkWidget *btn, gpointer user_data) {
    (void)btn;
    ConcurrencyWidgets *w = (ConcurrencyWidgets *)user_data;
    if (!w || w->is_running || !w->model || !w->model->is_loaded) return;
    if (gui_model_has_uncommitted_draft(w->model) ||
        !gui_model_is_safe(w->model, NULL, NULL, NULL)) {
        concurrency_update_controls(w);
        return;
    }

    LabRunRequest req;
    build_run_request_from_ui(w, &req);

    char err_buf[LAB_ERR_LEN] = {0};
    if (!lab_validate_request(&req, err_buf, sizeof(err_buf))) {
        gtk_widget_set_visible(w->banner_error, TRUE);
        gtk_label_set_text(GTK_LABEL(w->banner_error), err_buf);
        return;
    }
    gtk_widget_set_visible(w->banner_error, FALSE);

    LabTaskData *td = g_new0(LabTaskData, 1);
    td->req = req;
    td->state_version = w->model->state_version;

    GApplication *app = NULL;
    if (w->window && GTK_IS_APPLICATION_WINDOW(w->window)) {
        GtkApplication *gapp = gtk_window_get_application(GTK_WINDOW(w->window));
        if (gapp) app = G_APPLICATION(gapp);
    }
    if (!app) {
        app = g_application_get_default();
    }
    if (app) {
        td->app = g_object_ref(app);
        g_application_hold(td->app);
        td->held = true;
    }

    w->is_running = true;
    concurrency_update_controls(w);

    g_atomic_int_inc(&g_active_lab_tasks);
    GTask *task = g_task_new(NULL, NULL, on_lab_task_completed,
                             view_token_ref(w->view_token));
    g_task_set_task_data(task, td, lab_task_data_free);
    g_task_run_in_thread(task, lab_task_worker);
    g_object_unref(task);
}

/* ------------------------------------------------------------------ */
/*  Signals, Lifecycle & Observer Cleanup                              */
/* ------------------------------------------------------------------ */

static void on_mode_changed(GObject *obj, GParamSpec *pspec, gpointer user_data) {
    (void)obj;
    (void)pspec;
    ConcurrencyWidgets *w = (ConcurrencyWidgets *)user_data;
    if (w && !w->updating_ui) concurrency_update_controls(w);
}

static void on_pair_toggled(GtkCheckButton *btn, gpointer user_data) {
    (void)btn;
    ConcurrencyWidgets *w = (ConcurrencyWidgets *)user_data;
    if (w && !w->updating_ui) concurrency_update_controls(w);
}

static void on_concurrency_model_changed(GuiModel *m, void *user_data) {
    (void)m;
    ConcurrencyWidgets *w = (ConcurrencyWidgets *)user_data;
    concurrency_refresh(w);
}

static void on_concurrency_map(GtkWidget *widget, gpointer user_data) {
    (void)widget;
    ConcurrencyWidgets *w = (ConcurrencyWidgets *)user_data;
    concurrency_refresh(w);
}

static void on_list_view_destroy(GtkWidget *widget, gpointer user_data) {
    (void)widget;
    ConcurrencyWidgets *w = (ConcurrencyWidgets *)user_data;
    if (w) w->list_view = NULL;
}

static void concurrency_detach(ConcurrencyWidgets *w) {
    if (!w) return;
    if (w->model) {
        gui_model_remove_observer(w->model, on_concurrency_model_changed, w);
        w->model = NULL;
    }
    if (w->view_token) {
        w->view_token->widgets = NULL;
        view_token_unref(w->view_token);
        w->view_token = NULL;
    }
}

static void on_concurrency_destroy(GtkWidget *widget, gpointer user_data) {
    (void)widget;
    ConcurrencyWidgets *w = (ConcurrencyWidgets *)user_data;
    if (!w) return;
    concurrency_detach(w);
    w->outer_scrolled = NULL;
    w->page_box = NULL;
}

static void on_concurrency_free(gpointer data) {
    ConcurrencyWidgets *w = (ConcurrencyWidgets *)data;
    if (!w) return;
    concurrency_detach(w);
    g_clear_object(&w->selection);
    g_clear_object(&w->store);
    g_free(w);
}

ConcurrencyWidgets *gui_concurrency_view_get_widgets(GtkWidget *page_widget) {
    if (!page_widget) return NULL;
    return (ConcurrencyWidgets *)g_object_get_data(G_OBJECT(page_widget), "concurrency_widgets");
}

/* Helper to wrap label + spinbutton cleanly in a FlowBox */
static GtkWidget *make_labeled_spin(const char *label_text, double min_v, double max_v,
                                    double def_v, GtkWidget **out_spin) {
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append(GTK_BOX(box), gtk_label_new(label_text));
    GtkWidget *spin = gtk_spin_button_new_with_range(min_v, max_v, 1.0);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(spin), def_v);
    gtk_box_append(GTK_BOX(box), spin);
    if (out_spin) *out_spin = spin;
    return box;
}

GtkWidget *gui_page_concurrency_create(GuiModel *model, GtkWidget *window) {
    ConcurrencyWidgets *w = g_new0(ConcurrencyWidgets, 1);
    w->model = model;
    w->window = window;
    w->view_token = view_token_new(w);

    GtkWidget *outer_scrolled = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(outer_scrolled),
                                   GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
    gtk_widget_set_hexpand(outer_scrolled, TRUE);
    gtk_widget_set_vexpand(outer_scrolled, TRUE);
    w->outer_scrolled = outer_scrolled;

    GtkWidget *page_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
    gtk_widget_add_css_class(page_box, "page-container");
    gtk_widget_set_vexpand(page_box, TRUE);
    w->page_box = page_box;
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(outer_scrolled), page_box);

    g_signal_connect(outer_scrolled, "map",     G_CALLBACK(on_concurrency_map),     w);
    g_signal_connect(outer_scrolled, "destroy", G_CALLBACK(on_concurrency_destroy), w);
    gui_model_add_observer(model, on_concurrency_model_changed, w);

    /* 1. Header & Controls Card */
    GtkWidget *ctrl_card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(ctrl_card, "card");

    GtkWidget *hdr_flow = gtk_flow_box_new();
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(hdr_flow), GTK_SELECTION_NONE);
    gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(hdr_flow), 8);
    gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(hdr_flow), 6);
    gtk_flow_box_insert(GTK_FLOW_BOX(hdr_flow),
                        make_wrapped_label("Concurrency Lab: Safe Mutex vs Split TOCTOU", "card-title"), -1);
    w->badge_mode = make_badge("Mode: Safe Mutex", "badge-teal");
    gtk_flow_box_insert(GTK_FLOW_BOX(hdr_flow), w->badge_mode, -1);
    w->badge_status = make_badge("READY", "badge-emerald");
    gtk_flow_box_insert(GTK_FLOW_BOX(hdr_flow), w->badge_status, -1);
    gtk_box_append(GTK_BOX(ctrl_card), hdr_flow);

    GtkWidget *cfg_flow = gtk_flow_box_new();
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(cfg_flow), GTK_SELECTION_NONE);
    gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(cfg_flow), 10);
    gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(cfg_flow), 8);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(cfg_flow), 4);

    const char *modes[] = {
        "Safe Mutex (Atomic)",
        "Split TOCTOU (Race)",
        NULL
    };
    w->dropdown_mode = gtk_drop_down_new_from_strings(modes);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(w->dropdown_mode), 0);
    g_signal_connect(w->dropdown_mode, "notify::selected", G_CALLBACK(on_mode_changed), w);
    gtk_flow_box_insert(GTK_FLOW_BOX(cfg_flow), w->dropdown_mode, -1);

    gtk_flow_box_insert(GTK_FLOW_BOX(cfg_flow),
                        make_labeled_spin("Procs:", 1.0, (double)BANKER_MAX_PROCS, 5.0, &w->spin_procs), -1);
    gtk_flow_box_insert(GTK_FLOW_BOX(cfg_flow),
                        make_labeled_spin("Reqs/Proc:", 1.0, (double)LAB_MAX_REQUESTS_PER_PROC, 25.0, &w->spin_reqs), -1);
    gtk_flow_box_insert(GTK_FLOW_BOX(cfg_flow),
                        make_labeled_spin("Seed:", 1.0, 999999.0, 42.0, &w->spin_seed), -1);
    gtk_flow_box_insert(GTK_FLOW_BOX(cfg_flow),
                        make_labeled_spin("Think (us):", 0.0, (double)LAB_MAX_DELAY_US, 0.0, &w->spin_think_us), -1);
    gtk_flow_box_insert(GTK_FLOW_BOX(cfg_flow),
                        make_labeled_spin("Gap (us):", 0.0, (double)LAB_MAX_DELAY_US, 50.0, &w->spin_gap_us), -1);
    gtk_flow_box_insert(GTK_FLOW_BOX(cfg_flow),
                        make_labeled_spin("Release %:", 0.0, 100.0, 40.0, &w->spin_release_pct), -1);

    w->check_toctou_pair = gtk_check_button_new_with_label("Deterministic TOCTOU Pair");
    g_signal_connect(w->check_toctou_pair, "toggled", G_CALLBACK(on_pair_toggled), w);
    gtk_flow_box_insert(GTK_FLOW_BOX(cfg_flow), w->check_toctou_pair, -1);

    w->btn_run = gtk_button_new_with_label("Run Simulation");
    gtk_widget_add_css_class(w->btn_run, "primary");
    g_signal_connect(w->btn_run, "clicked", G_CALLBACK(on_run_clicked), w);
    gtk_flow_box_insert(GTK_FLOW_BOX(cfg_flow), w->btn_run, -1);

    gtk_box_append(GTK_BOX(ctrl_card), cfg_flow);

    /* Editable TOCTOU Pair Section */
    w->box_pair_section = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    GtkWidget *pair_row_a = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_append(GTK_BOX(pair_row_a),
                   make_labeled_spin("Thread A PID:", 0.0, (double)(BANKER_MAX_PROCS - 1), 1.0, &w->spin_pid_a));
    w->flow_req_a = gtk_flow_box_new();
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(w->flow_req_a), GTK_SELECTION_NONE);
    gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(w->flow_req_a), 6);
    gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(w->flow_req_a), 4);
    gtk_widget_set_hexpand(w->flow_req_a, TRUE);
    gtk_box_append(GTK_BOX(pair_row_a), w->flow_req_a);
    gtk_box_append(GTK_BOX(w->box_pair_section), pair_row_a);

    GtkWidget *pair_row_b = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_append(GTK_BOX(pair_row_b),
                   make_labeled_spin("Thread B PID:", 0.0, (double)(BANKER_MAX_PROCS - 1), 4.0, &w->spin_pid_b));
    w->flow_req_b = gtk_flow_box_new();
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(w->flow_req_b), GTK_SELECTION_NONE);
    gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(w->flow_req_b), 6);
    gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(w->flow_req_b), 4);
    gtk_widget_set_hexpand(w->flow_req_b, TRUE);
    gtk_box_append(GTK_BOX(pair_row_b), w->flow_req_b);
    gtk_box_append(GTK_BOX(w->box_pair_section), pair_row_b);

    gtk_widget_set_visible(w->box_pair_section, FALSE);
    gtk_box_append(GTK_BOX(ctrl_card), w->box_pair_section);

    w->banner_prereq = make_wrapped_label("", "error-banner");
    gtk_widget_set_visible(w->banner_prereq, FALSE);
    gtk_box_append(GTK_BOX(ctrl_card), w->banner_prereq);

    w->banner_error = make_wrapped_label("", "error-banner");
    gtk_widget_set_visible(w->banner_error, FALSE);
    gtk_box_append(GTK_BOX(ctrl_card), w->banner_error);

    gtk_box_append(GTK_BOX(page_box), ctrl_card);

    w->banner_stale = make_wrapped_label("", "warning-banner");
    gtk_widget_set_visible(w->banner_stale, FALSE);
    gtk_box_append(GTK_BOX(page_box), w->banner_stale);

    /* 2. Aggregate Telemetry Tiles (Invalid & Unsafe separated) */
    GtkWidget *metrics_flow = gtk_flow_box_new();
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(metrics_flow), GTK_SELECTION_NONE);
    gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(metrics_flow), 8);
    gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(metrics_flow), 8);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(metrics_flow), 8);

    gtk_flow_box_insert(GTK_FLOW_BOX(metrics_flow), make_metric_tile("Requests", &w->label_total_req), -1);
    gtk_flow_box_insert(GTK_FLOW_BOX(metrics_flow), make_metric_tile("Granted", &w->label_granted), -1);
    gtk_flow_box_insert(GTK_FLOW_BOX(metrics_flow), make_metric_tile("Denied (Unsafe)", &w->label_denied_unsafe), -1);
    gtk_flow_box_insert(GTK_FLOW_BOX(metrics_flow), make_metric_tile("Wait", &w->label_denied_wait), -1);
    gtk_flow_box_insert(GTK_FLOW_BOX(metrics_flow), make_metric_tile("Releases", &w->label_releases), -1);
    gtk_flow_box_insert(GTK_FLOW_BOX(metrics_flow), make_metric_tile("Invalid Violations", &w->label_invalid_count), -1);
    gtk_flow_box_insert(GTK_FLOW_BOX(metrics_flow), make_metric_tile("Unsafe Observed", &w->label_unsafe_count), -1);
    gtk_flow_box_insert(GTK_FLOW_BOX(metrics_flow), make_metric_tile("Final State", &w->label_final_state), -1);
    gtk_label_set_text(GTK_LABEL(w->label_final_state), "—");

    gtk_box_append(GTK_BOX(page_box), metrics_flow);

    /* 3. Empty State & Virtualized Event List (GtkListView) */
    w->empty_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(w->empty_box, "empty-state-box");
    gtk_widget_set_vexpand(w->empty_box, TRUE);
    gtk_box_append(GTK_BOX(w->empty_box),
                   make_wrapped_label("No Concurrency Run Yet", "empty-state-title"));
    gtk_box_append(GTK_BOX(w->empty_box),
                   make_wrapped_label("Configure Safe Mutex or Split TOCTOU above and click Run Simulation.", "empty-state-subtitle"));
    gtk_box_append(GTK_BOX(page_box), w->empty_box);

    w->store = g_list_store_new(conc_event_item_get_type());
    w->selection = gtk_no_selection_new(G_LIST_MODEL(g_object_ref(w->store)));

    GtkListItemFactory *factory = gtk_signal_list_item_factory_new();
    g_signal_connect(factory, "setup",    G_CALLBACK(on_factory_setup),    w);
    g_signal_connect(factory, "bind",     G_CALLBACK(on_factory_bind),     w);
    g_signal_connect(factory, "unbind",   G_CALLBACK(on_factory_unbind),   w);
    g_signal_connect(factory, "teardown", G_CALLBACK(on_factory_teardown), w);

    w->list_view = gtk_list_view_new(
        GTK_SELECTION_MODEL(g_object_ref(w->selection)),
        factory);
    gtk_widget_add_css_class(w->list_view, "history-list");
    g_signal_connect(w->list_view, "destroy", G_CALLBACK(on_list_view_destroy), w);

    w->list_scrolled = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(w->list_scrolled),
                                   GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(w->list_scrolled), 260);
    gtk_widget_set_vexpand(w->list_scrolled, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(w->list_scrolled), w->list_view);
    gtk_widget_set_visible(w->list_scrolled, FALSE);
    gtk_box_append(GTK_BOX(page_box), w->list_scrolled);

    concurrency_refresh(w);
    g_object_set_data(G_OBJECT(page_box), "concurrency_widgets", w);
    g_object_set_data_full(G_OBJECT(outer_scrolled), "concurrency_widgets", w, on_concurrency_free);

    return outer_scrolled;
}
