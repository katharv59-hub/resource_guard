/* ResourceGuard GTK4 Concurrency Lab Page — header.
 * Runs multi-threaded SAFE / TOCTOU simulations asynchronously via a single GTask
 * without blocking the GTK main loop or exposing GuiModel/widgets to workers. */

#ifndef GUI_CONCURRENCY_VIEW_H
#define GUI_CONCURRENCY_VIEW_H

#include <gtk/gtk.h>
#include "model.h"
#include "lab_runner.h"

typedef struct ConcurrencyWidgets ConcurrencyWidgets;

typedef struct {
    gint                ref_count;
    ConcurrencyWidgets *widgets; /* Owned/cleared strictly on the GTK main thread */
} ConcurrencyViewToken;

struct ConcurrencyWidgets {
    GuiModel             *model;
    GtkWidget            *window;
    GtkWidget            *outer_scrolled;
    GtkWidget            *page_box;
    ConcurrencyViewToken *view_token;

    /* Status & preconditions */
    GtkWidget *badge_mode;
    GtkWidget *badge_status;
    GtkWidget *banner_prereq;
    GtkWidget *banner_error;
    GtkWidget *banner_stale;

    /* Config controls */
    GtkWidget *dropdown_mode;
    GtkWidget *check_toctou_pair;
    GtkWidget *spin_procs;
    GtkWidget *spin_reqs;
    GtkWidget *spin_seed;
    GtkWidget *spin_think_us;
    GtkWidget *spin_gap_us;
    GtkWidget *spin_release_pct;
    GtkWidget *btn_run;

    /* Editable TOCTOU pair section */
    GtkWidget *box_pair_section;
    GtkWidget *spin_pid_a;
    GtkWidget *spin_pid_b;
    GtkWidget *flow_req_a;
    GtkWidget *flow_req_b;
    GtkWidget *spin_req_a[BANKER_MAX_RES];
    GtkWidget *spin_req_b[BANKER_MAX_RES];

    /* Aggregate metrics (invalid & unsafe reported separately) */
    GtkWidget *label_total_req;
    GtkWidget *label_granted;
    GtkWidget *label_denied_unsafe;
    GtkWidget *label_denied_wait;
    GtkWidget *label_releases;
    GtkWidget *label_invalid_count;
    GtkWidget *label_unsafe_count;
    GtkWidget *label_final_state;

    /* Virtualized event list */
    GtkWidget          *empty_box;
    GtkWidget          *list_scrolled;
    GtkWidget          *list_view;
    GListStore         *store;
    GtkNoSelection     *selection;

    bool       is_running;
    bool       has_last_result;
    bool       has_shown_results;
    bool       updating_ui;
    int        configured_procs;
    int        configured_res;
    int        setup_row_count;
    int        bound_row_count;
    uint64_t   last_result_state_version;
    LabRunResult last_result_summary; /* Summary counters only (events live in store) */
};

GtkWidget *gui_page_concurrency_create(GuiModel *model, GtkWidget *window);
ConcurrencyWidgets *gui_concurrency_view_get_widgets(GtkWidget *page_widget);
int gui_concurrency_active_task_count(void);

#endif /* GUI_CONCURRENCY_VIEW_H */
