/* ResourceGuard GTK4 Request-Space Visualization Widget — implementation.
 * M6.4.3: 1D candidate spectrum with virtualized viewport scrolling (up to
 * 100,000 cells), non-color visual encodings (hatching + markers + legend),
 * hover/click readout, historical labeling, and clear empty/oversized/2D+ states. */

#include "space_view.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define SPACE_VIEW_PAD_X      16.0
#define SPACE_VIEW_TOP_Y      28.0
#define SPACE_VIEW_CELL_H     54.0
#define SPACE_VIEW_CANVAS_H  112

static void compute_1d_geometry(const SpaceView *sv,
                                int total_cells,
                                int widget_w,
                                double *out_plot_x,
                                double *out_plot_w,
                                double *out_cell_w,
                                double *out_scroll_x) {
    double plot_x = SPACE_VIEW_PAD_X;
    double plot_w = (double)widget_w - 2.0 * SPACE_VIEW_PAD_X;
    if (plot_w < 1.0) plot_w = 1.0;

    double cell_w = SPACE_VIEW_MIN_CELL_WIDTH;
    if (total_cells > 0) {
        double fit_w = plot_w / (double)total_cells;
        if (fit_w > SPACE_VIEW_MIN_CELL_WIDTH) {
            cell_w = fit_w;
            if (cell_w > 72.0) cell_w = 72.0;
        }
    }

    double virtual_w = (total_cells > 0) ? ((double)total_cells * cell_w) : plot_w;
    double max_scroll = virtual_w - plot_w;
    if (max_scroll < 0.0) max_scroll = 0.0;

    double scroll_x = sv && sv->hadj ? gtk_adjustment_get_value(sv->hadj) : 0.0;
    if (scroll_x < 0.0) scroll_x = 0.0;
    if (scroll_x > max_scroll) scroll_x = max_scroll;

    if (out_plot_x)   *out_plot_x   = plot_x;
    if (out_plot_w)   *out_plot_w   = plot_w;
    if (out_cell_w)   *out_cell_w   = cell_w;
    if (out_scroll_x) *out_scroll_x = scroll_x;
}

static void update_adjustment(SpaceView *sv, int widget_w) {
    if (!sv || !sv->hadj || !sv->scrollbar) return;

    if (!space_controller_has_data(&sv->controller) ||
        space_controller_get_dimension_count(&sv->controller) != 1) {
        gtk_widget_set_visible(sv->scrollbar, FALSE);
        gtk_adjustment_configure(sv->hadj, 0.0, 0.0, 1.0, 1.0, 1.0, 1.0);
        return;
    }

    SpaceView1D view;
    if (!space_controller_get_1d_view(&sv->controller, &view) || view.width <= 0) {
        gtk_widget_set_visible(sv->scrollbar, FALSE);
        return;
    }

    double plot_w = 0.0, cell_w = SPACE_VIEW_MIN_CELL_WIDTH;
    compute_1d_geometry(sv, view.width, widget_w > 0 ? widget_w : 640,
                        NULL, &plot_w, &cell_w, NULL);

    double virtual_w = (double)view.width * cell_w;
    bool needs_scroll = (virtual_w > plot_w + 0.5);
    gtk_widget_set_visible(sv->scrollbar, needs_scroll);

    double cur = gtk_adjustment_get_value(sv->hadj);
    double max_val = virtual_w - plot_w;
    if (max_val < 0.0) max_val = 0.0;
    if (cur > max_val) cur = max_val;
    if (cur < 0.0) cur = 0.0;

    gtk_adjustment_configure(sv->hadj,
                             cur,
                             0.0,
                             virtual_w > plot_w ? virtual_w : plot_w,
                             cell_w,
                             plot_w * 0.85,
                             plot_w);
}

