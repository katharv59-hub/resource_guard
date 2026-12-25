/* ResourceGuard GTK4 Event History Page — implementation.
 * Virtualized with GtkListView + GListStore + GtkFilterListModel so only
 * visible rows create/hold GTK widgets, and refreshes defer while hidden. */

#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include "history_view.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

/* ------------------------------------------------------------------ */
/*  GObject List Item Wrapper (Value Copy, Zero Pointers)              */
/* ------------------------------------------------------------------ */

typedef struct {
    GObject parent_instance;
    GuiHistoryEvent ev;
} HistoryRowItem;

typedef struct {
    GObjectClass parent_class;
} HistoryRowItemClass;

GType history_row_item_get_type(void);
G_DEFINE_TYPE(HistoryRowItem, history_row_item, G_TYPE_OBJECT)

static void history_row_item_class_init(HistoryRowItemClass *klass) {
    (void)klass;
}

static void history_row_item_init(HistoryRowItem *self) {
    memset(&self->ev, 0, sizeof(self->ev));
}

static HistoryRowItem *history_row_item_new(const GuiHistoryEvent *ev) {
    HistoryRowItem *item = g_object_new(history_row_item_get_type(), NULL);
    if (ev) {
        item->ev = *ev;
    }
    return item;
}

/* ------------------------------------------------------------------ */
/*  Per-Row Recycled Widget Bundle                                     */
/* ------------------------------------------------------------------ */

typedef struct {
    GtkWidget *badge_seq;
    GtkWidget *badge_ts;
    GtkWidget *badge_type;
    GtkWidget *badge_result;
    GtkWidget *badge_ver;
    GtkWidget *label_detail;
} HistoryRowWidgets;

/* ------------------------------------------------------------------ */
/*  Formatting & Filtering Helpers                                     */
/* ------------------------------------------------------------------ */

static void format_timestamp_local(int64_t timestamp_us, char *out, size_t out_len) {
    if (!out || out_len == 0) return;
    if (timestamp_us <= 0) {
        snprintf(out, out_len, "--:--:--.---");
        return;
    }

    time_t secs = (time_t)(timestamp_us / 1000000LL);
    int ms = (int)((timestamp_us % 1000000LL) / 1000LL);
    if (ms < 0) ms = 0;

    struct tm tm_local;
    memset(&tm_local, 0, sizeof(tm_local));
#if defined(_WIN32)
    struct tm *tmp = localtime(&secs);
    if (tmp) {
        tm_local = *tmp;
    }
#else
    localtime_r(&secs, &tm_local);
#endif

    snprintf(out, out_len, "%02d:%02d:%02d.%03d",
             tm_local.tm_hour, tm_local.tm_min, tm_local.tm_sec, ms);
}

static void format_vector(const int *vec, int len, char *out, size_t out_len) {
    if (!out || out_len == 0) return;
    if (!vec || len <= 0) {
        snprintf(out, out_len, "[]");
        return;
    }
    size_t pos = 0;
    pos += (size_t)snprintf(out + pos, out_len - pos, "[");
    for (int i = 0; i < len && pos + 8 < out_len; i++) {
        pos += (size_t)snprintf(out + pos, out_len - pos, "%s%d",
                                (i > 0) ? ", " : "", vec[i]);
    }
    snprintf(out + pos, out_len - pos, "]");
}

static bool event_matches_filter(const GuiHistoryEvent *ev, HistoryResultFilter filter) {
    if (!ev) return false;
    switch (filter) {
        case HISTORY_FILTER_ALL:
            return true;
        case HISTORY_FILTER_GRANTED:
            return ev->result == GUI_EVENT_RES_REQ_GRANTED;
        case HISTORY_FILTER_DENIED_UNSAFE:
            return ev->result == GUI_EVENT_RES_REQ_DENIED_UNSAFE;
        case HISTORY_FILTER_WAITING:
            return ev->result == GUI_EVENT_RES_REQ_WAIT_UNAVAILABLE;
        case HISTORY_FILTER_INVALID:
            return ev->result == GUI_EVENT_RES_REQ_INVALID ||
                   ev->result == GUI_EVENT_RES_COMMIT_INVALID ||
                   ev->result == GUI_EVENT_RES_LOAD_FAILED;
        case HISTORY_FILTER_SCENARIO_OR_COMMIT:
            return ev->result == GUI_EVENT_RES_OK;
        default:
            return true;
    }
}

