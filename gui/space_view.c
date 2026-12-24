/* ResourceGuard GTK4 Request-Space Visualization Widget — implementation.
 * M6.4.3/M6.4.4: 1D candidate spectrum and 2D candidate heatmap with virtualized
 * viewport scrolling (up to 100,000 cells), non-color visual encodings
 * (hatching + markers + legend), hover/click full-vector readout, historical
 * labeling, and clear empty/oversized/3D+ states. */

#include "space_view.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define SPACE_VIEW_PAD_X        16.0
#define SPACE_VIEW_TOP_Y        28.0
#define SPACE_VIEW_CELL_H       54.0
#define SPACE_VIEW_CANVAS_H    112

#define SPACE_VIEW_2D_LEFT      56.0
#define SPACE_VIEW_2D_RIGHT     16.0
#define SPACE_VIEW_2D_TOP       26.0
#define SPACE_VIEW_2D_BOTTOM    42.0
#define SPACE_VIEW_CANVAS_2D_H 320

static double clamp_double(double v, double lo, double hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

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
    scroll_x = clamp_double(scroll_x, 0.0, max_scroll);

    if (out_plot_x)   *out_plot_x   = plot_x;
    if (out_plot_w)   *out_plot_w   = plot_w;
    if (out_cell_w)   *out_cell_w   = cell_w;
    if (out_scroll_x) *out_scroll_x = scroll_x;
}

static void compute_2d_geometry(const SpaceView *sv,
                                const SpaceView2D *view,
                                int widget_w,
                                int widget_h,
                                double *out_plot_x,
                                double *out_plot_y,
                                double *out_plot_w,
                                double *out_plot_h,
                                double *out_cell_w,
                                double *out_cell_h,
                                double *out_scroll_x,
                                double *out_scroll_bottom) {
    double plot_x = SPACE_VIEW_2D_LEFT;
    double plot_y = SPACE_VIEW_2D_TOP;
    double plot_w = (double)widget_w - SPACE_VIEW_2D_LEFT - SPACE_VIEW_2D_RIGHT;
    double plot_h = (double)widget_h - SPACE_VIEW_2D_TOP - SPACE_VIEW_2D_BOTTOM;
    if (plot_w < 1.0) plot_w = 1.0;
    if (plot_h < 1.0) plot_h = 1.0;

    double cell_w = SPACE_VIEW_MIN_CELL_WIDTH_2D;
    double cell_h = SPACE_VIEW_MIN_CELL_HEIGHT_2D;
    if (view && view->width > 0) {
        double fit_w = plot_w / (double)view->width;
        if (fit_w > SPACE_VIEW_MIN_CELL_WIDTH_2D) {
            cell_w = (fit_w > 56.0) ? 56.0 : fit_w;
        }
    }
    if (view && view->height > 0) {
        double fit_h = plot_h / (double)view->height;
        if (fit_h > SPACE_VIEW_MIN_CELL_HEIGHT_2D) {
            cell_h = (fit_h > 56.0) ? 56.0 : fit_h;
        }
    }

    double virtual_w = (view && view->width > 0) ? ((double)view->width * cell_w) : plot_w;
    double virtual_h = (view && view->height > 0) ? ((double)view->height * cell_h) : plot_h;
    double max_hx = (virtual_w > plot_w) ? (virtual_w - plot_w) : 0.0;
    double max_vy = (virtual_h > plot_h) ? (virtual_h - plot_h) : 0.0;

    double scroll_x = sv && sv->hadj ? gtk_adjustment_get_value(sv->hadj) : 0.0;
    scroll_x = clamp_double(scroll_x, 0.0, max_hx);

    double scroll_bottom = 0.0;
    if (max_vy > 0.0) {
        double vy = sv && sv->vadj ? gtk_adjustment_get_value(sv->vadj) : max_vy;
        vy = clamp_double(vy, 0.0, max_vy);
        /* vadj = max_vy corresponds to bottom of virtual canvas (origin y = 0). */
        scroll_bottom = max_vy - vy;
    }

    if (out_plot_x)        *out_plot_x = plot_x;
    if (out_plot_y)        *out_plot_y = plot_y;
    if (out_plot_w)        *out_plot_w = plot_w;
    if (out_plot_h)        *out_plot_h = plot_h;
    if (out_cell_w)        *out_cell_w = cell_w;
    if (out_cell_h)        *out_cell_h = cell_h;
    if (out_scroll_x)      *out_scroll_x = scroll_x;
    if (out_scroll_bottom) *out_scroll_bottom = scroll_bottom;
}

static void update_adjustment(SpaceView *sv, int widget_w, int widget_h) {
    if (!sv || !sv->hadj || !sv->scrollbar || !sv->vadj || !sv->vscrollbar) return;

    int dim_count = space_controller_has_data(&sv->controller)
                  ? space_controller_get_dimension_count(&sv->controller)
                  : 0;

    if (dim_count == 1) {
        gtk_widget_set_visible(sv->vscrollbar, FALSE);
        gtk_adjustment_configure(sv->vadj, 0.0, 0.0, 1.0, 1.0, 1.0, 1.0);

        SpaceView1D view;
        if (!space_controller_get_1d_view(&sv->controller, &view) || view.width <= 0) {
            gtk_widget_set_visible(sv->scrollbar, FALSE);
            gtk_adjustment_configure(sv->hadj, 0.0, 0.0, 1.0, 1.0, 1.0, 1.0);
            return;
        }

        double plot_w = 0.0, cell_w = SPACE_VIEW_MIN_CELL_WIDTH;
        compute_1d_geometry(sv, view.width, widget_w > 0 ? widget_w : 640,
                            NULL, &plot_w, &cell_w, NULL);

        double virtual_w = (double)view.width * cell_w;
        gtk_widget_set_visible(sv->scrollbar, virtual_w > plot_w + 0.5);

        double max_val = (virtual_w > plot_w) ? (virtual_w - plot_w) : 0.0;
        double cur = clamp_double(gtk_adjustment_get_value(sv->hadj), 0.0, max_val);
        gtk_adjustment_configure(sv->hadj, cur, 0.0,
                                 virtual_w > plot_w ? virtual_w : plot_w,
                                 cell_w, plot_w * 0.85, plot_w);
        return;
    }

    if (dim_count >= 2) {
        SpaceView2D view;
        if (!space_controller_get_2d_view(&sv->controller, &view) ||
            view.width <= 0 || view.height <= 0) {
            gtk_widget_set_visible(sv->scrollbar, FALSE);
            gtk_widget_set_visible(sv->vscrollbar, FALSE);
            gtk_adjustment_configure(sv->hadj, 0.0, 0.0, 1.0, 1.0, 1.0, 1.0);
            gtk_adjustment_configure(sv->vadj, 0.0, 0.0, 1.0, 1.0, 1.0, 1.0);
            return;
        }

        int use_w = widget_w > 0 ? widget_w : 640;
        int use_h = widget_h > 0 ? widget_h : SPACE_VIEW_CANVAS_2D_H;
        double plot_w = 1.0, plot_h = 1.0;
        double cell_w = SPACE_VIEW_MIN_CELL_WIDTH_2D, cell_h = SPACE_VIEW_MIN_CELL_HEIGHT_2D;
        compute_2d_geometry(sv, &view, use_w, use_h,
                            NULL, NULL, &plot_w, &plot_h, &cell_w, &cell_h, NULL, NULL);

        double virtual_w = (double)view.width * cell_w;
        double virtual_h = (double)view.height * cell_h;
        double max_hx = (virtual_w > plot_w) ? (virtual_w - plot_w) : 0.0;
        double max_vy = (virtual_h > plot_h) ? (virtual_h - plot_h) : 0.0;

        gtk_widget_set_visible(sv->scrollbar, virtual_w > plot_w + 0.5);
        gtk_widget_set_visible(sv->vscrollbar, virtual_h > plot_h + 0.5);

        double cur_x = clamp_double(gtk_adjustment_get_value(sv->hadj), 0.0, max_hx);
        double cur_y = sv->pending_2d_origin_scroll
                     ? max_vy
                     : clamp_double(gtk_adjustment_get_value(sv->vadj), 0.0, max_vy);
        if (widget_h > 0) {
            sv->pending_2d_origin_scroll = false;
        }

        gtk_adjustment_configure(sv->hadj, cur_x, 0.0,
                                 virtual_w > plot_w ? virtual_w : plot_w,
                                 cell_w, plot_w * 0.85, plot_w);
        gtk_adjustment_configure(sv->vadj, cur_y, 0.0,
                                 virtual_h > plot_h ? virtual_h : plot_h,
                                 cell_h, plot_h * 0.85, plot_h);
        return;
    }

    gtk_widget_set_visible(sv->scrollbar, FALSE);
    gtk_widget_set_visible(sv->vscrollbar, FALSE);
    gtk_adjustment_configure(sv->hadj, 0.0, 0.0, 1.0, 1.0, 1.0, 1.0);
    gtk_adjustment_configure(sv->vadj, 0.0, 0.0, 1.0, 1.0, 1.0, 1.0);
}

