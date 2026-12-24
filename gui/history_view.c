/* ResourceGuard GTK4 Event History Page — implementation.
 * Renders the fixed-capacity 500-event GuiModel audit stream (newest first)
 * with result filtering, clear action, and responsive 8-resource wrapping. */

#if !defined(_WIN32)
#define _POSIX_C_SOURCE 200809L
#endif

#include "history_view.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

static void format_timestamp_utc(int64_t timestamp_us, char *out, size_t out_len) {
    if (!out || out_len == 0) return;
    if (timestamp_us <= 0) {
        snprintf(out, out_len, "--:--:--.--- UTC");
        return;
    }

    time_t secs = (time_t)(timestamp_us / 1000000LL);
    int ms = (int)((timestamp_us % 1000000LL) / 1000LL);
    if (ms < 0) ms = 0;

    struct tm tm_utc;
    memset(&tm_utc, 0, sizeof(tm_utc));
#if defined(_WIN32)
    struct tm *tmp = gmtime(&secs);
    if (tmp) {
        tm_utc = *tmp;
    }
#else
    gmtime_r(&secs, &tm_utc);
#endif

    snprintf(out, out_len, "%02d:%02d:%02d.%03d UTC",
             tm_utc.tm_hour, tm_utc.tm_min, tm_utc.tm_sec, ms);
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

static GtkWidget *create_event_row(const GuiHistoryEvent *ev) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_widget_add_css_class(row, "card");

    GtkWidget *top_flow = gtk_flow_box_new();
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(top_flow), GTK_SELECTION_NONE);
    gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(top_flow), 6);
    gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(top_flow), 8);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(top_flow), 6);

    char seq_buf[32];
    snprintf(seq_buf, sizeof(seq_buf), "#%lu", (unsigned long)ev->seq);
    gtk_flow_box_insert(GTK_FLOW_BOX(top_flow), make_badge(seq_buf, "badge-muted"), -1);

    char ts_buf[48];
    format_timestamp_utc(ev->timestamp_us, ts_buf, sizeof(ts_buf));
    gtk_flow_box_insert(GTK_FLOW_BOX(top_flow), make_badge(ts_buf, "badge-muted"), -1);

    gtk_flow_box_insert(GTK_FLOW_BOX(top_flow),
                        make_badge(gui_event_type_str(ev->type), "badge-teal"), -1);

    gtk_flow_box_insert(GTK_FLOW_BOX(top_flow),
                        make_badge(gui_event_result_str(ev->result),
                                   badge_class_for_result(ev->result)),
                        -1);

    char ver_buf[48];
    if (ev->version_after != ev->version_before) {
        snprintf(ver_buf, sizeof(ver_buf), "v%lu -> v%lu",
                 (unsigned long)ev->version_before,
                 (unsigned long)ev->version_after);
    } else {
        snprintf(ver_buf, sizeof(ver_buf), "v%lu (unchanged)",
                 (unsigned long)ev->version_before);
    }
    gtk_flow_box_insert(GTK_FLOW_BOX(top_flow), make_badge(ver_buf, "badge-muted"), -1);

    gtk_box_append(GTK_BOX(row), top_flow);

    char detail_buf[320];
    if (ev->type == GUI_EVENT_REQUEST) {
        char vec_buf[128];
        format_vector(ev->request, ev->res_count, vec_buf, sizeof(vec_buf));
        snprintf(detail_buf, sizeof(detail_buf),
                 "Process P%d | Request %s | Outcome: %s (%s)",
                 ev->pid, vec_buf,
                 request_result_str((RequestResult)ev->raw_result),
                 ev->detail);
    } else {
        snprintf(detail_buf, sizeof(detail_buf),
                 "%s | Outcome: %s (%s)",
                 gui_event_type_str(ev->type),
                 banker_status_str((BankerStatus)ev->raw_result),
                 ev->detail);
    }
    gtk_box_append(GTK_BOX(row), make_wrapped_label(detail_buf, "card-body"));

    return row;
}