static void format_cell_desc(const SpaceView *sv,
                             const SpaceView1D *view,
                             int x,
                             const char *prefix,
                             char *out,
                             size_t out_len) {
    if (!sv || !view || !out || out_len == 0) return;
    bool is_safe = false;
    if (!space_controller_is_1d_cell_safe(&sv->controller, x, &is_safe)) {
        snprintf(out, out_len, "%s: out of range", prefix);
        return;
    }

    char tags[128] = {0};
    size_t pos = 0;
    if (view->rejected_in_view && x == view->rejected_x) {
        int n = snprintf(tags + pos, sizeof(tags) - pos, "%sRejected", pos > 0 ? ", " : "");
        if (n > 0) pos += (size_t)n;
    }
    if (view->nearest_safe_in_view && x == view->nearest_safe_x) {
        int n = snprintf(tags + pos, sizeof(tags) - pos, "%sNearest Safe", pos > 0 ? ", " : "");
        if (n > 0) pos += (size_t)n;
    }
    if (view->comp_max_in_view && x == view->comp_max_x) {
        int n = snprintf(tags + pos, sizeof(tags) - pos, "%sComp. Max (%s)",
                         pos > 0 ? ", " : "",
                         view->comp_max_is_safe ? "Safe" : "Unsafe");
        if (n > 0) pos += (size_t)n;
    }

    if (pos > 0) {
        snprintf(out, out_len, "%s: req=[%d] %s [%s]",
                 prefix, x, is_safe ? "SAFE" : "UNSAFE", tags);
    } else {
        snprintf(out, out_len, "%s: req=[%d] %s",
                 prefix, x, is_safe ? "SAFE" : "UNSAFE");
    }
}

static void update_readout_label(SpaceView *sv) {
    if (!sv || !sv->label_readout) return;

    if (!space_controller_has_data(&sv->controller) ||
        space_controller_get_dimension_count(&sv->controller) != 1) {
        gtk_label_set_text(GTK_LABEL(sv->label_readout), "");
        return;
    }

    SpaceView1D view;
    if (!space_controller_get_1d_view(&sv->controller, &view)) {
        gtk_label_set_text(GTK_LABEL(sv->label_readout), "");
        return;
    }

    char hover_buf[192] = {0};
    char sel_buf[192] = {0};
    if (sv->has_hover && sv->hover_x >= 0 && sv->hover_x < view.width) {
        format_cell_desc(sv, &view, sv->hover_x, "Hover", hover_buf, sizeof(hover_buf));
    }
    if (sv->has_selected && sv->selected_x >= 0 && sv->selected_x < view.width) {
        format_cell_desc(sv, &view, sv->selected_x, "Selected", sel_buf, sizeof(sel_buf));
    }

    char combined[420];
    if (hover_buf[0] != '\0' && sel_buf[0] != '\0') {
        snprintf(combined, sizeof(combined), "%s   |   %s", sel_buf, hover_buf);
    } else if (sel_buf[0] != '\0') {
        snprintf(combined, sizeof(combined), "%s   |   Hover any cell to inspect", sel_buf);
    } else if (hover_buf[0] != '\0') {
        snprintf(combined, sizeof(combined), "%s   |   Click a cell to select", hover_buf);
    } else {
        snprintf(combined, sizeof(combined),
                 "Showing %d candidates (0..%d). Hover or click a cell to inspect value and safety.",
                 view.width, view.max_x);
    }
    gtk_label_set_text(GTK_LABEL(sv->label_readout), combined);
}

static void draw_centered_notice(cairo_t *cr, int width, int height,
                                 const char *title, const char *detail,
                                 double r, double g, double b) {
    cairo_set_source_rgba(cr, 0.059, 0.078, 0.110, 1.0); /* #0f141c */
    cairo_rectangle(cr, 0, 0, width, height);
    cairo_fill(cr);

    cairo_set_source_rgba(cr, r, g, b, 0.45);
    cairo_set_line_width(cr, 1.0);
    cairo_rectangle(cr, 8.5, 8.5, width - 17.0, height - 17.0);
    cairo_stroke(cr);

    cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 13.0);
    cairo_text_extents_t ext;
    cairo_text_extents(cr, title, &ext);
    cairo_set_source_rgba(cr, r, g, b, 0.95);
    cairo_move_to(cr, (width - ext.width) * 0.5 - ext.x_bearing, height * 0.45);
    cairo_show_text(cr, title);

    if (detail && detail[0] != '\0') {
        cairo_select_font_face(cr, "Sans", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
        cairo_set_font_size(cr, 11.5);
        cairo_text_extents(cr, detail, &ext);
        cairo_set_source_rgba(cr, 0.580, 0.639, 0.722, 1.0); /* #94a3b8 */
        cairo_move_to(cr, (width - ext.width) * 0.5 - ext.x_bearing, height * 0.68);
        cairo_show_text(cr, detail);
    }
}