static void format_vec_inline(const int vec[], int m, char *out, size_t out_len) {
    if (!out || out_len == 0) return;
    size_t pos = 0;
    int n = snprintf(out, out_len, "[");
    if (n > 0) pos = (size_t)n;
    for (int j = 0; j < m && pos + 2 < out_len; j++) {
        n = snprintf(out + pos, out_len - pos, "%s%d", (j > 0 ? ", " : ""), vec[j]);
        if (n > 0 && pos + (size_t)n < out_len) {
            pos += (size_t)n;
        } else {
            break;
        }
    }
    if (pos + 1 < out_len) {
        snprintf(out + pos, out_len - pos, "]");
    }
}

static void append_tag(char *tags, size_t tags_sz, size_t *pos, const char *label) {
    if (!tags || !pos || *pos >= tags_sz) return;
    int n = snprintf(tags + *pos, tags_sz - *pos, "%s%s", (*pos > 0 ? ", " : ""), label);
    if (n > 0 && *pos + (size_t)n < tags_sz) {
        *pos += (size_t)n;
    }
}

static void format_cell_desc_1d(const SpaceView *sv,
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
        append_tag(tags, sizeof(tags), &pos, "Rejected");
    }
    if (view->nearest_safe_in_view && x == view->nearest_safe_x) {
        append_tag(tags, sizeof(tags), &pos, "Nearest Safe");
    }
    if (view->comp_max_in_view && x == view->comp_max_x) {
        char mtag[48];
        snprintf(mtag, sizeof(mtag), "Comp. Max (%s)", view->comp_max_is_safe ? "Safe" : "Unsafe");
        append_tag(tags, sizeof(tags), &pos, mtag);
    }

    if (pos > 0) {
        snprintf(out, out_len, "%s: req=[%d] %s [%s]",
                 prefix, x, is_safe ? "SAFE" : "UNSAFE", tags);
    } else {
        snprintf(out, out_len, "%s: req=[%d] %s",
                 prefix, x, is_safe ? "SAFE" : "UNSAFE");
    }
}

static void format_cell_desc_2d(const SpaceView *sv,
                                const SpaceView2D *view,
                                int x,
                                int y,
                                const char *prefix,
                                char *out,
                                size_t out_len) {
    if (!sv || !view || !out || out_len == 0) return;
    bool is_safe = false;
    int vec[BANKER_MAX_RES] = {0};
    if (!space_controller_is_2d_cell_safe(&sv->controller, x, y, &is_safe) ||
        !space_controller_2d_to_vector(&sv->controller, x, y, vec)) {
        snprintf(out, out_len, "%s: out of range", prefix);
        return;
    }

    char vec_buf[128];
    format_vec_inline(vec, view->m, vec_buf, sizeof(vec_buf));

    char tags[128] = {0};
    size_t pos = 0;
    if (view->rejected_in_slice && x == view->rejected_x && y == view->rejected_y) {
        append_tag(tags, sizeof(tags), &pos, "Rejected");
    }
    if (view->nearest_safe_in_slice && x == view->nearest_safe_x && y == view->nearest_safe_y) {
        append_tag(tags, sizeof(tags), &pos, "Nearest Safe");
    }
    if (view->comp_max_in_slice && x == view->comp_max_x && y == view->comp_max_y) {
        char mtag[48];
        snprintf(mtag, sizeof(mtag), "Comp. Max (%s)", view->comp_max_is_safe ? "Safe" : "Unsafe");
        append_tag(tags, sizeof(tags), &pos, mtag);
    }

    if (pos > 0) {
        snprintf(out, out_len, "%s: req=%s %s [%s]",
                 prefix, vec_buf, is_safe ? "SAFE" : "UNSAFE", tags);
    } else {
        snprintf(out, out_len, "%s: req=%s %s",
                 prefix, vec_buf, is_safe ? "SAFE" : "UNSAFE");
    }
}

