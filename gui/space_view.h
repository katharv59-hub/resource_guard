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

#define SPACE_VIEW_MIN_CELL_WIDTH     14.0
#define SPACE_VIEW_MIN_CELL_WIDTH_2D  18.0
#define SPACE_VIEW_MIN_CELL_HEIGHT_2D 18.0

typedef struct {
    SpaceController controller;

    GtkWidget     *root;
    GtkWidget     *badge_state;
    GtkWidget     *label_status;
    GtkWidget     *legend_box;
    GtkWidget     *chip_comp_max;
    GtkWidget     *canvas_grid;
    GtkWidget     *drawing_area;
    GtkWidget     *scrollbar;
    GtkWidget     *vscrollbar;
    GtkAdjustment *hadj;
    GtkAdjustment *vadj;
    GtkWidget     *slice_controls_box;
    GtkWidget     *dropdown_axis_x;
    GtkWidget     *dropdown_axis_y;
    GtkWidget     *label_pinned_summary;
    GtkWidget     *pins_row;
    GtkWidget     *pin_wraps[BANKER_MAX_RES];
    GtkWidget     *pin_labels[BANKER_MAX_RES];
    GtkWidget     *pin_spins[BANKER_MAX_RES];
    GtkWidget     *out_of_slice_box;
    GtkWidget     *row_oos_rejected;
    GtkWidget     *lbl_oos_rejected;
    GtkWidget     *btn_jump_rejected;
    GtkWidget     *row_oos_nearest;
    GtkWidget     *lbl_oos_nearest;
    GtkWidget     *btn_jump_nearest;
    GtkWidget     *row_oos_comp_max;
    GtkWidget     *lbl_oos_comp_max;
    GtkWidget     *btn_jump_comp_max;
    GtkWidget     *label_readout;

    /* Interaction & virtualized draw state */
    bool     updating_slice_controls;
    int      configured_dim_count;
    bool     has_hover;
    int      hover_x;
    int      hover_y;
    bool     has_selected;
    int      selected_x;
    int      selected_y;
    bool     pending_2d_origin_scroll;
    int      last_visible_first;
    int      last_visible_last;
    int      last_visible_first_y;
    int      last_visible_last_y;
    int      last_draw_width;
    int      last_draw_height;
    double   last_cell_width;
    double   last_cell_height;
    uint64_t draw_count;
    uint64_t last_draw_us;
} SpaceView;

SpaceView *space_view_create(void);
GtkWidget *space_view_get_widget(SpaceView *sv);

/* Synchronize or refresh SpaceController from GuiModel and redraw. */
void space_view_refresh(SpaceView *sv, GuiModel *m);

/* Programmatic inspection/interaction helpers (for smoke verification & UI tests) */
bool space_view_hover_cell(SpaceView *sv, int x);
bool space_view_select_cell(SpaceView *sv, int x);
void space_view_scroll_to(SpaceView *sv, double value);
bool space_view_hover_cell_2d(SpaceView *sv, int x, int y);
bool space_view_select_cell_2d(SpaceView *sv, int x, int y);
void space_view_scroll_to_2d(SpaceView *sv, double hx, double vy);
bool space_view_set_axes(SpaceView *sv, int axis_x, int axis_y);
bool space_view_set_pin(SpaceView *sv, int resource, int value);
bool space_view_jump_to_rejected(SpaceView *sv);
bool space_view_jump_to_nearest(SpaceView *sv);
bool space_view_jump_to_comp_max(SpaceView *sv);
const char *space_view_get_pinned_summary(const SpaceView *sv);
const char *space_view_get_readout_text(const SpaceView *sv);
const char *space_view_get_status_text(const SpaceView *sv);
const char *space_view_get_badge_text(const SpaceView *sv);

#endif /* GUI_SPACE_VIEW_H */