static void clear_box_children(GtkWidget *box) {
    GtkWidget *child = gtk_widget_get_first_child(box);
    while (child) {
        GtkWidget *next = gtk_widget_get_next_sibling(child);
        gtk_box_remove(GTK_BOX(box), child);
        child = next;
    }
}

static void history_refresh(HistoryWidgets *w) {
    if (!w || !w->model) return;

    clear_box_children(w->box_rows);

    int total = gui_model_get_history_count(w->model);
    int visible = 0;

    for (int i = 0; i < total; i++) {
        GuiHistoryEvent ev;
        if (!gui_model_get_history_event(w->model, i, &ev)) continue;
        if (!event_matches_filter(&ev, w->active_filter)) continue;
        gtk_box_append(GTK_BOX(w->box_rows), create_event_row(&ev));
        visible++;
    }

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
        gtk_widget_set_visible(w->box_rows, FALSE);
    } else if (visible == 0) {
        gtk_label_set_text(GTK_LABEL(w->label_empty_title), "No Matching Events");
        gtk_label_set_text(GTK_LABEL(w->label_empty_subtitle),
                           "No recorded events match the selected result filter. Choose 'All Results' to inspect all entries.");
        gtk_widget_set_visible(w->empty_box, TRUE);
        gtk_widget_set_visible(w->box_rows, FALSE);
    } else {
        gtk_widget_set_visible(w->empty_box, FALSE);
        gtk_widget_set_visible(w->box_rows, TRUE);
    }
}

static void on_filter_selected(GObject *obj, GParamSpec *pspec, gpointer user_data) {
    (void)pspec;
    HistoryWidgets *w = (HistoryWidgets *)user_data;
    if (!w) return;
    guint sel = gtk_drop_down_get_selected(GTK_DROP_DOWN(obj));
    if (sel <= HISTORY_FILTER_SCENARIO_OR_COMMIT) {
        w->active_filter = (HistoryResultFilter)sel;
    } else {
        w->active_filter = HISTORY_FILTER_ALL;
    }
    history_refresh(w);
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
    history_refresh(w);
}

static void on_history_map(GtkWidget *widget, gpointer user_data) {
    (void)widget;
    HistoryWidgets *w = (HistoryWidgets *)user_data;
    history_refresh(w);
}

static void on_history_destroy(GtkWidget *widget, gpointer user_data) {
    (void)widget;
    HistoryWidgets *w = (HistoryWidgets *)user_data;
    if (w && w->model) {
        gui_model_remove_history_observer(w->model, on_history_model_changed, w);
        w->model = NULL;
    }
}

static void on_history_free(gpointer data) {
    HistoryWidgets *w = (HistoryWidgets *)data;
    if (w) {
        if (w->model) {
            gui_model_remove_history_observer(w->model, on_history_model_changed, w);
            w->model = NULL;
        }
        g_free(w);
    }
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

    GtkWidget *page_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_widget_add_css_class(page_box, "page-container");

    g_signal_connect(page_box, "map", G_CALLBACK(on_history_map), w);
    g_signal_connect(page_box, "destroy", G_CALLBACK(on_history_destroy), w);
    g_object_set_data(G_OBJECT(page_box), "history_widgets", w);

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
    w->label_empty_title = make_wrapped_label("No Events Recorded", "empty-state-title");
    w->label_empty_subtitle = make_wrapped_label("", "empty-state-subtitle");
    gtk_box_append(GTK_BOX(w->empty_box), w->label_empty_title);
    gtk_box_append(GTK_BOX(w->empty_box), w->label_empty_subtitle);
    gtk_box_append(GTK_BOX(page_box), w->empty_box);

    /* Event List Container */
    w->box_rows = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_box_append(GTK_BOX(page_box), w->box_rows);

    GtkWidget *scrolled = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scrolled),
                                   GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scrolled), page_box);

    history_refresh(w);
    g_object_set_data_full(G_OBJECT(scrolled), "history_widgets", w, on_history_free);

    return scrolled;
}