static void draw_marker_badge(cairo_t *cr, double cx, double y,
                              const char *letter, double r, double g, double b,
                              int shape_kind) {
    /* shape_kind: 0 = triangle/cross (Rejected), 1 = diamond (Nearest), 2 = circle (CompMax) */
    cairo_save(cr);
    cairo_set_source_rgba(cr, r, g, b, 1.0);
    cairo_set_line_width(cr, 1.5);

    if (shape_kind == 0) {
        cairo_move_to(cr, cx, y + 6.0);
        cairo_line_to(cr, cx - 5.0, y - 3.0);
        cairo_line_to(cr, cx + 5.0, y - 3.0);
        cairo_close_path(cr);
        cairo_fill(cr);
    } else if (shape_kind == 1) {
        cairo_move_to(cr, cx, y - 5.0);
        cairo_line_to(cr, cx + 5.0, y);
        cairo_line_to(cr, cx, y + 5.0);
        cairo_line_to(cr, cx - 5.0, y);
        cairo_close_path(cr);
        cairo_fill(cr);
    } else {
        cairo_arc(cr, cx, y, 4.5, 0.0, 2.0 * M_PI);
        cairo_fill(cr);
    }

    cairo_select_font_face(cr, "Monospace", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 10.0);
    cairo_text_extents_t ext;
    cairo_text_extents(cr, letter, &ext);
    cairo_move_to(cr, cx - ext.width * 0.5 - ext.x_bearing, y - 8.0);
    cairo_show_text(cr, letter);
    cairo_restore(cr);
}