static void update_readout_label(SpaceView *sv) {
    if (!sv || !sv->label_readout) return;

    if (!space_controller_has_data(&sv->controller)) {
        gtk_label_set_text(GTK_LABEL(sv->label_readout), "");
        return;
    }

    int dim_count = space_controller_get_dimension_count(&sv->controller);
    char hover_buf[224] = {0};
    char sel_buf[224] = {0};
    char combined[512];

    if (dim_count == 1) {
        SpaceView1D view;
        if (!space_controller_get_1d_view(&sv->controller, &view)) {
            gtk_label_set_text(GTK_LABEL(sv->label_readout), "");
            return;
        }
        if (sv->has_hover && sv->hover_x >= 0 && sv->hover_x < view.width) {
            format_cell_desc_1d(sv, &view, sv->hover_x, "Hover", hover_buf, sizeof(hover_buf));
        }
        if (sv->has_selected && sv->selected_x >= 0 && sv->selected_x < view.width) {
            format_cell_desc_1d(sv, &view, sv->selected_x, "Selected", sel_buf, sizeof(sel_buf));
        }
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
        return;
    }

    if (dim_count >= 2) {
        SpaceView2D view;
        if (!space_controller_get_2d_view(&sv->controller, &view)) {
            gtk_label_set_text(GTK_LABEL(sv->label_readout), "");
            return;
        }
        if (sv->has_hover && sv->hover_x >= 0 && sv->hover_x < view.width &&
            sv->hover_y >= 0 && sv->hover_y < view.height) {
            format_cell_desc_2d(sv, &view, sv->hover_x, sv->hover_y, "Hover", hover_buf, sizeof(hover_buf));
        }
        if (sv->has_selected && sv->selected_x >= 0 && sv->selected_x < view.width &&
            sv->selected_y >= 0 && sv->selected_y < view.height) {
            format_cell_desc_2d(sv, &view, sv->selected_x, sv->selected_y, "Selected", sel_buf, sizeof(sel_buf));
        }
        if (hover_buf[0] != '\0' && sel_buf[0] != '\0') {
            snprintf(combined, sizeof(combined), "%s   |   %s", sel_buf, hover_buf);
        } else if (sel_buf[0] != '\0') {
            snprintf(combined, sizeof(combined), "%s   |   Hover any cell to inspect", sel_buf);
        } else if (hover_buf[0] != '\0') {
            snprintf(combined, sizeof(combined), "%s   |   Click a cell to select", hover_buf);
        } else {
            snprintf(combined, sizeof(combined),
                     "Showing %dx%d grid (X: R%d 0..%d, Y: R%d 0..%d). Hover or click a cell to inspect full vector.",
                     view.width, view.height, view.spec.axis_x, view.max_x, view.spec.axis_y, view.max_y);
        }
        gtk_label_set_text(GTK_LABEL(sv->label_readout), combined);
        return;
    }

    gtk_label_set_text(GTK_LABEL(sv->label_readout), "");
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
        cairo_new_sub_path(cr);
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

static void draw_cell_fill_and_pattern(cairo_t *cr, double rx, double ry,
                                       double rw, double rh, bool is_safe) {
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
        double span = rh > rw ? rh : rw;
        for (double hx = rx - span; hx < rx + rw + span; hx += 6.0) {
            cairo_move_to(cr, hx, ry + rh);
            cairo_line_to(cr, hx + rh * 0.65, ry);
        }
        cairo_stroke(cr);
        cairo_restore(cr);
    } else {
        double bar_h = (rh >= 24.0) ? 4.0 : 3.0;
        cairo_set_source_rgba(cr, 0.024, 0.839, 0.627, 0.95); /* #06d6a0 */
        cairo_rectangle(cr, rx, ry, rw, bar_h);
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
}

static void draw_cell_selection_border(cairo_t *cr, double rx, double ry,
                                       double rw, double rh,
                                       bool is_selected, bool is_hover) {
    if (is_selected) {
        cairo_set_source_rgba(cr, 0.973, 0.980, 0.988, 1.0); /* #f8fafc */
        cairo_set_line_width(cr, 2.0);
        cairo_rectangle(cr, rx + 1.0, ry + 1.0, rw - 2.0, rh - 2.0);
        cairo_stroke(cr);
    } else if (is_hover) {
        cairo_set_source_rgba(cr, 0.220, 0.741, 0.973, 0.95);
        cairo_set_line_width(cr, 2.0);
        cairo_rectangle(cr, rx + 1.0, ry + 1.0, rw - 2.0, rh - 2.0);
        cairo_stroke(cr);
    }
}

static void draw_canvas_bg_and_historical(cairo_t *cr, int width, int height, bool historical) {
    cairo_set_source_rgba(cr, 0.059, 0.078, 0.110, 1.0);
    cairo_rectangle(cr, 0, 0, width, height);
    cairo_fill(cr);

    if (historical) {
        cairo_set_source_rgba(cr, 0.961, 0.620, 0.043, 0.55); /* #f59e0b */
        cairo_set_line_width(cr, 2.0);
        cairo_rectangle(cr, 1.0, 1.0, width - 2.0, height - 2.0);
        cairo_stroke(cr);
    }
}

static void draw_1d_spectrum(SpaceView *sv, cairo_t *cr, int width, int height) {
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

    draw_canvas_bg_and_historical(cr, width, height, space_controller_is_historical(&sv->controller));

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

        draw_cell_fill_and_pattern(cr, rx, ry, rw, rh, is_safe);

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
            cairo_set_source_rgba(cr, 0.753, 0.518, 0.988, 1.0); /* #c084fc */
            if (view.comp_max_is_safe) {
                cairo_new_sub_path(cr);
                cairo_arc(cr, mx, ry + rh + 10.0, 4.5, 0.0, 2.0 * M_PI);
                cairo_fill(cr);
            } else {
                cairo_set_line_width(cr, 1.8);
                cairo_new_sub_path(cr);
                cairo_arc(cr, mx, ry + rh + 10.0, 4.5, 0.0, 2.0 * M_PI);
                cairo_stroke(cr);
            }
            cairo_select_font_face(cr, "Monospace", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
            cairo_set_font_size(cr, 10.0);
            cairo_move_to(cr, mx + 7.0, ry + rh + 13.5);
            cairo_show_text(cr, view.comp_max_is_safe ? "M" : "M!");
        }

        draw_cell_selection_border(cr, rx, ry, rw, rh,
                                   sv->has_selected && x == sv->selected_x,
                                   sv->has_hover && x == sv->hover_x);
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

static void draw_2d_cell_marker_tag(cairo_t *cr, double cx, double cy,
                                    const char *tag, double r, double g, double b,
                                    int shape_kind, bool hollow_circle) {
    cairo_save(cr);
    cairo_set_source_rgba(cr, r, g, b, 1.0);
    cairo_set_line_width(cr, 1.6);

    if (shape_kind == 0) {
        cairo_move_to(cr, cx, cy - 4.0);
        cairo_line_to(cr, cx - 4.0, cy + 3.0);
        cairo_line_to(cr, cx + 4.0, cy + 3.0);
        cairo_close_path(cr);
        cairo_fill(cr);
    } else if (shape_kind == 1) {
        cairo_move_to(cr, cx, cy - 4.5);
        cairo_line_to(cr, cx + 4.5, cy);
        cairo_line_to(cr, cx, cy + 4.5);
        cairo_line_to(cr, cx - 4.5, cy);
        cairo_close_path(cr);
        cairo_fill(cr);
    } else {
        cairo_new_sub_path(cr);
        cairo_arc(cr, cx, cy, 4.0, 0.0, 2.0 * M_PI);
        if (hollow_circle) {
            cairo_stroke(cr);
        } else {
            cairo_fill(cr);
        }
    }

    cairo_select_font_face(cr, "Monospace", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 9.5);
    cairo_move_to(cr, cx + 6.0, cy + 3.5);
    cairo_show_text(cr, tag);
    cairo_restore(cr);
}

static void draw_2d_heatmap(SpaceView *sv, cairo_t *cr, int width, int height) {
    SpaceView2D view;
    if (!space_controller_get_2d_view(&sv->controller, &view) ||
        view.width <= 0 || view.height <= 0) {
        draw_centered_notice(cr, width, height,
                             "No 2D View Available",
                             "",
                             0.580, 0.639, 0.722);
        return;
    }

    double plot_x = 0.0, plot_y = 0.0, plot_w = 1.0, plot_h = 1.0;
    double cell_w = SPACE_VIEW_MIN_CELL_WIDTH_2D, cell_h = SPACE_VIEW_MIN_CELL_HEIGHT_2D;
    double scroll_x = 0.0, scroll_bottom = 0.0;
    compute_2d_geometry(sv, &view, width, height,
                        &plot_x, &plot_y, &plot_w, &plot_h,
                        &cell_w, &cell_h, &scroll_x, &scroll_bottom);
    sv->last_cell_width = cell_w;
    sv->last_cell_height = cell_h;

    draw_canvas_bg_and_historical(cr, width, height, space_controller_is_historical(&sv->controller));

    int first_x = (int)floor(scroll_x / cell_w);
    if (first_x < 0) first_x = 0;
    int last_x = (int)ceil((scroll_x + plot_w) / cell_w) - 1;
    if (last_x < first_x) last_x = first_x;
    if (last_x >= view.width) last_x = view.width - 1;

    int first_y = (int)floor(scroll_bottom / cell_h);
    if (first_y < 0) first_y = 0;
    int last_y = (int)ceil((scroll_bottom + plot_h) / cell_h) - 1;
    if (last_y < first_y) last_y = first_y;
    if (last_y >= view.height) last_y = view.height - 1;

    sv->last_visible_first = first_x;
    sv->last_visible_last = last_x;
    sv->last_visible_first_y = first_y;
    sv->last_visible_last_y = last_y;

    double axis_bottom_y = plot_y + plot_h;

    /* Clip cells to plot viewport */
    cairo_save(cr);
    cairo_rectangle(cr, plot_x, plot_y, plot_w, plot_h);
    cairo_clip(cr);

    /* Draw ONLY visible [first_x..last_x] x [first_y..last_y] cells, origin at bottom-left */
    for (int y = first_y; y <= last_y; y++) {
        double cell_bottom = axis_bottom_y - (((double)y * cell_h) - scroll_bottom);
        double ry = cell_bottom - cell_h;
        double rh = cell_h - 1.0;
        if (rh < 4.0) rh = cell_h;

        for (int x = first_x; x <= last_x; x++) {
            bool is_safe = false;
            if (!space_controller_is_2d_cell_safe(&sv->controller, x, y, &is_safe)) {
                continue;
            }

            double rx = plot_x + ((double)x * cell_w) - scroll_x;
            double rw = cell_w - 1.0;
            if (rw < 4.0) rw = cell_w;

            draw_cell_fill_and_pattern(cr, rx, ry, rw, rh, is_safe);

            bool has_r = (view.rejected_in_slice && x == view.rejected_x && y == view.rejected_y);
            bool has_n = (view.nearest_safe_in_slice && x == view.nearest_safe_x && y == view.nearest_safe_y);
            bool has_m = (view.comp_max_in_slice && x == view.comp_max_x && y == view.comp_max_y);

            if (rw >= 26.0 && rh >= 22.0 && !has_r && !has_n && !has_m) {
                const char *tag = is_safe ? "OK" : "NO";
                cairo_select_font_face(cr, "Monospace", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
                cairo_set_font_size(cr, 8.5);
                cairo_text_extents_t ext;
                cairo_text_extents(cr, tag, &ext);
                cairo_set_source_rgba(cr, 0.85, 0.90, 0.94, 0.80);
                cairo_move_to(cr, rx + (rw - ext.width) * 0.5 - ext.x_bearing,
                              ry + rh * 0.65);
                cairo_show_text(cr, tag);
            }

            if (has_r) {
                cairo_set_source_rgba(cr, 0.961, 0.620, 0.043, 1.0); /* #f59e0b */
                cairo_set_line_width(cr, 2.2);
                cairo_rectangle(cr, rx + 1.5, ry + 1.5, rw - 3.0, rh - 3.0);
                cairo_stroke(cr);
                draw_2d_cell_marker_tag(cr, rx + 7.0, ry + 8.0, "R",
                                        0.961, 0.620, 0.043, 0, false);
            }
            if (has_n) {
                double ny = ry + (has_r ? rh * 0.55 : rh * 0.45);
                draw_2d_cell_marker_tag(cr, rx + 7.0, ny, "N",
                                        0.220, 0.741, 0.973, 1, false);
            }
            if (has_m) {
                double my = ry + (has_r || has_n ? rh - 7.0 : rh * 0.55);
                draw_2d_cell_marker_tag(cr, rx + 7.0, my,
                                        view.comp_max_is_safe ? "M" : "M!",
                                        0.753, 0.518, 0.988, 2, !view.comp_max_is_safe);
            }

            draw_cell_selection_border(cr, rx, ry, rw, rh,
                                       sv->has_selected && x == sv->selected_x && y == sv->selected_y,
                                       sv->has_hover && x == sv->hover_x && y == sv->hover_y);
        }
    }
    cairo_restore(cr);

    /* Plot axes borders */
    cairo_set_source_rgba(cr, 0.40, 0.48, 0.58, 0.9);
    cairo_set_line_width(cr, 1.2);
    cairo_move_to(cr, plot_x, plot_y);
    cairo_line_to(cr, plot_x, axis_bottom_y);
    cairo_line_to(cr, plot_x + plot_w, axis_bottom_y);
    cairo_stroke(cr);

    /* Axis ticks and labels */
    cairo_select_font_face(cr, "Monospace", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 10.0);
    cairo_set_source_rgba(cr, 0.70, 0.76, 0.84, 1.0);

    int step_x = (int)ceil(36.0 / cell_w);
    if (step_x < 1) step_x = 1;
    for (int x = first_x; x <= last_x; x++) {
        if (x % step_x != 0 && x != view.max_x && x != 0) continue;
        double cx = plot_x + ((double)x + 0.5) * cell_w - scroll_x;
        if (cx < plot_x + 4.0 || cx > plot_x + plot_w - 4.0) continue;
        cairo_move_to(cr, cx, axis_bottom_y);
        cairo_line_to(cr, cx, axis_bottom_y + 4.0);
        cairo_stroke(cr);

        char tbuf[16];
        snprintf(tbuf, sizeof(tbuf), "%d", x);
        cairo_text_extents_t ext;
        cairo_text_extents(cr, tbuf, &ext);
        cairo_move_to(cr, cx - ext.width * 0.5 - ext.x_bearing, axis_bottom_y + 15.0);
        cairo_show_text(cr, tbuf);
    }

    int step_y = (int)ceil(22.0 / cell_h);
    if (step_y < 1) step_y = 1;
    for (int y = first_y; y <= last_y; y++) {
        if (y % step_y != 0 && y != view.max_y && y != 0) continue;
        double cy = axis_bottom_y - (((double)y + 0.5) * cell_h - scroll_bottom);
        if (cy < plot_y + 6.0 || cy > axis_bottom_y - 4.0) continue;
        cairo_move_to(cr, plot_x - 4.0, cy);
        cairo_line_to(cr, plot_x, cy);
        cairo_stroke(cr);

        char tbuf[16];
        snprintf(tbuf, sizeof(tbuf), "%d", y);
        cairo_text_extents_t ext;
        cairo_text_extents(cr, tbuf, &ext);
        cairo_move_to(cr, plot_x - 8.0 - ext.width - ext.x_bearing, cy + ext.height * 0.4);
        cairo_show_text(cr, tbuf);
    }

    /* Axis resource labels + top visible range header */
    cairo_select_font_face(cr, "Monospace", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 10.5);
    cairo_set_source_rgba(cr, 0.220, 0.741, 0.973, 0.95);
    char ylabel[32], xlabel[80];
    snprintf(ylabel, sizeof(ylabel), "Y: R%d", view.spec.axis_y);
    snprintf(xlabel, sizeof(xlabel), "X: Resource R%d (origin 0,0 at bottom-left)", view.spec.axis_x);
    cairo_move_to(cr, 8.0, 16.0);
    cairo_show_text(cr, ylabel);

    cairo_text_extents_t xext;
    cairo_text_extents(cr, xlabel, &xext);
    cairo_move_to(cr, plot_x + (plot_w - xext.width) * 0.5 - xext.x_bearing, (double)height - 8.0);
    cairo_show_text(cr, xlabel);

    char top_buf[128];
    cairo_select_font_face(cr, "Monospace", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(cr, 10.0);
    cairo_set_source_rgba(cr, 0.580, 0.639, 0.722, 1.0);
    snprintf(top_buf, sizeof(top_buf), "Visible X:[%d..%d]/%d  Y:[%d..%d]/%d",
             first_x, last_x, view.max_x, first_y, last_y, view.max_y);
    cairo_move_to(cr, plot_x + 18.0, 16.0);
    cairo_show_text(cr, top_buf);
}

static void space_view_render_content(SpaceView *sv, cairo_t *cr, int width, int height) {
    /* 1. Non-data / error / 3D+ placeholder states */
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
    if (dim_count == 1) {
        draw_1d_spectrum(sv, cr, width, height);
    } else if (dim_count >= 2) {
        draw_2d_heatmap(sv, cr, width, height);
    } else {
        draw_centered_notice(cr, width, height,
                             "Unsupported Resource Dimension",
                             "",
                             0.580, 0.639, 0.722);
    }
}

static void space_view_on_draw(GtkDrawingArea *area,
                               cairo_t        *cr,
                               int             width,
                               int             height,
                               gpointer        user_data) {
    (void)area;
    SpaceView *sv = (SpaceView *)user_data;
    if (!sv || !cr || width <= 0 || height <= 0) return;

    int64_t t0 = g_get_monotonic_time();
    sv->draw_count++;
    sv->last_draw_width = width;
    sv->last_draw_height = height;
    sv->last_visible_first = -1;
    sv->last_visible_last = -1;
    sv->last_visible_first_y = -1;
    sv->last_visible_last_y = -1;

    space_view_render_content(sv, cr, width, height);
    int64_t dt = g_get_monotonic_time() - t0;
    sv->last_draw_us = (dt > 0) ? (uint64_t)dt : 0ULL;
}

static bool hit_test_cell(const SpaceView *sv, double px, double py, int *out_x, int *out_y) {
    if (!sv || !space_controller_has_data(&sv->controller)) return false;
    int dim_count = space_controller_get_dimension_count(&sv->controller);
    int widget_w = gtk_widget_get_width(sv->drawing_area);
    int widget_h = gtk_widget_get_height(sv->drawing_area);
    if (widget_w <= 0) widget_w = sv->last_draw_width;
    if (widget_h <= 0) widget_h = sv->last_draw_height;
    if (widget_w <= 0) return false;

    if (dim_count == 1) {
        SpaceView1D view;
        if (!space_controller_get_1d_view(&sv->controller, &view) || view.width <= 0) {
            return false;
        }
        double plot_x = 0.0, plot_w = 1.0, cell_w = SPACE_VIEW_MIN_CELL_WIDTH, scroll_x = 0.0;
        compute_1d_geometry(sv, view.width, widget_w, &plot_x, &plot_w, &cell_w, &scroll_x);
        if (px < plot_x || px >= plot_x + plot_w) return false;
        int cell = (int)floor((scroll_x + (px - plot_x)) / cell_w);
        if (cell < 0 || cell >= view.width) return false;
        *out_x = cell;
        *out_y = 0;
        return true;
    }

    if (dim_count >= 2) {
        if (widget_h <= 0) return false;
        SpaceView2D view;
        if (!space_controller_get_2d_view(&sv->controller, &view) ||
            view.width <= 0 || view.height <= 0) {
            return false;
        }
        double plot_x = 0.0, plot_y = 0.0, plot_w = 1.0, plot_h = 1.0;
        double cell_w = SPACE_VIEW_MIN_CELL_WIDTH_2D, cell_h = SPACE_VIEW_MIN_CELL_HEIGHT_2D;
        double scroll_x = 0.0, scroll_bottom = 0.0;
        compute_2d_geometry(sv, &view, widget_w, widget_h,
                            &plot_x, &plot_y, &plot_w, &plot_h,
                            &cell_w, &cell_h, &scroll_x, &scroll_bottom);
        if (px < plot_x || px >= plot_x + plot_w || py < plot_y || py >= plot_y + plot_h) {
            return false;
        }
        int cx = (int)floor((scroll_x + (px - plot_x)) / cell_w);
        int cy = (int)floor((scroll_bottom + (plot_y + plot_h - py)) / cell_h);
        if (cx < 0 || cx >= view.width || cy < 0 || cy >= view.height) return false;
        *out_x = cx;
        *out_y = cy;
        return true;
    }

    return false;
}

static void on_motion(GtkEventControllerMotion *ctrl, double x, double y, gpointer user_data) {
    (void)ctrl;
    SpaceView *sv = (SpaceView *)user_data;
    if (!sv) return;
    int cx = 0, cy = 0;
    if (hit_test_cell(sv, x, y, &cx, &cy)) {
        if (!sv->has_hover || sv->hover_x != cx || sv->hover_y != cy) {
            sv->has_hover = true;
            sv->hover_x = cx;
            sv->hover_y = cy;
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
    SpaceView *sv = (SpaceView *)user_data;
    if (!sv) return;
    int cx = 0, cy = 0;
    if (hit_test_cell(sv, x, y, &cx, &cy)) {
        sv->has_selected = true;
        sv->selected_x = cx;
        sv->selected_y = cy;
        update_readout_label(sv);
        gtk_widget_queue_draw(sv->drawing_area);
    }
}

static void apply_adj_delta(GtkAdjustment *adj, double delta) {
    if (!adj || fabs(delta) < 1e-9) return;
    double step = gtk_adjustment_get_step_increment(adj) * 3.0;
    double cur = gtk_adjustment_get_value(adj);
    double upper = gtk_adjustment_get_upper(adj) - gtk_adjustment_get_page_size(adj);
    if (upper < 0.0) upper = 0.0;
    double next = clamp_double(cur + delta * step, 0.0, upper);
    gtk_adjustment_set_value(adj, next);
}

static gboolean on_scroll(GtkEventControllerScroll *ctrl, double dx, double dy, gpointer user_data) {
    (void)ctrl;
    SpaceView *sv = (SpaceView *)user_data;
    if (!sv) return FALSE;

    bool h_vis = sv->scrollbar && gtk_widget_get_visible(sv->scrollbar);
    bool v_vis = sv->vscrollbar && gtk_widget_get_visible(sv->vscrollbar);
    if (!h_vis && !v_vis) return FALSE;

    bool handled = false;
    if (v_vis && fabs(dy) > 1e-9) {
        apply_adj_delta(sv->vadj, dy);
        handled = true;
    }
    if (h_vis) {
        double h_delta = (fabs(dx) > 1e-9) ? dx : (!v_vis ? dy : 0.0);
        if (fabs(h_delta) > 1e-9) {
            apply_adj_delta(sv->hadj, h_delta);
            handled = true;
        }
    }
    return handled ? TRUE : FALSE;
}

static void on_adj_changed(GtkAdjustment *adj, gpointer user_data) {
    (void)adj;
    SpaceView *sv = (SpaceView *)user_data;
    if (sv && sv->drawing_area) {
        gtk_widget_queue_draw(sv->drawing_area);
    }
}

static void on_drawing_area_resize(GtkDrawingArea *area, int width, int height, gpointer user_data) {
    (void)area;
    SpaceView *sv = (SpaceView *)user_data;
    if (sv) {
        update_adjustment(sv, width, height);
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

static void apply_active_view_ui(SpaceView *sv, const char *override_note);

static void on_axis_dropdown_changed(GObject *dropdown, GParamSpec *pspec, gpointer user_data) {
    (void)dropdown;
    (void)pspec;
    SpaceView *sv = (SpaceView *)user_data;
    if (!sv || sv->updating_slice_controls || !space_controller_has_data(&sv->controller)) return;

    int sel_x = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(sv->dropdown_axis_x));
    int sel_y = (int)gtk_drop_down_get_selected(GTK_DROP_DOWN(sv->dropdown_axis_y));
    if (space_controller_set_axes(&sv->controller, sel_x, sel_y)) {
        sv->has_hover = false;
        sv->has_selected = false;
        sv->pending_2d_origin_scroll = true;
        apply_active_view_ui(sv, NULL);
    } else {
        apply_active_view_ui(sv, "Axis selection rejected (X and Y must be distinct valid resources).");
    }
}

static void on_pin_spin_changed(GtkSpinButton *spin, gpointer user_data) {
    SpaceView *sv = (SpaceView *)user_data;
    if (!sv || sv->updating_slice_controls || !space_controller_has_data(&sv->controller)) return;

    int res = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(spin), "res-idx"));
    int val = (int)round(gtk_spin_button_get_value(spin));
    if (space_controller_set_pin(&sv->controller, res, val)) {
        sv->has_hover = false;
        sv->has_selected = false;
        sv->pending_2d_origin_scroll = true;
        apply_active_view_ui(sv, NULL);
    } else {
        apply_active_view_ui(sv, "Pin value out of search bound; preserved current slice.");
    }
}

static void on_btn_jump_rejected_clicked(GtkWidget *btn, gpointer user_data) {
    (void)btn;
    space_view_jump_to_rejected((SpaceView *)user_data);
}

static void on_btn_jump_nearest_clicked(GtkWidget *btn, gpointer user_data) {
    (void)btn;
    space_view_jump_to_nearest((SpaceView *)user_data);
}

static void on_btn_jump_comp_max_clicked(GtkWidget *btn, gpointer user_data) {
    (void)btn;
    space_view_jump_to_comp_max((SpaceView *)user_data);
}

static GtkWidget *make_wrap_flow_box(guint col_spacing, guint row_spacing) {
    GtkWidget *fb = gtk_flow_box_new();
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(fb), GTK_SELECTION_NONE);
    gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(fb), FALSE);
    gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(fb), col_spacing);
    gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(fb), row_spacing);
    gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(fb), 1);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(fb), 16);
    return fb;
}