static gboolean filter_match_cb(gpointer item, gpointer user_data) {
    HistoryRowItem *row_item = (HistoryRowItem *)item;
    HistoryWidgets *w = (HistoryWidgets *)user_data;
    if (!row_item || !w) return FALSE;
    return event_matches_filter(&row_item->ev, w->active_filter) ? TRUE : FALSE;
}

static const char *badge_class_for_result(GuiEventResult res) {
    switch (res) {
        case GUI_EVENT_RES_OK:
        case GUI_EVENT_RES_REQ_GRANTED:
            return "badge-emerald";
        case GUI_EVENT_RES_REQ_DENIED_UNSAFE:
        case GUI_EVENT_RES_LOAD_FAILED:
        case GUI_EVENT_RES_COMMIT_INVALID:
        case GUI_EVENT_RES_REQ_INVALID:
            return "badge-rose";
        case GUI_EVENT_RES_REQ_WAIT_UNAVAILABLE:
            return "badge-amber";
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

/* ------------------------------------------------------------------ */
/*  GtkSignalListItemFactory Callbacks (Virtualized Recycling)         */
/* ------------------------------------------------------------------ */

static void on_factory_setup(GtkSignalListItemFactory *factory,
                             GtkListItem *list_item,
                             gpointer user_data) {
    (void)factory;
    HistoryWidgets *w = (HistoryWidgets *)user_data;

    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_add_css_class(row, "card");

    GtkWidget *top_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);

    HistoryRowWidgets *rw = g_new0(HistoryRowWidgets, 1);
    rw->badge_seq    = make_badge("", "badge-muted");
    rw->badge_ts     = make_badge("", "badge-muted");
    rw->badge_type   = make_badge("", "badge-teal");
    rw->badge_result = make_badge("", "badge-muted");
    rw->badge_ver    = make_badge("", "badge-muted");
    rw->label_detail = make_wrapped_label("", "card-body");

    gtk_box_append(GTK_BOX(top_bar), rw->badge_seq);
    gtk_box_append(GTK_BOX(top_bar), rw->badge_ts);
    gtk_box_append(GTK_BOX(top_bar), rw->badge_type);
    gtk_box_append(GTK_BOX(top_bar), rw->badge_result);
    gtk_box_append(GTK_BOX(top_bar), rw->badge_ver);

    gtk_box_append(GTK_BOX(row), top_bar);
    gtk_box_append(GTK_BOX(row), rw->label_detail);

    g_object_set_data_full(G_OBJECT(row), "history_row_widgets", rw, g_free);
    gtk_list_item_set_child(list_item, row);

    if (w) {
        w->setup_row_count++;
    }
}

static void on_factory_bind(GtkSignalListItemFactory *factory,
                            GtkListItem *list_item,
                            gpointer user_data) {
    (void)factory;
    HistoryWidgets *w = (HistoryWidgets *)user_data;
    HistoryRowItem *item = (HistoryRowItem *)gtk_list_item_get_item(list_item);
    GtkWidget *row = gtk_list_item_get_child(list_item);
    if (!item || !row) return;

    HistoryRowWidgets *rw = (HistoryRowWidgets *)g_object_get_data(G_OBJECT(row), "history_row_widgets");
    if (!rw) return;

    const GuiHistoryEvent *ev = &item->ev;

    char seq_buf[32];
    snprintf(seq_buf, sizeof(seq_buf), "#%lu", (unsigned long)ev->seq);
    gtk_label_set_text(GTK_LABEL(rw->badge_seq), seq_buf);

    char ts_buf[48];
    format_timestamp_local(ev->timestamp_us, ts_buf, sizeof(ts_buf));
    gtk_label_set_text(GTK_LABEL(rw->badge_ts), ts_buf);

    gtk_label_set_text(GTK_LABEL(rw->badge_type), gui_event_type_str(ev->type));
    gtk_label_set_text(GTK_LABEL(rw->badge_result), gui_event_result_str(ev->result));

    gtk_widget_remove_css_class(rw->badge_result, "badge-emerald");
    gtk_widget_remove_css_class(rw->badge_result, "badge-rose");
    gtk_widget_remove_css_class(rw->badge_result, "badge-amber");
    gtk_widget_remove_css_class(rw->badge_result, "badge-muted");
    gtk_widget_add_css_class(rw->badge_result, badge_class_for_result(ev->result));

    char ver_buf[48];
    if (ev->version_after != ev->version_before) {
        snprintf(ver_buf, sizeof(ver_buf), "v%lu -> v%lu",
                 (unsigned long)ev->version_before,
                 (unsigned long)ev->version_after);
    } else {
        snprintf(ver_buf, sizeof(ver_buf), "v%lu (unchanged)",
                 (unsigned long)ev->version_before);
    }
    gtk_label_set_text(GTK_LABEL(rw->badge_ver), ver_buf);

    char detail_buf[320];
    if (ev->type == GUI_EVENT_REQUEST) {
        char vec_buf[128];
        format_vector(ev->request, ev->res_count, vec_buf, sizeof(vec_buf));
        const char *reason = NULL;
        switch ((RequestResult)ev->raw_result) {
            case REQ_GRANTED:
                reason = (ev->version_after == ev->version_before)
                         ? "No state change (zero request)"
                         : "Allocated to process";
                break;
            case REQ_DENIED_UNSAFE:
                reason = "Would leave system in an unsafe state";
                break;
            case REQ_WAIT_UNAVAILABLE:
                reason = "Exceeds currently available resources";
                break;
            case REQ_ERR_EXCEEDS_NEED:
                reason = "Exceeds process remaining Need";
                break;
            case REQ_ERR_BAD_INPUT:
                reason = "Invalid process index or negative value";
                break;
            case REQ_ERR_BAD_STATE:
                reason = (ev->detail[0] != '\0') ? ev->detail : "Invalid model state";
                break;
            default:
                reason = (ev->detail[0] != '\0') ? ev->detail : "Unknown outcome";
                break;
        }
        snprintf(detail_buf, sizeof(detail_buf),
                 "Process P%d | Request %s | %s",
                 ev->pid, vec_buf, reason);
    } else if (ev->result == GUI_EVENT_RES_OK) {
        snprintf(detail_buf, sizeof(detail_buf), "%s",
                 ev->detail[0] != '\0' ? ev->detail : gui_event_type_str(ev->type));
    } else {
        const char *status_msg = banker_status_str((BankerStatus)ev->raw_result);
        if (ev->detail[0] != '\0' && strcmp(ev->detail, status_msg) != 0) {
            snprintf(detail_buf, sizeof(detail_buf), "%s: %s", ev->detail, status_msg);
        } else {
            snprintf(detail_buf, sizeof(detail_buf), "%s", status_msg);
        }
    }
    gtk_label_set_text(GTK_LABEL(rw->label_detail), detail_buf);

    if (w) {
        w->bound_row_count++;
    }
}

static void on_factory_unbind(GtkSignalListItemFactory *factory,
                              GtkListItem *list_item,
                              gpointer user_data) {
    (void)factory;
    (void)list_item;
    HistoryWidgets *w = (HistoryWidgets *)user_data;
    if (w && w->bound_row_count > 0) {
        w->bound_row_count--;
    }
}

static void on_factory_teardown(GtkSignalListItemFactory *factory,
                                GtkListItem *list_item,
                                gpointer user_data) {
    (void)factory;
    (void)list_item;
    HistoryWidgets *w = (HistoryWidgets *)user_data;
    if (w && w->setup_row_count > 0) {
        w->setup_row_count--;
    }
}

/* ------------------------------------------------------------------ */
/*  Synchronization & Visibility-Deferred Refresh                      */
/* ------------------------------------------------------------------ */

static bool history_is_shown(const HistoryWidgets *w) {
    if (!w || !w->page_box || !gtk_widget_get_mapped(w->page_box)) {
        return false;
    }
    GtkWidget *parent = gtk_widget_get_parent(w->page_box);
    if (parent && GTK_IS_STACK(parent)) {
        return gtk_stack_get_visible_child(GTK_STACK(parent)) == w->page_box;
    }
    return true;
}

static void history_update_header_and_empty_state(HistoryWidgets *w) {
    if (!w || !w->store || !w->filter_model) return;

    int total = (int)g_list_model_get_n_items(G_LIST_MODEL(w->store));
    int visible = (int)g_list_model_get_n_items(G_LIST_MODEL(w->filter_model));

    w->total_event_count = total;
    w->visible_row_count = visible;

    char cnt_buf[64];
    snprintf(cnt_buf, sizeof(cnt_buf), "Showing %d of %d", visible, total);
    gtk_label_set_text(GTK_LABEL(w->badge_count), cnt_buf);
    gtk_widget_set_sensitive(w->btn_clear, total > 0);

    if (total == 0) {
        gtk_label_set_text(GTK_LABEL(w->label_empty_title), "No Events Recorded");
        gtk_label_set_text(GTK_LABEL(w->label_empty_subtitle),
                           "Load a scenario, commit a draft, or submit a request in the simulator to populate the log.");
        gtk_widget_set_visible(w->empty_box, TRUE);
        gtk_widget_set_visible(w->list_scrolled, FALSE);
    } else if (visible == 0) {
        gtk_label_set_text(GTK_LABEL(w->label_empty_title), "No Matching Events");
        gtk_label_set_text(GTK_LABEL(w->label_empty_subtitle),
                           "No recorded events match the selected result filter. Choose 'All Results' to inspect all entries.");
        gtk_widget_set_visible(w->empty_box, TRUE);
        gtk_widget_set_visible(w->list_scrolled, FALSE);
    } else {
        gtk_widget_set_visible(w->empty_box, FALSE);
        gtk_widget_set_visible(w->list_scrolled, TRUE);
    }
}

static void history_sync_store(HistoryWidgets *w) {
    if (!w || !w->model || !w->store) return;

    int total = gui_model_get_history_count(w->model);
    if (total == 0) {
        if (g_list_model_get_n_items(G_LIST_MODEL(w->store)) > 0) {
            g_list_store_remove_all(w->store);
        }
        w->last_synced_newest_seq = 0;
        w->last_synced_count = 0;
        return;
    }

    GuiHistoryEvent newest;
    if (!gui_model_get_history_event(w->model, 0, &newest)) {
        return;
    }

    if (w->last_synced_count == total && newest.seq == w->last_synced_newest_seq) {
        return;
    }

    /* Fast incremental O(k) prepend when 1..64 new events arrived since last sync */
    if (w->last_synced_count > 0 && newest.seq > w->last_synced_newest_seq) {
        uint64_t delta = newest.seq - w->last_synced_newest_seq;
        if (delta <= (uint64_t)total && delta <= 64ULL) {
            int k = (int)delta;
            gpointer new_objs[64];
            int built = 0;
            for (int i = 0; i < k; i++) {
                GuiHistoryEvent ev;
                if (!gui_model_get_history_event(w->model, i, &ev)) {
                    break;
                }
                new_objs[built++] = history_row_item_new(&ev);
            }
            if (built == k) {
                guint old_len = g_list_model_get_n_items(G_LIST_MODEL(w->store));
                int keep_old = total - k;
                if (keep_old < 0) keep_old = 0;
                if ((int)old_len > keep_old) {
                    guint trim_tail = old_len - (guint)keep_old;
                    g_list_store_splice(w->store, (guint)keep_old, trim_tail, NULL, 0);
                }
                g_list_store_splice(w->store, 0, 0, new_objs, (guint)k);
                for (int i = 0; i < k; i++) {
                    g_object_unref(new_objs[i]);
                }
                w->last_synced_newest_seq = newest.seq;
                w->last_synced_count = total;
                return;
            }
            for (int i = 0; i < built; i++) {
                g_object_unref(new_objs[i]);
            }
        }
    }

    /* Full store replacement (allocates lightweight GObjects; GtkListView recycles widgets) */
    gpointer items[GUI_HISTORY_CAPACITY];
    int built = 0;
    for (int i = 0; i < total && i < GUI_HISTORY_CAPACITY; i++) {
        GuiHistoryEvent ev;
        if (gui_model_get_history_event(w->model, i, &ev)) {
            items[built++] = history_row_item_new(&ev);
        }
    }
    guint old_len = g_list_model_get_n_items(G_LIST_MODEL(w->store));
    g_list_store_splice(w->store, 0, old_len, items, (guint)built);
    for (int i = 0; i < built; i++) {
        g_object_unref(items[i]);
    }
    w->last_synced_newest_seq = newest.seq;
    w->last_synced_count = built;
}

static void history_sync_and_refresh(HistoryWidgets *w, bool sync_store) {
    if (!w || !w->model) return;
    if (sync_store) {
        history_sync_store(w);
        w->sync_count++;
    }
    gtk_filter_changed(GTK_FILTER(w->filter), GTK_FILTER_CHANGE_DIFFERENT);
    history_update_header_and_empty_state(w);
    w->needs_refresh = false;
}

static void on_filter_selected(GObject *obj, GParamSpec *pspec, gpointer user_data) {
    (void)pspec;
    HistoryWidgets *w = (HistoryWidgets *)user_data;
    if (!w || !w->model) return;
    guint sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(obj));
    if (sel <= HISTORY_FILTER_SCENARIO_OR_COMMIT) {
        w->active_filter = (HistoryResultFilter)sel;
    } else {
        w->active_filter = HISTORY_FILTER_ALL;
    }
    if (!history_is_shown(w)) {
        w->needs_refresh = true;
        return;
    }
    history_sync_and_refresh(w, false);
}

