/* ResourceGuard Request-Space Refresh & State Controller (M6.4.2).
 * Pure C11 — no GTK, Cairo, or threading dependencies.
 * Owns a heap-allocated SpaceModel and active SpaceSliceSpec.
 * Refreshes into a fresh SpaceModel before swapping and freeing the old one,
 * clears all old/partial data on failure or context clear, preserves axes/pins
 * across same-dimension refreshes (clamping pins to new bounds), and prevents
 * any external view from holding a pointer to a freed SpaceModel. */

#ifndef GUI_SPACE_CONTROLLER_H
#define GUI_SPACE_CONTROLLER_H

#include "space_model.h"
#include <stdbool.h>

typedef struct {
    SpaceModel      *model;          /* Owned internally; never exposed as a retained pointer */
    SpaceSliceSpec   slice;
    bool             has_slice;
    SpaceModelStatus status;
    WhyNotStatus     engine_status;
    bool             is_historical;
} SpaceController;

/* Lifecycle */
void space_controller_init(SpaceController *sc);
void space_controller_destroy(SpaceController *sc);
void space_controller_clear(SpaceController *sc);

/* Refresh from GuiModel:
 * - If why_not context is cleared, clears everything and returns SPACE_MODEL_ERR_NO_CONTEXT.
 * - Otherwise collects into a new SpaceModel, swaps it in, and frees the old one.
 * - On failure, clears old/partial data and preserves status and engine_status.
 * - Preserves axes and clamps pins if m is unchanged; otherwise resets to default slice. */
SpaceModelStatus space_controller_refresh(SpaceController *sc, GuiModel *m);

/* Synchronize historical flag or clear if why_not context was cleared, without rerunning engine */
bool space_controller_sync_model_state(SpaceController *sc, const GuiModel *m);

/* Slice mutation (never reruns the engine; rejects invalid selections leaving slice unchanged) */
bool space_controller_set_slice(SpaceController *sc, const SpaceSliceSpec *spec);
bool space_controller_set_axes(SpaceController *sc, int axis_x, int axis_y);
bool space_controller_set_pin(SpaceController *sc, int resource, int value);

/* Safe read-only queries (views returned have model == NULL so no freed SpaceModel * is held) */
bool space_controller_has_data(const SpaceController *sc);
SpaceModelStatus space_controller_get_status(const SpaceController *sc);
WhyNotStatus space_controller_get_engine_status(const SpaceController *sc);
bool space_controller_is_historical(const SpaceController *sc);
int  space_controller_get_dimension_count(const SpaceController *sc);

bool space_controller_get_report(const SpaceController *sc, WhyNotReport *out_report);
bool space_controller_get_rejected_request(const SpaceController *sc,
                                           int *out_pid,
                                           int out_req[BANKER_MAX_RES],
                                           int *out_m);
bool space_controller_get_slice(const SpaceController *sc, SpaceSliceSpec *out_spec);

bool space_controller_get_1d_view(const SpaceController *sc, SpaceView1D *out_view);
bool space_controller_get_2d_view(const SpaceController *sc, SpaceView2D *out_view);

bool space_controller_is_1d_cell_safe(const SpaceController *sc, int x, bool *out_safe);
bool space_controller_is_2d_cell_safe(const SpaceController *sc, int x, int y, bool *out_safe);
bool space_controller_2d_to_vector(const SpaceController *sc,
                                   int x,
                                   int y,
                                   int out_vec[BANKER_MAX_RES]);

#endif /* GUI_SPACE_CONTROLLER_H */
