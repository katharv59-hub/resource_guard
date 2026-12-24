/* ResourceGuard GTK4 Event History Page — header.
 * Displays the recorded GuiModel event log (newest first) with result
 * filtering, clear action, explicit empty state, and automatic updates
 * across granted, denied, waiting, invalid, commit, and load events. */

#ifndef GUI_HISTORY_VIEW_H
#define GUI_HISTORY_VIEW_H

#include <gtk/gtk.h>
#include "model.h"

typedef enum {
    HISTORY_FILTER_ALL = 0,
    HISTORY_FILTER_GRANTED,
    HISTORY_FILTER_DENIED_UNSAFE,
    HISTORY_FILTER_WAITING,
    HISTORY_FILTER_INVALID,
    HISTORY_FILTER_SCENARIO_OR_COMMIT
} HistoryResultFilter;

typedef struct {
    GuiModel  *model;
    GtkWidget *window;

    GtkWidget *dropdown_filter;
    GtkWidget *btn_clear;
    GtkWidget *badge_count;
    GtkWidget *badge_capacity;

    GtkWidget *empty_box;
    GtkWidget *label_empty_title;
    GtkWidget *label_empty_subtitle;
    GtkWidget *box_rows;

    HistoryResultFilter active_filter;
    int visible_row_count;
    int total_event_count;
} HistoryWidgets;

GtkWidget *gui_page_history_create(GuiModel *model, GtkWidget *window);
HistoryWidgets *gui_history_view_get_widgets(GtkWidget *page_widget);

#endif /* GUI_HISTORY_VIEW_H */