static void on_clear_clicked(GtkWidget *btn, gpointer user_data) {
    (void)btn;
    HistoryWidgets *w = (HistoryWidgets *)user_data;
    if (!w || !w->model) return;
    gui_model_clear_history(w->model);
}

static void on_history_model_changed(GuiModel *m, void *user_data) {
    (void)m;
    HistoryWidgets *w = (HistoryWidgets *)user_data;
    if (!w || !w->model) return;
    if (!history_is_shown(w)) {
        w->needs_refresh = true;
        return;
    }
    history_sync_and_refresh(w, true);
}

static void on_stack_visible_child(GObject *stack_obj, GParamSpec *pspec, gpointer user_data) {
    (void)stack_obj;
    (void)pspec;
    HistoryWidgets *w = (HistoryWidgets *)user_data;
    if (!w || !w->model) return;
    if (history_is_shown(w) && w->needs_refresh) {
        history_sync_and_refresh(w, true);
    }
}

static void on_hooked_stack_destroy(GtkWidget *stack_widget, gpointer user_data) {
    (void)stack_widget;
    HistoryWidgets *w = (HistoryWidgets *)user_data;
    if (w) {
        w->hooked_stack = NULL;
    }
}

static void ensure_stack_hooked(HistoryWidgets *w) {
    if (!w || !w->page_box || w->hooked_stack) return;
    GtkWidget *parent = gtk_widget_get_parent(w->page_box);
    if (parent && GTK_IS_STACK(parent)) {
        w->hooked_stack = parent;
        g_signal_connect(parent, "notify::visible-child",
                         G_CALLBACK(on_stack_visible_child), w);
        g_signal_connect(parent, "destroy",
                         G_CALLBACK(on_hooked_stack_destroy), w);
    }
}