static GtkWidget *make_oos_row(SpaceView *sv,
                               GtkWidget **out_lbl,
                               GtkWidget **out_btn,
                               const char *btn_text,
                               GCallback on_click) {
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    GtkWidget *lbl = gtk_label_new("");
    gtk_widget_add_css_class(lbl, "mono-text");
    gtk_label_set_wrap(GTK_LABEL(lbl), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(lbl), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_width_chars(GTK_LABEL(lbl), 8);
    gtk_widget_set_hexpand(lbl, TRUE);
    gtk_label_set_xalign(GTK_LABEL(lbl), 0.0f);

    GtkWidget *btn = gtk_button_new_with_label(btn_text);
    gtk_widget_set_valign(btn, GTK_ALIGN_CENTER);
    g_signal_connect(btn, "clicked", on_click, sv);

    gtk_box_append(GTK_BOX(row), lbl);
    gtk_box_append(GTK_BOX(row), btn);
    if (out_lbl) *out_lbl = lbl;
    if (out_btn) *out_btn = btn;
    return row;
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
    gtk_label_set_wrap(GTK_LABEL(lbl_title), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(lbl_title), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_xalign(GTK_LABEL(lbl_title), 0.0f);

    sv->label_status = gtk_label_new("No request-space diagnostic data available.");
    gtk_widget_add_css_class(sv->label_status, "card-subtitle");
    gtk_label_set_wrap(GTK_LABEL(sv->label_status), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(sv->label_status), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_width_chars(GTK_LABEL(sv->label_status), 10);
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

    /* Non-color + color legend (wraps via GtkFlowBox at narrow widths) */
    sv->legend_box = make_wrap_flow_box(8, 6);
    gtk_flow_box_append(GTK_FLOW_BOX(sv->legend_box), make_legend_chip("[OK] Solid = Safe", "badge-emerald"));
    gtk_flow_box_append(GTK_FLOW_BOX(sv->legend_box), make_legend_chip("[NO] Hatched = Unsafe", "badge-rose"));
    gtk_flow_box_append(GTK_FLOW_BOX(sv->legend_box), make_legend_chip("R ▼ = Rejected", "badge-amber"));
    gtk_flow_box_append(GTK_FLOW_BOX(sv->legend_box), make_legend_chip("N ◆ = Nearest Safe", "badge-teal"));
    sv->chip_comp_max = make_legend_chip("M ● = Comp. Max", "badge-muted");
    gtk_flow_box_append(GTK_FLOW_BOX(sv->legend_box), sv->chip_comp_max);
    gtk_widget_set_visible(sv->legend_box, FALSE);
    gtk_box_append(GTK_BOX(sv->root), sv->legend_box);

    /* 3+ Resource Slice Controls (visible only when dim_count >= 3) */
    sv->slice_controls_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);

    GtkWidget *axes_flow = make_wrap_flow_box(12, 6);
    const char *init_axes[] = { "R0", "R1", "R2", NULL };

    GtkWidget *axis_x_pair = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append(GTK_BOX(axis_x_pair), gtk_label_new("X Axis:"));
    sv->dropdown_axis_x = gtk_drop_down_new_from_strings(init_axes);
    g_signal_connect(sv->dropdown_axis_x, "notify::selected", G_CALLBACK(on_axis_dropdown_changed), sv);
    gtk_box_append(GTK_BOX(axis_x_pair), sv->dropdown_axis_x);
    gtk_flow_box_append(GTK_FLOW_BOX(axes_flow), axis_x_pair);

    GtkWidget *axis_y_pair = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append(GTK_BOX(axis_y_pair), gtk_label_new("Y Axis:"));
    sv->dropdown_axis_y = gtk_drop_down_new_from_strings(init_axes);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(sv->dropdown_axis_y), 1);
    g_signal_connect(sv->dropdown_axis_y, "notify::selected", G_CALLBACK(on_axis_dropdown_changed), sv);
    gtk_box_append(GTK_BOX(axis_y_pair), sv->dropdown_axis_y);
    gtk_flow_box_append(GTK_FLOW_BOX(axes_flow), axis_y_pair);

    gtk_box_append(GTK_BOX(sv->slice_controls_box), axes_flow);

    sv->label_pinned_summary = gtk_label_new("");
    gtk_widget_add_css_class(sv->label_pinned_summary, "mono-text");
    gtk_label_set_wrap(GTK_LABEL(sv->label_pinned_summary), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(sv->label_pinned_summary), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_width_chars(GTK_LABEL(sv->label_pinned_summary), 10);
    gtk_label_set_xalign(GTK_LABEL(sv->label_pinned_summary), 0.0f);
    gtk_box_append(GTK_BOX(sv->slice_controls_box), sv->label_pinned_summary);

    sv->pins_row = make_wrap_flow_box(12, 6);
    for (int j = 0; j < BANKER_MAX_RES; j++) {
        sv->pin_wraps[j] = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        char lbl[32];
        snprintf(lbl, sizeof(lbl), "Pin R%d:", j);
        sv->pin_labels[j] = gtk_label_new(lbl);
        gtk_widget_add_css_class(sv->pin_labels[j], "mono-text");

        sv->pin_spins[j] = gtk_spin_button_new_with_range(0.0, 0.0, 1.0);
        g_object_set_data(G_OBJECT(sv->pin_spins[j]), "res-idx", GINT_TO_POINTER(j));
        g_signal_connect(sv->pin_spins[j], "value-changed", G_CALLBACK(on_pin_spin_changed), sv);

        gtk_box_append(GTK_BOX(sv->pin_wraps[j]), sv->pin_labels[j]);
        gtk_box_append(GTK_BOX(sv->pin_wraps[j]), sv->pin_spins[j]);
        gtk_widget_set_visible(sv->pin_wraps[j], FALSE);
        gtk_flow_box_append(GTK_FLOW_BOX(sv->pins_row), sv->pin_wraps[j]);
        GtkWidget *flow_child = gtk_widget_get_parent(sv->pin_wraps[j]);
        if (flow_child) {
            gtk_widget_set_visible(flow_child, FALSE);
        }
    }
    gtk_box_append(GTK_BOX(sv->slice_controls_box), sv->pins_row);

    sv->out_of_slice_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    sv->row_oos_rejected = make_oos_row(sv, &sv->lbl_oos_rejected, &sv->btn_jump_rejected,
                                        "Jump to Rejected Slice", G_CALLBACK(on_btn_jump_rejected_clicked));
    sv->row_oos_nearest  = make_oos_row(sv, &sv->lbl_oos_nearest,  &sv->btn_jump_nearest,
                                        "Jump to Nearest Slice",  G_CALLBACK(on_btn_jump_nearest_clicked));
    sv->row_oos_comp_max = make_oos_row(sv, &sv->lbl_oos_comp_max, &sv->btn_jump_comp_max,
                                        "Jump to Max Slice",      G_CALLBACK(on_btn_jump_comp_max_clicked));
    gtk_box_append(GTK_BOX(sv->out_of_slice_box), sv->row_oos_rejected);
    gtk_box_append(GTK_BOX(sv->out_of_slice_box), sv->row_oos_nearest);
    gtk_box_append(GTK_BOX(sv->out_of_slice_box), sv->row_oos_comp_max);

    gtk_widget_set_visible(sv->out_of_slice_box, FALSE);
    gtk_box_append(GTK_BOX(sv->slice_controls_box), sv->out_of_slice_box);

    gtk_widget_set_visible(sv->slice_controls_box, FALSE);
    gtk_box_append(GTK_BOX(sv->root), sv->slice_controls_box);

    /* Viewport-bounded DrawingArea + horizontal/vertical virtualized scrollbars */
    sv->canvas_grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(sv->canvas_grid), 4);
    gtk_grid_set_column_spacing(GTK_GRID(sv->canvas_grid), 4);

    sv->drawing_area = gtk_drawing_area_new();
    gtk_widget_set_hexpand(sv->drawing_area, TRUE);
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(sv->drawing_area), SPACE_VIEW_CANVAS_H);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(sv->drawing_area), space_view_on_draw, sv, NULL);
    g_signal_connect(sv->drawing_area, "resize", G_CALLBACK(on_drawing_area_resize), sv);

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

    sv->hadj = gtk_adjustment_new(0.0, 0.0, 1.0, 1.0, 1.0, 1.0);
    g_signal_connect(sv->hadj, "value-changed", G_CALLBACK(on_adj_changed), sv);
    sv->scrollbar = gtk_scrollbar_new(GTK_ORIENTATION_HORIZONTAL, sv->hadj);
    gtk_widget_set_visible(sv->scrollbar, FALSE);

    sv->vadj = gtk_adjustment_new(0.0, 0.0, 1.0, 1.0, 1.0, 1.0);
    g_signal_connect(sv->vadj, "value-changed", G_CALLBACK(on_adj_changed), sv);
    sv->vscrollbar = gtk_scrollbar_new(GTK_ORIENTATION_VERTICAL, sv->vadj);
    gtk_widget_set_visible(sv->vscrollbar, FALSE);

    gtk_grid_attach(GTK_GRID(sv->canvas_grid), sv->drawing_area, 0, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(sv->canvas_grid), sv->vscrollbar,   1, 0, 1, 1);
    gtk_grid_attach(GTK_GRID(sv->canvas_grid), sv->scrollbar,    0, 1, 1, 1);
    gtk_box_append(GTK_BOX(sv->root), sv->canvas_grid);

    /* Hover / Click readout */
    sv->label_readout = gtk_label_new("");
    gtk_widget_add_css_class(sv->label_readout, "mono-text");
    gtk_label_set_wrap(GTK_LABEL(sv->label_readout), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(sv->label_readout), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_width_chars(GTK_LABEL(sv->label_readout), 10);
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

static void update_comp_max_legend(SpaceView *sv) {
    if (!sv || !sv->chip_comp_max) return;
    WhyNotReport rpt;
    if (space_controller_get_report(&sv->controller, &rpt) &&
        rpt.safe_count > 0 && !rpt.componentwise_max_is_safe) {
        set_badge_style(sv->chip_comp_max, "M! ○ = Comp. Max (UNSAFE)", "badge-rose");
    } else if (space_controller_get_report(&sv->controller, &rpt) && rpt.safe_count > 0) {
        set_badge_style(sv->chip_comp_max, "M ● = Comp. Max (Safe)", "badge-teal");
    } else {
        set_badge_style(sv->chip_comp_max, "M ● = Comp. Max", "badge-muted");
    }
}

static void sync_slice_controls(SpaceView *sv, const SpaceView2D *view, const WhyNotReport *rpt) {
    if (!sv || !sv->slice_controls_box) return;

    int dim_count = space_controller_has_data(&sv->controller)
                  ? space_controller_get_dimension_count(&sv->controller)
                  : 0;

    if (dim_count < 3 || !view || !rpt) {
        gtk_widget_set_visible(sv->slice_controls_box, FALSE);
        gtk_widget_set_visible(sv->out_of_slice_box, FALSE);
        if (sv->label_pinned_summary) {
            gtk_label_set_text(GTK_LABEL(sv->label_pinned_summary), "");
        }
        return;
    }

    sv->updating_slice_controls = true;

    if (sv->configured_dim_count != dim_count) {
        char names[BANKER_MAX_RES][16];
        const char *ptrs[BANKER_MAX_RES + 1];
        for (int j = 0; j < dim_count && j < BANKER_MAX_RES; j++) {
            snprintf(names[j], sizeof(names[j]), "R%d", j);
            ptrs[j] = names[j];
        }
        ptrs[dim_count] = NULL;
        GtkStringList *sl = gtk_string_list_new(ptrs);
        gtk_drop_down_set_model(GTK_DROP_DOWN(sv->dropdown_axis_x), G_LIST_MODEL(sl));
        gtk_drop_down_set_model(GTK_DROP_DOWN(sv->dropdown_axis_y), G_LIST_MODEL(sl));
        g_object_unref(sl);
        sv->configured_dim_count = dim_count;
    }

    gtk_drop_down_set_selected(GTK_DROP_DOWN(sv->dropdown_axis_x), (guint)view->spec.axis_x);
    gtk_drop_down_set_selected(GTK_DROP_DOWN(sv->dropdown_axis_y), (guint)view->spec.axis_y);

    char pinned_buf[256] = "Pinned:";
    size_t ppos = strlen(pinned_buf);
    int pinned_shown = 0;

    for (int j = 0; j < BANKER_MAX_RES; j++) {
        bool is_pinned = (j < dim_count && j != view->spec.axis_x && j != view->spec.axis_y);
        gtk_widget_set_visible(sv->pin_wraps[j], is_pinned);
        GtkWidget *flow_child = gtk_widget_get_parent(sv->pin_wraps[j]);
        if (flow_child) {
            gtk_widget_set_visible(flow_child, is_pinned);
        }
        if (!is_pinned) continue;

        int bound = rpt->search_bound[j];
        int val = view->spec.pinned[j];

        char lbl[40];
        snprintf(lbl, sizeof(lbl), "Pin R%d (0..%d):", j, bound);
        gtk_label_set_text(GTK_LABEL(sv->pin_labels[j]), lbl);
        gtk_spin_button_set_range(GTK_SPIN_BUTTON(sv->pin_spins[j]), 0.0, (double)bound);
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(sv->pin_spins[j]), (double)val);

        int n = snprintf(pinned_buf + ppos, sizeof(pinned_buf) - ppos,
                         "%s R%d=%d (0..%d)", pinned_shown > 0 ? "," : "", j, val, bound);
        if (n > 0 && ppos + (size_t)n < sizeof(pinned_buf)) {
            ppos += (size_t)n;
        }
        pinned_shown++;
    }
    gtk_label_set_text(GTK_LABEL(sv->label_pinned_summary), pinned_buf);

    /* Out-of-slice marker indicators & jump buttons */
    int rej_pid = -1, rej_m = 0;
    int rej_vec[BANKER_MAX_RES] = {0};
    bool has_rej = space_controller_get_rejected_request(&sv->controller, &rej_pid, rej_vec, &rej_m);
    bool show_rej_oos = has_rej && !view->rejected_in_slice;
    bool show_near_oos = rpt->has_nearest_safe_request && !view->nearest_safe_in_slice;
    bool show_max_oos = rpt->has_safe_request && !view->comp_max_in_slice;

    if (show_rej_oos) {
        char vbuf[96], msg[192];
        format_vec_inline(rej_vec, dim_count, vbuf, sizeof(vbuf));
        snprintf(msg, sizeof(msg), "Rejected R=%s is outside current slice.", vbuf);
        gtk_label_set_text(GTK_LABEL(sv->lbl_oos_rejected), msg);
    }
    if (show_near_oos) {
        char vbuf[96], msg[192];
        format_vec_inline(rpt->nearest_safe_request, dim_count, vbuf, sizeof(vbuf));
        snprintf(msg, sizeof(msg), "Nearest Safe N=%s is outside current slice.", vbuf);
        gtk_label_set_text(GTK_LABEL(sv->lbl_oos_nearest), msg);
    }
    if (show_max_oos) {
        char vbuf[96], msg[192];
        format_vec_inline(rpt->componentwise_max, dim_count, vbuf, sizeof(vbuf));
        snprintf(msg, sizeof(msg), "Comp. Max %s=%s (%s) is outside current slice.",
                 rpt->componentwise_max_is_safe ? "M" : "M!",
                 vbuf, rpt->componentwise_max_is_safe ? "Safe" : "UNSAFE");
        gtk_label_set_text(GTK_LABEL(sv->lbl_oos_comp_max), msg);
    }

    gtk_widget_set_visible(sv->row_oos_rejected, show_rej_oos);
    gtk_widget_set_visible(sv->row_oos_nearest, show_near_oos);
    gtk_widget_set_visible(sv->row_oos_comp_max, show_max_oos);
    gtk_widget_set_visible(sv->out_of_slice_box, show_rej_oos || show_near_oos || show_max_oos);
    gtk_widget_set_visible(sv->slice_controls_box, TRUE);

    sv->updating_slice_controls = false;
}