static void space_view_on_draw(GtkDrawingArea *area,
                               cairo_t        *cr,
                               int             width,
                               int             height,
                               gpointer        user_data) {
    (void)area;
    SpaceView *sv = (SpaceView *)user_data;
    if (!sv || !cr || width <= 0 || height <= 0) return;

    sv->draw_count++;
    sv->last_draw_width = width;
    sv->last_visible_first = -1;
    sv->last_visible_last = -1;

    /* 1. Non-data / error / 2D+ placeholder states */
    if (!space_controller_has_data(&sv->controller)) {
        if (space_controller_get_engine_status(&sv->controller) == WHY_ERR_SEARCH_SPACE_TOO_LARGE) {
            draw_centered_notice(cr, width, height,
                                 "Search Space Exceeds 100,000-Candidate Limit",
                                 "Partial or heuristic visualization is omitted.",
                                 0.984, 0.443, 0.522); /* #fb7185 */
        } else {
            draw_centered_notice(cr, width, height,
                                 "No Request-Space Data",
                                 "Submit an unsafe request to capture candidate-space diagnostics.",
                                 0.580, 0.639, 0.722); /* #94a3b8 */
        }
        return;
    }

    int dim_count = space_controller_get_dimension_count(&sv->controller);
    if (dim_count != 1) {
        char detail[96];
        snprintf(detail, sizeof(detail),
                 "Active rejection has %d resources (1D spectrum only in M6.4.3).", dim_count);
        draw_centered_notice(cr, width, height,
                             "2D/3D+ view not implemented yet",
                             detail,
                             0.220, 0.741, 0.973); /* #38bdf8 */
        return;
    }

    SpaceView1D view;
    if (!space_controller_get_1d_view(&sv->controller, &view) || view.width <= 0) {
        draw_centered_notice(cr, width, height,
                             "No 1D View Available",
                             "",
                             0.580, 0.639, 0.722);
        return;
    }

    double plot_x = 0.0, plot_w = 1.0, cell_w = SPACE_VIEW_MIN_CELL_WIDTH, scroll_x = 0.0;
    compute_1d_geometry(sv, view.width, width, &plot_x, &plot_w, &cell_w, &scroll_x);
    sv->last_cell_width = cell_w;

    /* Canvas background (#0f141c) */
    cairo_set_source_rgba(cr, 0.059, 0.078, 0.110, 1.0);
    cairo_rectangle(cr, 0, 0, width, height);
    cairo_fill(cr);

    /* Historical subtle top tint border */
    if (space_controller_is_historical(&sv->controller)) {
        cairo_set_source_rgba(cr, 0.961, 0.620, 0.043, 0.55); /* #f59e0b */
        cairo_set_line_width(cr, 2.0);
        cairo_rectangle(cr, 1.0, 1.0, width - 2.0, height - 2.0);
        cairo_stroke(cr);
    }

    /* Clip cells to plot viewport so partial edge cells never bleed into margins */
    cairo_save(cr);
    cairo_rectangle(cr, plot_x, 0.0, plot_w, (double)height);
    cairo_clip(cr);

    int first_cell = (int)floor(scroll_x / cell_w);
    if (first_cell < 0) first_cell = 0;
    int last_cell = (int)ceil((scroll_x + plot_w) / cell_w);
    if (last_cell >= view.width) last_cell = view.width - 1;

    sv->last_visible_first = first_cell;
    sv->last_visible_last = last_cell;

    /* Draw ONLY visible cells */
    for (int x = first_cell; x <= last_cell; x++) {
        bool is_safe = false;
        if (!space_controller_is_1d_cell_safe(&sv->controller, x, &is_safe)) {
            continue;
        }

        double rx = plot_x + ((double)x * cell_w) - scroll_x;
        double ry = SPACE_VIEW_TOP_Y;
        double rw = cell_w - 1.5;
        if (rw < 4.0) rw = cell_w;
        double rh = SPACE_VIEW_CELL_H;

        /* Cell body fill */
        if (is_safe) {
            cairo_set_source_rgba(cr, 0.024, 0.373, 0.275, 0.85); /* dark emerald */
        } else {
            cairo_set_source_rgba(cr, 0.340, 0.075, 0.145, 0.90); /* dark rose */
        }
        cairo_rectangle(cr, rx, ry, rw, rh);
        cairo_fill(cr);

        /* Non-color pattern: unsafe cells get diagonal hatching; safe cells get top solid bar */
        if (!is_safe) {
            cairo_save(cr);
            cairo_rectangle(cr, rx, ry, rw, rh);
            cairo_clip(cr);
            cairo_set_source_rgba(cr, 0.984, 0.443, 0.522, 0.45);
            cairo_set_line_width(cr, 1.0);
            for (double hx = rx - rh; hx < rx + rw + rh; hx += 6.0) {
                cairo_move_to(cr, hx, ry + rh);
                cairo_line_to(cr, hx + rh * 0.65, ry);
            }
            cairo_stroke(cr);
            cairo_restore(cr);
        } else {
            cairo_set_source_rgba(cr, 0.024, 0.839, 0.627, 0.95); /* #06d6a0 */
            cairo_rectangle(cr, rx, ry, rw, 4.0);
            cairo_fill(cr);
        }

        /* Cell border */
        if (is_safe) {
            cairo_set_source_rgba(cr, 0.024, 0.839, 0.627, 0.70);
        } else {
            cairo_set_source_rgba(cr, 0.984, 0.443, 0.522, 0.75);
        }
        cairo_set_line_width(cr, 1.0);
        cairo_rectangle(cr, rx + 0.5, ry + 0.5, rw - 1.0, rh - 1.0);
        cairo_stroke(cr);

        /* Non-color glyph + value label when width allows */
        if (rw >= 24.0) {
            char val_str[24];
            snprintf(val_str, sizeof(val_str), "%d", x);
            cairo_select_font_face(cr, "Monospace", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
            cairo_set_font_size(cr, 11.0);
            cairo_text_extents_t ext;
            cairo_text_extents(cr, val_str, &ext);
            cairo_set_source_rgba(cr, 0.945, 0.961, 0.976, 0.95);
            cairo_move_to(cr, rx + (rw - ext.width) * 0.5 - ext.x_bearing,
                          ry + rh * 0.50);
            cairo_show_text(cr, val_str);

            const char *tag = is_safe ? "OK" : "NO";
            cairo_set_font_size(cr, 9.0);
            cairo_text_extents(cr, tag, &ext);
            cairo_set_source_rgba(cr, 0.80, 0.85, 0.90, 0.85);
            cairo_move_to(cr, rx + (rw - ext.width) * 0.5 - ext.x_bearing,
                          ry + rh * 0.78);
            cairo_show_text(cr, tag);
        }

        /* Distinct markers above/below cells (shape + letter, not color alone) */
        double cx = rx + rw * 0.5;
        if (view.rejected_in_view && x == view.rejected_x) {
            cairo_set_source_rgba(cr, 0.961, 0.620, 0.043, 1.0); /* #f59e0b */
            cairo_set_line_width(cr, 2.5);
            cairo_rectangle(cr, rx + 1.5, ry + 1.5, rw - 3.0, rh - 3.0);
            cairo_stroke(cr);
            draw_marker_badge(cr, cx, ry - 9.0, "R", 0.961, 0.620, 0.043, 0);
        }
        if (view.nearest_safe_in_view && x == view.nearest_safe_x) {
            double nx = cx - ((view.comp_max_in_view && x == view.comp_max_x) ? 7.0 : 0.0);
            draw_marker_badge(cr, nx, ry - 9.0, "N", 0.220, 0.741, 0.973, 1); /* #38bdf8 */
        }
        if (view.comp_max_in_view && x == view.comp_max_x) {
            double mx = cx + ((view.nearest_safe_in_view && x == view.nearest_safe_x) ? 7.0 : 0.0);
            /* Bottom marker M; dashed/unfilled ring vs solid if unsafe vs safe */
            cairo_set_source_rgba(cr, 0.753, 0.518, 0.988, 1.0); /* #c084fc */
            if (view.comp_max_is_safe) {
                cairo_arc(cr, mx, ry + rh + 10.0, 4.5, 0.0, 2.0 * M_PI);
                cairo_fill(cr);
            } else {
                cairo_set_line_width(cr, 1.8);
                cairo_arc(cr, mx, ry + rh + 10.0, 4.5, 0.0, 2.0 * M_PI);
                cairo_stroke(cr);
            }
            cairo_select_font_face(cr, "Monospace", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
            cairo_set_font_size(cr, 10.0);
            cairo_move_to(cr, mx + 7.0, ry + rh + 13.5);
            cairo_show_text(cr, view.comp_max_is_safe ? "M" : "M!");
        }

        /* Hover / click selection highlight */
        if (sv->has_selected && x == sv->selected_x) {
            cairo_set_source_rgba(cr, 0.973, 0.980, 0.988, 1.0); /* #f8fafc */
            cairo_set_line_width(cr, 2.0);
            cairo_rectangle(cr, rx + 1.0, ry + 1.0, rw - 2.0, rh - 2.0);
            cairo_stroke(cr);
        } else if (sv->has_hover && x == sv->hover_x) {
            cairo_set_source_rgba(cr, 0.220, 0.741, 0.973, 0.95);
            cairo_set_line_width(cr, 2.0);
            cairo_rectangle(cr, rx + 1.0, ry + 1.0, rw - 2.0, rh - 2.0);
            cairo_stroke(cr);
        }
    }

    cairo_restore(cr);

    /* Axis range footer labels */
    char range_buf[64];
    cairo_select_font_face(cr, "Monospace", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 10.5);
    cairo_set_source_rgba(cr, 0.580, 0.639, 0.722, 1.0);
    snprintf(range_buf, sizeof(range_buf), "Visible: [%d .. %d] / [0 .. %d]",
             first_cell, last_cell, view.max_x);
    cairo_move_to(cr, plot_x, (double)height - 6.0);
    cairo_show_text(cr, range_buf);
}

static int hit_test_1d_cell(const SpaceView *sv, double px) {
    if (!sv || !space_controller_has_data(&sv->controller) ||
        space_controller_get_dimension_count(&sv->controller) != 1) {
        return -1;
    }
    SpaceView1D view;
    if (!space_controller_get_1d_view(&sv->controller, &view) || view.width <= 0) {
        return -1;
    }
    int widget_w = gtk_widget_get_width(sv->drawing_area);
    if (widget_w <= 0) widget_w = sv->last_draw_width;
    if (widget_w <= 0) return -1;

    double plot_x = 0.0, plot_w = 1.0, cell_w = SPACE_VIEW_MIN_CELL_WIDTH, scroll_x = 0.0;
    compute_1d_geometry(sv, view.width, widget_w, &plot_x, &plot_w, &cell_w, &scroll_x);

    if (px < plot_x || px >= plot_x + plot_w) {
        return -1;
    }
    int cell = (int)floor((scroll_x + (px - plot_x)) / cell_w);
    if (cell < 0 || cell >= view.width) {
        return -1;
    }
    return cell;
}

static void on_motion(GtkEventControllerMotion *ctrl, double x, double y, gpointer user_data) {
    (void)ctrl;
    (void)y;
    SpaceView *sv = (SpaceView *)user_data;
    if (!sv) return;
    int cell = hit_test_1d_cell(sv, x);
    if (cell >= 0) {
        if (!sv->has_hover || sv->hover_x != cell) {
            sv->has_hover = true;
            sv->hover_x = cell;
            update_readout_label(sv);
            gtk_widget_queue_draw(sv->drawing_area);
        }
    } else if (sv->has_hover) {
        sv->has_hover = false;
        update_readout_label(sv);
        gtk_widget_queue_draw(sv->drawing_area);
    }
}

static void on_leave(GtkEventControllerMotion *ctrl, gpointer user_data) {
    (void)ctrl;
    SpaceView *sv = (SpaceView *)user_data;
    if (!sv || !sv->has_hover) return;
    sv->has_hover = false;
    update_readout_label(sv);
    gtk_widget_queue_draw(sv->drawing_area);
}

static void on_click_pressed(GtkGestureClick *gesture, int n_press, double x, double y, gpointer user_data) {
    (void)gesture;
    (void)n_press;
    (void)y;
    SpaceView *sv = (SpaceView *)user_data;
    if (!sv) return;
    int cell = hit_test_1d_cell(sv, x);
    if (cell >= 0) {
        sv->has_selected = true;
        sv->selected_x = cell;
        update_readout_label(sv);
        gtk_widget_queue_draw(sv->drawing_area);
    }
}

static gboolean on_scroll(GtkEventControllerScroll *ctrl, double dx, double dy, gpointer user_data) {
    (void)ctrl;
    SpaceView *sv = (SpaceView *)user_data;
    if (!sv || !sv->hadj || !gtk_widget_get_visible(sv->scrollbar)) {
        return FALSE;
    }
    double delta = (fabs(dx) > fabs(dy)) ? dx : dy;
    double step = gtk_adjustment_get_step_increment(sv->hadj) * 3.0;
    double cur = gtk_adjustment_get_value(sv->hadj);
    double upper = gtk_adjustment_get_upper(sv->hadj) - gtk_adjustment_get_page_size(sv->hadj);
    if (upper < 0.0) upper = 0.0;
    double next = cur + delta * step;
    if (next < 0.0) next = 0.0;
    if (next > upper) next = upper;
    gtk_adjustment_set_value(sv->hadj, next);
    return TRUE;
}

static void on_hadj_changed(GtkAdjustment *adj, gpointer user_data) {
    (void)adj;
    SpaceView *sv = (SpaceView *)user_data;
    if (sv && sv->drawing_area) {
        gtk_widget_queue_draw(sv->drawing_area);
    }
}

static void on_drawing_area_resize(GtkDrawingArea *area, int width, int height, gpointer user_data) {
    (void)area;
    (void)height;
    SpaceView *sv = (SpaceView *)user_data;
    if (sv) {
        update_adjustment(sv, width);
    }
}

static void on_space_view_free(gpointer data) {
    SpaceView *sv = (SpaceView *)data;
    if (sv) {
        space_controller_destroy(&sv->controller);
        g_free(sv);
    }
}

static GtkWidget *make_legend_chip(const char *text, const char *css_class) {
    GtkWidget *lbl = gtk_label_new(text);
    gtk_widget_add_css_class(lbl, "badge");
    if (css_class) {
        gtk_widget_add_css_class(lbl, css_class);
    }
    return lbl;
}

SpaceView *space_view_create(void) {
    SpaceView *sv = g_new0(SpaceView, 1);
    space_controller_init(&sv->controller);

    sv->root = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_add_css_class(sv->root, "card");
    g_object_set_data_full(G_OBJECT(sv->root), "space_view", sv, on_space_view_free);

    /* Header row: title + state badge */
    GtkWidget *header_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *title_col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
    gtk_widget_set_hexpand(title_col, TRUE);

    GtkWidget *lbl_title = gtk_label_new("Candidate Request-Space Visualization");
    gtk_widget_add_css_class(lbl_title, "card-title");
    gtk_label_set_xalign(GTK_LABEL(lbl_title), 0.0f);

    sv->label_status = gtk_label_new("No request-space diagnostic data available.");
    gtk_widget_add_css_class(sv->label_status, "card-subtitle");
    gtk_label_set_wrap(GTK_LABEL(sv->label_status), TRUE);
    gtk_label_set_xalign(GTK_LABEL(sv->label_status), 0.0f);

    gtk_box_append(GTK_BOX(title_col), lbl_title);
    gtk_box_append(GTK_BOX(title_col), sv->label_status);

    sv->badge_state = gtk_label_new("NO DATA");
    gtk_widget_add_css_class(sv->badge_state, "badge");
    gtk_widget_add_css_class(sv->badge_state, "badge-muted");
    gtk_widget_set_valign(sv->badge_state, GTK_ALIGN_START);

    gtk_box_append(GTK_BOX(header_row), title_col);
    gtk_box_append(GTK_BOX(header_row), sv->badge_state);
    gtk_box_append(GTK_BOX(sv->root), header_row);

    /* Non-color + color legend */
    sv->legend_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_append(GTK_BOX(sv->legend_box), make_legend_chip("[OK] Solid = Safe", "badge-emerald"));
    gtk_box_append(GTK_BOX(sv->legend_box), make_legend_chip("[NO] Hatched = Unsafe", "badge-rose"));
    gtk_box_append(GTK_BOX(sv->legend_box), make_legend_chip("R ▼ = Rejected", "badge-amber"));
    gtk_box_append(GTK_BOX(sv->legend_box), make_legend_chip("N ◆ = Nearest Safe", "badge-teal"));
    gtk_box_append(GTK_BOX(sv->legend_box), make_legend_chip("M ● = Comp. Max", "badge-muted"));
    gtk_widget_set_visible(sv->legend_box, FALSE);
    gtk_box_append(GTK_BOX(sv->root), sv->legend_box);

    /* Viewport-bounded DrawingArea */
    sv->drawing_area = gtk_drawing_area_new();
    gtk_widget_set_hexpand(sv->drawing_area, TRUE);
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(sv->drawing_area), SPACE_VIEW_CANVAS_H);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(sv->drawing_area), space_view_on_draw, sv, NULL);
    gtk_drawing_area_set_resize_func(GTK_DRAWING_AREA(sv->drawing_area), on_drawing_area_resize, sv, NULL);

    GtkEventController *motion = gtk_event_controller_motion_new();
    g_signal_connect(motion, "motion", G_CALLBACK(on_motion), sv);
    g_signal_connect(motion, "leave", G_CALLBACK(on_leave), sv);
    gtk_widget_add_controller(sv->drawing_area, motion);

    GtkGesture *click = gtk_gesture_click_new();
    g_signal_connect(click, "pressed", G_CALLBACK(on_click_pressed), sv);
    gtk_widget_add_controller(sv->drawing_area, GTK_EVENT_CONTROLLER(click));

    GtkEventController *scroll = gtk_event_controller_scroll_new(
        GTK_EVENT_CONTROLLER_SCROLL_HORIZONTAL | GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);
    g_signal_connect(scroll, "scroll", G_CALLBACK(on_scroll), sv);
    gtk_widget_add_controller(sv->drawing_area, scroll);

    gtk_box_append(GTK_BOX(sv->root), sv->drawing_area);

    /* Virtualized horizontal scrollbar */
    sv->hadj = gtk_adjustment_new(0.0, 0.0, 1.0, 1.0, 1.0, 1.0);
    g_signal_connect(sv->hadj, "value-changed", G_CALLBACK(on_hadj_changed), sv);
    sv->scrollbar = gtk_scrollbar_new(GTK_ORIENTATION_HORIZONTAL, sv->hadj);
    gtk_widget_set_visible(sv->scrollbar, FALSE);
    gtk_box_append(GTK_BOX(sv->root), sv->scrollbar);

    /* Hover / Click readout */
    sv->label_readout = gtk_label_new("");
    gtk_widget_add_css_class(sv->label_readout, "mono-text");
    gtk_label_set_wrap(GTK_LABEL(sv->label_readout), TRUE);
    gtk_label_set_xalign(GTK_LABEL(sv->label_readout), 0.0f);
    gtk_widget_set_visible(sv->label_readout, FALSE);
    gtk_box_append(GTK_BOX(sv->root), sv->label_readout);

    return sv;
}