static void on_history_map(GtkWidget *widget, gpointer user_data) {
    (void)widget;
    HistoryWidgets *w = (HistoryWidgets *)user_data;
    if (!w || !w->model) return;
    ensure_stack_hooked(w);
    if (history_is_shown(w) && w->needs_refresh) {
        history_sync_and_refresh(w, true);
    }
}

static void on_list_view_destroy(GtkWidget *widget, gpointer user_data) {
    (void)widget;
    HistoryWidgets *w = (HistoryWidgets *)user_data;
    if (w) {
        w->list_view = NULL;
    }
}

static void disconnect_external_hooks(HistoryWidgets *w) {
    if (!w) return;
    if (w->model) {
        gui_model_remove_history_observer(w->model, on_history_model_changed, w);
        w->model = NULL;
    }
    if (w->hooked_stack) {
        g_signal_handlers_disconnect_by_data(w->hooked_stack, w);
        w->hooked_stack = NULL;
    }
}

static void on_history_destroy(GtkWidget *widget, gpointer user_data) {
    (void)widget;
    HistoryWidgets *w = (HistoryWidgets *)user_data;
    if (!w) return;
    disconnect_external_hooks(w);
    if (w->filter) {
        gtk_custom_filter_set_filter_func(w->filter, NULL, NULL, NULL);
    }
    w->page_box = NULL;
}