static void apply_active_view_ui(SpaceView *sv, const char *override_note) {
    if (!sv) return;

    if (!space_controller_has_data(&sv->controller)) {
        sv->has_hover = false;
        sv->has_selected = false;
        sv->pending_2d_origin_scroll = false;
        if (space_controller_get_engine_status(&sv->controller) == WHY_ERR_SEARCH_SPACE_TOO_LARGE) {
            set_badge_style(sv->badge_state, "OVERSIZED (>100k)", "badge-rose");
            gtk_label_set_text(GTK_LABEL(sv->label_status),
                               "Candidate search space exceeds the 100,000-vector limit. Partial results are omitted.");
        } else {
            set_badge_style(sv->badge_state, "NO DATA", "badge-muted");
            gtk_label_set_text(GTK_LABEL(sv->label_status),
                               "No request-space diagnostic data available.");
        }
        gtk_widget_set_visible(sv->legend_box, FALSE);
        gtk_widget_set_visible(sv->slice_controls_box, FALSE);
        gtk_widget_set_visible(sv->label_readout, FALSE);
        gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(sv->drawing_area), SPACE_VIEW_CANVAS_H);
        update_adjustment(sv, gtk_widget_get_width(sv->drawing_area),
                          gtk_widget_get_height(sv->drawing_area));
        gtk_widget_queue_draw(sv->drawing_area);
        return;
    }

    int dim_count = space_controller_get_dimension_count(&sv->controller);
    bool historical = space_controller_is_historical(&sv->controller);

    if (dim_count == 1) {
        sv->pending_2d_origin_scroll = false;
        gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(sv->drawing_area), SPACE_VIEW_CANVAS_H);
        if (historical) {
            set_badge_style(sv->badge_state, "1D SPECTRUM (HISTORICAL)", "badge-amber");
            gtk_label_set_text(GTK_LABEL(sv->label_status),
                               "Historical snapshot: system state changed since rejection. Showing 1-resource spectrum.");
        } else {
            set_badge_style(sv->badge_state, "1D SPECTRUM", "badge-emerald");
            gtk_label_set_text(GTK_LABEL(sv->label_status),
                               "1-resource candidate request spectrum (0 .. bound). Hover or click a cell to inspect.");
        }
        sync_slice_controls(sv, NULL, NULL);
        update_comp_max_legend(sv);
        gtk_widget_set_visible(sv->legend_box, TRUE);
        gtk_widget_set_visible(sv->label_readout, TRUE);
        update_readout_label(sv);
    } else {
        gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(sv->drawing_area), SPACE_VIEW_CANVAS_2D_H);
        SpaceView2D view;
        WhyNotReport rpt;
        bool has_v = space_controller_get_2d_view(&sv->controller, &view);
        bool has_r = space_controller_get_report(&sv->controller, &rpt);
        bool unsafe_max = has_r && rpt.safe_count > 0 && !rpt.componentwise_max_is_safe;
        char msg[320];

        if (dim_count == 2) {
            set_badge_style(sv->badge_state,
                            historical ? "2D HEATMAP (HISTORICAL)" : "2D HEATMAP",
                            historical ? "badge-amber" : "badge-emerald");
            snprintf(msg, sizeof(msg),
                     "%s2-resource candidate grid (X: R%d, Y: R%d, origin bottom-left).%s",
                     historical ? "Historical snapshot: " : "",
                     has_v ? view.spec.axis_x : 0, has_v ? view.spec.axis_y : 1,
                     unsafe_max ? " Component-wise max M! is UNSAFE." : "");
            sync_slice_controls(sv, NULL, NULL);
        } else {
            set_badge_style(sv->badge_state,
                            historical ? "3D+ SLICE (HISTORICAL)" : "3D+ SLICE",
                            historical ? "badge-amber" : "badge-emerald");
            sync_slice_controls(sv, has_v ? &view : NULL, has_r ? &rpt : NULL);
            const char *pinned_txt = gtk_label_get_text(GTK_LABEL(sv->label_pinned_summary));
            snprintf(msg, sizeof(msg),
                     "%s%d-resource 2D slice (X: R%d, Y: R%d | %s).%s%s%s",
                     historical ? "Historical snapshot: " : "",
                     dim_count,
                     has_v ? view.spec.axis_x : 0, has_v ? view.spec.axis_y : 1,
                     pinned_txt ? pinned_txt : "",
                     unsafe_max ? " Component-wise max M! is UNSAFE." : "",
                     override_note ? " " : "",
                     override_note ? override_note : "");
        }
        gtk_label_set_text(GTK_LABEL(sv->label_status), msg);
        update_comp_max_legend(sv);
        gtk_widget_set_visible(sv->legend_box, TRUE);
        gtk_widget_set_visible(sv->label_readout, TRUE);
        update_readout_label(sv);
    }

    int use_h = gtk_widget_get_height(sv->drawing_area);
    if (use_h <= 0 && dim_count >= 2) use_h = SPACE_VIEW_CANVAS_2D_H;
    update_adjustment(sv, gtk_widget_get_width(sv->drawing_area), use_h);
    gtk_widget_queue_draw(sv->drawing_area);
}

