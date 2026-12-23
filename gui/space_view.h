/* ResourceGuard GTK4 Request-Space Visualization Widget (M6.4.3 — 1D Spectrum).
 * Uses GtkDrawingArea + Cairo, reading solely from SpaceController (never
 * computing safety itself). Supports virtualized horizontal scrolling for up to
 * BANKER_WHY_MAX_CANDIDATES (100,000) cells while keeping widget/surface size
 * bounded to the visible viewport. */

#ifndef GUI_SPACE_VIEW_H
#define GUI_SPACE_VIEW_H

#include <gtk/gtk.h>
#include "space_controller.h"
#include <stdbool.h>
#include <stdint.h>

#define SPACE_VIEW_MIN_CELL_WIDTH 14.0

typedef struct {
    SpaceController controller;

    GtkWidget     *root;
    GtkWidget     *badge_state;
    GtkWidget     *label_status;
    GtkWidget     *legend_box;
    GtkWidget     *drawing_area;
    GtkWidget     *scrollbar;
    GtkAdjustment *hadj;
    GtkWidget     *label_readout;

    /* Interaction & virtualized draw state */
    bool     has_hover;
    int      hover_x;
    bool     has_selected;
    int      selected_x;
    int      last_visible_first;
    int      last_visible_last;
    int      last_draw_width;
    double   last_cell_width;
    uint64_t draw_count;
} SpaceView;

SpaceView *space_view_create(void);
GtkWidget *space_view_get_widget(SpaceView *sv);

/* Synchronize or refresh SpaceController from GuiModel and redraw. */
void space_view_refresh(SpaceView *sv, GuiModel *m);

/* Programmatic inspection/interaction helpers (for smoke verification & UI tests) */
bool space_view_hover_cell(SpaceView *sv, int x);
bool space_view_select_cell(SpaceView *sv, int x);
void space_view_scroll_to(SpaceView *sv, double value);
const char *space_view_get_readout_text(const SpaceView *sv);
const char *space_view_get_status_text(const SpaceView *sv);
const char *space_view_get_badge_text(const SpaceView *sv);

#endif /* GUI_SPACE_VIEW_H */