static void on_history_free(gpointer data) {
    HistoryWidgets *w = (HistoryWidgets *)data;
    if (!w) return;
    disconnect_external_hooks(w);
    g_clear_object(&w->selection);
    g_clear_object(&w->filter_model);
    g_clear_object(&w->filter);
    g_clear_object(&w->store);
    g_free(w);
}

HistoryWidgets *gui_history_view_get_widgets(GtkWidget *page_widget) {
    if (!page_widget) return NULL;
    return (HistoryWidgets *)g_object_get_data(G_OBJECT(page_widget), "history_widgets");
}

GtkWidget *gui_page_history_create(GuiModel *model, GtkWidget *window) {
    HistoryWidgets *w = g_new0(HistoryWidgets, 1);
    w->model = model;
    w->window = window;
    w->active_filter = HISTORY_FILTER_ALL;
    w->needs_refresh = true;

    GtkWidget *page_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_add_css_class(page_box, "page-container");
    gtk_widget_set_vexpand(page_box, TRUE);
    w->page_box = page_box;

    g_signal_connect(page_box, "map", G_CALLBACK(on_history_map), w);
    g_signal_connect(page_box, "destroy", G_CALLBACK(on_history_destroy), w);

    gui_model_add_history_observer(model, on_history_model_changed, w);

    /* Header Card */
    GtkWidget *header_card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(header_card, "card");
    gtk_box_append(GTK_BOX(header_card),
                   make_wrapped_label("Event History & Operation Audit Log", "card-title"));
    gtk_box_append(GTK_BOX(header_card),
                   make_wrapped_label("Newest-first record of scenario loads, draft commits, and resource requests (including denied, waiting, and invalid outcomes).", "card-subtitle"));

    GtkWidget *toolbar = gtk_flow_box_new();
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(toolbar), GTK_SELECTION_NONE);
    gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(toolbar), 8);
    gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(toolbar), 10);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(toolbar), 5);

    const char *filter_labels[] = {
        "All Results",
        "Granted",
        "Denied (Unsafe)",
        "Waiting (Unavailable)",
        "Invalid / Failed",
        "Loaded / Committed",
        NULL
    };
    w->dropdown_filter = gtk_drop_down_new_from_strings(filter_labels);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(w->dropdown_filter), 0);
    g_signal_connect(w->dropdown_filter, "notify::selected", G_CALLBACK(on_filter_selected), w);
    gtk_flow_box_insert(GTK_FLOW_BOX(toolbar), w->dropdown_filter, -1);

    w->btn_clear = gtk_button_new_with_label("Clear History");
    g_signal_connect(w->btn_clear, "clicked", G_CALLBACK(on_clear_clicked), w);
    gtk_flow_box_insert(GTK_FLOW_BOX(toolbar), w->btn_clear, -1);

    w->badge_count = make_badge("Showing 0 of 0", "badge-teal");
    gtk_flow_box_insert(GTK_FLOW_BOX(toolbar), w->badge_count, -1);

    char cap_buf[48];
    snprintf(cap_buf, sizeof(cap_buf), "Ring Capacity: %d", GUI_HISTORY_CAPACITY);
    w->badge_capacity = make_badge(cap_buf, "badge-muted");
    gtk_flow_box_insert(GTK_FLOW_BOX(toolbar), w->badge_capacity, -1);

    gtk_box_append(GTK_BOX(header_card), toolbar);
    gtk_box_append(GTK_BOX(page_box), header_card);

    /* Empty State Box */
    w->empty_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(w->empty_box, "empty-state-box");
    gtk_widget_set_vexpand(w->empty_box, TRUE);
    w->label_empty_title = make_wrapped_label("No Events Recorded", "empty-state-title");
    w->label_empty_subtitle = make_wrapped_label("", "empty-state-subtitle");
    gtk_box_append(GTK_BOX(w->empty_box), w->label_empty_title);
    gtk_box_append(GTK_BOX(w->empty_box), w->label_empty_subtitle);
    gtk_box_append(GTK_BOX(page_box), w->empty_box);

    /* Virtualized GtkListView Pipeline */
    w->store = g_list_store_new(history_row_item_get_type());
    w->filter = gtk_custom_filter_new(filter_match_cb, w, NULL);
    w->filter_model = gtk_filter_list_model_new(
        G_LIST_MODEL(g_object_ref(w->store)),
        GTK_FILTER(g_object_ref(w->filter)));
    w->selection = gtk_no_selection_new(G_LIST_MODEL(g_object_ref(w->filter_model)));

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
    gtk_widget_set_vexpand(w->list_scrolled, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(w->list_scrolled), w->list_view);
    gtk_box_append(GTK_BOX(page_box), w->list_scrolled);

    history_update_header_and_empty_state(w);
    g_object_set_data_full(G_OBJECT(page_box), "history_widgets", w, on_history_free);

    return page_box;
}