void space_view_refresh(SpaceView *sv, GuiModel *m) {
    if (!sv) return;

    if (!m || !m->is_loaded || !gui_model_has_why_not(m)) {
        space_controller_clear(&sv->controller);
        apply_active_view_ui(sv, NULL);
        return;
    }

    if (!space_controller_sync_model_state(&sv->controller, m)) {
        sv->has_hover = false;
        sv->has_selected = false;
        space_controller_refresh(&sv->controller, m);
        gtk_adjustment_set_value(sv->hadj, 0.0);
        sv->pending_2d_origin_scroll = true;
    }

    apply_active_view_ui(sv, NULL);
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
    sv->hover_y = 0;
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
    sv->selected_y = 0;
    update_readout_label(sv);
    gtk_widget_queue_draw(sv->drawing_area);
    return true;
}

void space_view_scroll_to(SpaceView *sv, double value) {
    if (!sv || !sv->hadj) return;
    double lower = gtk_adjustment_get_lower(sv->hadj);
    double upper = gtk_adjustment_get_upper(sv->hadj) - gtk_adjustment_get_page_size(sv->hadj);
    if (upper < lower) upper = lower;
    gtk_adjustment_set_value(sv->hadj, clamp_double(value, lower, upper));
}

bool space_view_hover_cell_2d(SpaceView *sv, int x, int y) {
    if (!sv || !space_controller_has_data(&sv->controller) ||
        space_controller_get_dimension_count(&sv->controller) < 2) {
        return false;
    }
    SpaceView2D view;
    if (!space_controller_get_2d_view(&sv->controller, &view) ||
        x < 0 || x >= view.width || y < 0 || y >= view.height) {
        return false;
    }
    sv->has_hover = true;
    sv->hover_x = x;
    sv->hover_y = y;
    update_readout_label(sv);
    gtk_widget_queue_draw(sv->drawing_area);
    return true;
}