GtkWidget *space_view_get_widget(SpaceView *sv) {
    return sv ? sv->root : NULL;
}

static void set_badge_style(GtkWidget *badge, const char *text, const char *active_class) {
    gtk_label_set_text(GTK_LABEL(badge), text);
    gtk_widget_remove_css_class(badge, "badge-emerald");
    gtk_widget_remove_css_class(badge, "badge-amber");
    gtk_widget_remove_css_class(badge, "badge-rose");
    gtk_widget_remove_css_class(badge, "badge-teal");
    gtk_widget_remove_css_class(badge, "badge-muted");
    if (active_class) {
        gtk_widget_add_css_class(badge, active_class);
    }
}

void space_view_refresh(SpaceView *sv, GuiModel *m) {
    if (!sv) return;

    if (!m || !m->is_loaded || !gui_model_has_why_not(m)) {
        space_controller_clear(&sv->controller);
        sv->has_hover = false;
        sv->has_selected = false;
        set_badge_style(sv->badge_state, "NO DATA", "badge-muted");
        gtk_label_set_text(GTK_LABEL(sv->label_status), "No request-space diagnostic data available.");
        gtk_widget_set_visible(sv->legend_box, FALSE);
        gtk_widget_set_visible(sv->label_readout, FALSE);
        update_adjustment(sv, gtk_widget_get_width(sv->drawing_area));
        gtk_widget_queue_draw(sv->drawing_area);
        return;
    }

    if (!space_controller_sync_model_state(&sv->controller, m)) {
        sv->has_hover = false;
        sv->has_selected = false;
        space_controller_refresh(&sv->controller, m);
        gtk_adjustment_set_value(sv->hadj, 0.0);
    }

    if (!space_controller_has_data(&sv->controller)) {
        sv->has_hover = false;
        sv->has_selected = false;
        if (space_controller_get_engine_status(&sv->controller) == WHY_ERR_SEARCH_SPACE_TOO_LARGE) {
            set_badge_style(sv->badge_state, "OVERSIZED (>100k)", "badge-rose");
            gtk_label_set_text(GTK_LABEL(sv->label_status),
                               "Candidate search space exceeds the 100,000-vector limit. Partial results are omitted.");
        } else {
            set_badge_style(sv->badge_state, "NO DATA", "badge-muted");
            gtk_label_set_text(GTK_LABEL(sv->label_status),
                               "Request-space data unavailable.");
        }
        gtk_widget_set_visible(sv->legend_box, FALSE);
        gtk_widget_set_visible(sv->label_readout, FALSE);
        update_adjustment(sv, gtk_widget_get_width(sv->drawing_area));
        gtk_widget_queue_draw(sv->drawing_area);
        return;
    }

    int dim_count = space_controller_get_dimension_count(&sv->controller);
    bool historical = space_controller_is_historical(&sv->controller);

    if (dim_count == 1) {
        if (historical) {
            set_badge_style(sv->badge_state, "1D SPECTRUM (HISTORICAL)", "badge-amber");
            gtk_label_set_text(GTK_LABEL(sv->label_status),
                               "Historical snapshot: system state changed since rejection. Showing 1-resource spectrum.");
        } else {
            set_badge_style(sv->badge_state, "1D SPECTRUM", "badge-emerald");
            gtk_label_set_text(GTK_LABEL(sv->label_status),
                               "1-resource candidate request spectrum (0 .. bound). Hover or click a cell to inspect.");
        }
        gtk_widget_set_visible(sv->legend_box, TRUE);
        gtk_widget_set_visible(sv->label_readout, TRUE);
        update_readout_label(sv);
    } else {
        char msg[256];
        if (historical) {
            set_badge_style(sv->badge_state, "2D/3D+ (HISTORICAL)", "badge-amber");
            snprintf(msg, sizeof(msg),
                     "Historical snapshot (%d resources): 2D/3D+ view not implemented yet.", dim_count);
        } else {
            set_badge_style(sv->badge_state, "2D/3D+ PREVIEW", "badge-teal");
            snprintf(msg, sizeof(msg),
                     "%d-resource view not implemented yet (1D spectrum only in M6.4.3).", dim_count);
        }
        gtk_label_set_text(GTK_LABEL(sv->label_status), msg);
        gtk_widget_set_visible(sv->legend_box, FALSE);
        gtk_widget_set_visible(sv->label_readout, FALSE);
    }

    update_adjustment(sv, gtk_widget_get_width(sv->drawing_area));
    gtk_widget_queue_draw(sv->drawing_area);
}

bool space_view_hover_cell(SpaceView *sv, int x) {
    if (!sv || !space_controller_has_data(&sv->controller) ||
        space_controller_get_dimension_count(&sv->controller) != 1) {
        return false;
    }
    SpaceView1D view;
    if (!space_controller_get_1d_view(&sv->controller, &view) || x < 0 || x >= view.width) {
        return false;
    }
    sv->has_hover = true;
    sv->hover_x = x;
    update_readout_label(sv);
    gtk_widget_queue_draw(sv->drawing_area);
    return true;
}

bool space_view_select_cell(SpaceView *sv, int x) {
    if (!sv || !space_controller_has_data(&sv->controller) ||
        space_controller_get_dimension_count(&sv->controller) != 1) {
        return false;
    }
    SpaceView1D view;
    if (!space_controller_get_1d_view(&sv->controller, &view) || x < 0 || x >= view.width) {
        return false;
    }
    sv->has_selected = true;
    sv->selected_x = x;
    update_readout_label(sv);
    gtk_widget_queue_draw(sv->drawing_area);
    return true;
}

void space_view_scroll_to(SpaceView *sv, double value) {
    if (!sv || !sv->hadj) return;
    double lower = gtk_adjustment_get_lower(sv->hadj);
    double upper = gtk_adjustment_get_upper(sv->hadj) - gtk_adjustment_get_page_size(sv->hadj);
    if (upper < lower) upper = lower;
    if (value < lower) value = lower;
    if (value > upper) value = upper;
    gtk_adjustment_set_value(sv->hadj, value);
}

const char *space_view_get_readout_text(const SpaceView *sv) {
    if (!sv || !sv->label_readout) return "";
    return gtk_label_get_text(GTK_LABEL(sv->label_readout));
}

const char *space_view_get_status_text(const SpaceView *sv) {
    if (!sv || !sv->label_status) return "";
    return gtk_label_get_text(GTK_LABEL(sv->label_status));
}

const char *space_view_get_badge_text(const SpaceView *sv) {
    if (!sv || !sv->badge_state) return "";
    return gtk_label_get_text(GTK_LABEL(sv->badge_state));
}