bool space_view_select_cell_2d(SpaceView *sv, int x, int y) {
    if (!sv || !space_controller_has_data(&sv->controller) ||
        space_controller_get_dimension_count(&sv->controller) < 2) {
        return false;
    }
    SpaceView2D view;
    if (!space_controller_get_2d_view(&sv->controller, &view) ||
        x < 0 || x >= view.width || y < 0 || y >= view.height) {
        return false;
    }
    sv->has_selected = true;
    sv->selected_x = x;
    sv->selected_y = y;
    update_readout_label(sv);
    gtk_widget_queue_draw(sv->drawing_area);
    return true;
}

void space_view_scroll_to_2d(SpaceView *sv, double hx, double vy) {
    if (!sv) return;
    sv->pending_2d_origin_scroll = false;
    if (sv->hadj) {
        double hlo = gtk_adjustment_get_lower(sv->hadj);
        double hhi = gtk_adjustment_get_upper(sv->hadj) - gtk_adjustment_get_page_size(sv->hadj);
        if (hhi < hlo) hhi = hlo;
        gtk_adjustment_set_value(sv->hadj, clamp_double(hx, hlo, hhi));
    }
    if (sv->vadj) {
        double vlo = gtk_adjustment_get_lower(sv->vadj);
        double vhi = gtk_adjustment_get_upper(sv->vadj) - gtk_adjustment_get_page_size(sv->vadj);
        if (vhi < vlo) vhi = vlo;
        gtk_adjustment_set_value(sv->vadj, clamp_double(vy, vlo, vhi));
    }
}

bool space_view_set_axes(SpaceView *sv, int axis_x, int axis_y) {
    if (!sv || !space_controller_has_data(&sv->controller)) return false;
    if (!space_controller_set_axes(&sv->controller, axis_x, axis_y)) {
        return false;
    }
    sv->has_hover = false;
    sv->has_selected = false;
    sv->pending_2d_origin_scroll = true;
    apply_active_view_ui(sv, NULL);
    return true;
}

bool space_view_set_pin(SpaceView *sv, int resource, int value) {
    if (!sv || !space_controller_has_data(&sv->controller)) return false;
    if (!space_controller_set_pin(&sv->controller, resource, value)) {
        return false;
    }
    sv->has_hover = false;
    sv->has_selected = false;
    sv->pending_2d_origin_scroll = true;
    apply_active_view_ui(sv, NULL);
    return true;
}

static bool jump_to_vector_slice(SpaceView *sv, const int vec[BANKER_MAX_RES]) {
    if (!sv || !space_controller_has_data(&sv->controller)) return false;
    int dim_count = space_controller_get_dimension_count(&sv->controller);
    SpaceSliceSpec spec;
    if (!space_controller_get_slice(&sv->controller, &spec) || dim_count < 3) return false;
    for (int j = 0; j < dim_count; j++) {
        if (j != spec.axis_x && j != spec.axis_y) {
            spec.pinned[j] = vec[j];
        }
    }
    if (!space_controller_set_slice(&sv->controller, &spec)) return false;
    sv->has_hover = false;
    sv->has_selected = false;
    sv->pending_2d_origin_scroll = true;
    apply_active_view_ui(sv, NULL);
    return true;
}

bool space_view_jump_to_rejected(SpaceView *sv) {
    if (!sv) return false;
    int pid = -1, m = 0;
    int vec[BANKER_MAX_RES] = {0};
    if (!space_controller_get_rejected_request(&sv->controller, &pid, vec, &m)) return false;
    return jump_to_vector_slice(sv, vec);
}

bool space_view_jump_to_nearest(SpaceView *sv) {
    if (!sv) return false;
    WhyNotReport rpt;
    if (!space_controller_get_report(&sv->controller, &rpt) || !rpt.has_nearest_safe_request) return false;
    return jump_to_vector_slice(sv, rpt.nearest_safe_request);
}

bool space_view_jump_to_comp_max(SpaceView *sv) {
    if (!sv) return false;
    WhyNotReport rpt;
    if (!space_controller_get_report(&sv->controller, &rpt) || !rpt.has_safe_request) return false;
    return jump_to_vector_slice(sv, rpt.componentwise_max);
}

const char *space_view_get_pinned_summary(const SpaceView *sv) {
    if (!sv || !sv->label_pinned_summary) return "";
    return gtk_label_get_text(GTK_LABEL(sv->label_pinned_summary));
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
