/* ResourceGuard Request-Space Refresh & State Controller — implementation.
 * Pure C11 — no GTK, Cairo, or threading dependencies. */

#include "space_controller.h"
#include <stdlib.h>
#include <string.h>

static void free_owned_model(SpaceController *sc) {
    if (!sc) return;
    if (sc->model) {
        space_model_destroy(sc->model);
        free(sc->model);
        sc->model = NULL;
    }
}

void space_controller_init(SpaceController *sc) {
    if (!sc) return;
    memset(sc, 0, sizeof(*sc));
    sc->status = SPACE_MODEL_OK;
    sc->engine_status = WHY_OK;
}

void space_controller_destroy(SpaceController *sc) {
    if (!sc) return;
    free_owned_model(sc);
    memset(&sc->slice, 0, sizeof(sc->slice));
    sc->has_slice = false;
    sc->is_historical = false;
    sc->status = SPACE_MODEL_OK;
    sc->engine_status = WHY_OK;
}

void space_controller_clear(SpaceController *sc) {
    if (!sc) return;
    free_owned_model(sc);
    memset(&sc->slice, 0, sizeof(sc->slice));
    sc->has_slice = false;
    sc->is_historical = false;
    sc->status = SPACE_MODEL_ERR_NO_CONTEXT;
    sc->engine_status = WHY_ERR_BAD_STATE;
}

SpaceModelStatus space_controller_refresh(SpaceController *sc, GuiModel *m) {
    if (!sc || !m) {
        if (sc) {
            free_owned_model(sc);
            memset(&sc->slice, 0, sizeof(sc->slice));
            sc->has_slice = false;
            sc->is_historical = false;
            sc->status = SPACE_MODEL_ERR_BAD_INPUT;
            sc->engine_status = WHY_ERR_BAD_STATE;
        }
        return SPACE_MODEL_ERR_BAD_INPUT;
    }

    if (!gui_model_has_why_not(m)) {
        space_controller_clear(sc);
        return SPACE_MODEL_ERR_NO_CONTEXT;
    }

    SpaceModel *next = (SpaceModel *)calloc(1u, sizeof(SpaceModel));
    if (!next) {
        free_owned_model(sc);
        memset(&sc->slice, 0, sizeof(sc->slice));
        sc->has_slice = false;
        sc->is_historical = false;
        sc->status = SPACE_MODEL_ERR_ALLOC;
        sc->engine_status = WHY_OK;
        return SPACE_MODEL_ERR_ALLOC;
    }

    space_model_init(next);
    SpaceModelStatus st = space_model_collect(next, m);
    if (st != SPACE_MODEL_OK) {
        WhyNotStatus eng_st = next->engine_status;
        space_model_destroy(next);
        free(next);

        /* Expose zero old or partial data on failure while preserving status codes */
        free_owned_model(sc);
        memset(&sc->slice, 0, sizeof(sc->slice));
        sc->has_slice = false;
        sc->is_historical = false;
        sc->status = st;
        sc->engine_status = eng_st;
        return st;
    }

    SpaceSliceSpec next_slice;
    memset(&next_slice, 0, sizeof(next_slice));

    if (sc->has_slice && sc->model && sc->model->has_data && sc->model->m == next->m) {
        /* Same dimension count: preserve chosen axes and clamp pins to new bounds */
        next_slice.axis_x = sc->slice.axis_x;
        next_slice.axis_y = sc->slice.axis_y;
        for (int j = 0; j < next->m; j++) {
            if (j == next_slice.axis_x || j == next_slice.axis_y) {
                next_slice.pinned[j] = 0;
            } else {
                int p = sc->slice.pinned[j];
                if (p < 0) p = 0;
                if (p > next->report.search_bound[j]) p = next->report.search_bound[j];
                next_slice.pinned[j] = p;
            }
        }
        if (!space_model_validate_slice(next, &next_slice)) {
            space_model_default_slice(next, &next_slice);
        }
    } else {
        space_model_default_slice(next, &next_slice);
    }

    SpaceModel *old = sc->model;
    sc->model = next;
    if (old) {
        space_model_destroy(old);
        free(old);
    }

    sc->slice = next_slice;
    sc->has_slice = true;
    sc->status = SPACE_MODEL_OK;
    sc->engine_status = WHY_OK;
    sc->is_historical = gui_model_is_why_not_stale(m);
    return SPACE_MODEL_OK;
}

bool space_controller_sync_model_state(SpaceController *sc, const GuiModel *m) {
    if (!sc) return false;
    if (!m || !gui_model_has_why_not(m)) {
        space_controller_clear(sc);
        return false;
    }
    if (!sc->model || !sc->model->has_data) {
        return false;
    }

    GuiWhyNotContext ctx;
    if (!gui_model_get_why_not_context(m, &ctx) ||
        ctx.pid != sc->model->pid ||
        ctx.snapshot_state.m != sc->model->m ||
        ctx.state_version != sc->model->state_version ||
        memcmp(ctx.request, sc->model->rejected_request,
               (size_t)sc->model->m * sizeof(int)) != 0) {
        /* Context was replaced or re-evaluated: clear stale controller data
         * and signal caller that a full refresh is needed. */
        space_controller_clear(sc);
        return false;
    }

    sc->is_historical = gui_model_is_why_not_stale(m);
    return true;
}

bool space_controller_set_slice(SpaceController *sc, const SpaceSliceSpec *spec) {
    if (!sc || !sc->model || !sc->model->has_data || !spec) {
        return false;
    }
    if (!space_model_validate_slice(sc->model, spec)) {
        return false;
    }

    SpaceSliceSpec normalized;
    memset(&normalized, 0, sizeof(normalized));
    normalized.axis_x = spec->axis_x;
    normalized.axis_y = spec->axis_y;
    for (int j = 0; j < sc->model->m; j++) {
        if (j != normalized.axis_x && j != normalized.axis_y) {
            normalized.pinned[j] = spec->pinned[j];
        }
    }
    sc->slice = normalized;
    sc->has_slice = true;
    return true;
}

bool space_controller_set_axes(SpaceController *sc, int axis_x, int axis_y) {
    if (!sc || !sc->model || !sc->model->has_data || !sc->has_slice || sc->model->m < 2) {
        return false;
    }
    SpaceSliceSpec candidate = sc->slice;
    candidate.axis_x = axis_x;
    candidate.axis_y = axis_y;
    for (int j = 0; j < sc->model->m; j++) {
        if (j == axis_x || j == axis_y) {
            candidate.pinned[j] = 0;
        } else if (j == sc->slice.axis_x || j == sc->slice.axis_y) {
            /* Dimension turned from an axis into a pinned dimension:
             * pin to the rejected request coordinate clamped to [0, search_bound[j]]. */
            int p = sc->model->rejected_request[j];
            if (p < 0) p = 0;
            if (p > sc->model->report.search_bound[j]) {
                p = sc->model->report.search_bound[j];
            }
            candidate.pinned[j] = p;
        }
    }
    if (!space_model_validate_slice(sc->model, &candidate)) {
        return false;
    }
    sc->slice = candidate;
    return true;
}

bool space_controller_set_pin(SpaceController *sc, int resource, int value) {
    if (!sc || !sc->model || !sc->model->has_data || !sc->has_slice || sc->model->m < 3) {
        return false;
    }
    if (resource < 0 || resource >= sc->model->m ||
        resource == sc->slice.axis_x || resource == sc->slice.axis_y) {
        return false;
    }
    SpaceSliceSpec candidate = sc->slice;
    candidate.pinned[resource] = value;
    if (!space_model_validate_slice(sc->model, &candidate)) {
        return false;
    }
    sc->slice = candidate;
    return true;
}

bool space_controller_has_data(const SpaceController *sc) {
    return sc && sc->model && sc->model->has_data && sc->has_slice;
}

SpaceModelStatus space_controller_get_status(const SpaceController *sc) {
    return sc ? sc->status : SPACE_MODEL_ERR_BAD_INPUT;
}

WhyNotStatus space_controller_get_engine_status(const SpaceController *sc) {
    return sc ? sc->engine_status : WHY_ERR_BAD_STATE;
}

bool space_controller_is_historical(const SpaceController *sc) {
    return space_controller_has_data(sc) && sc->is_historical;
}

int space_controller_get_dimension_count(const SpaceController *sc) {
    if (!space_controller_has_data(sc)) return 0;
    return sc->model->m;
}

bool space_controller_get_report(const SpaceController *sc, WhyNotReport *out_report) {
    if (!space_controller_has_data(sc) || !out_report) {
        return false;
    }
    *out_report = sc->model->report;
    return true;
}

bool space_controller_get_rejected_request(const SpaceController *sc,
                                           int *out_pid,
                                           int out_req[BANKER_MAX_RES],
                                           int *out_m) {
    if (!space_controller_has_data(sc)) {
        return false;
    }
    if (out_pid) *out_pid = sc->model->pid;
    if (out_m)   *out_m   = sc->model->m;
    if (out_req) {
        memset(out_req, 0, sizeof(int) * BANKER_MAX_RES);
        memcpy(out_req, sc->model->rejected_request, (size_t)sc->model->m * sizeof(int));
    }
    return true;
}

bool space_controller_get_slice(const SpaceController *sc, SpaceSliceSpec *out_spec) {
    if (!space_controller_has_data(sc) || !out_spec) {
        return false;
    }
    *out_spec = sc->slice;
    return true;
}

bool space_controller_get_1d_view(const SpaceController *sc, SpaceView1D *out_view) {
    if (!space_controller_has_data(sc) || !out_view) {
        return false;
    }
    if (!space_model_get_1d_view(sc->model, out_view)) {
        return false;
    }
    /* Never hand out a pointer to the owned SpaceModel */
    out_view->model = NULL;
    return true;
}

bool space_controller_get_2d_view(const SpaceController *sc, SpaceView2D *out_view) {
    if (!space_controller_has_data(sc) || !out_view) {
        return false;
    }
    if (!space_model_get_slice_view(sc->model, &sc->slice, out_view)) {
        return false;
    }
    /* Never hand out a pointer to the owned SpaceModel */
    out_view->model = NULL;
    return true;
}

bool space_controller_is_1d_cell_safe(const SpaceController *sc, int x, bool *out_safe) {
    if (!space_controller_has_data(sc) || !out_safe || sc->model->m != 1) {
        return false;
    }
    SpaceView1D view;
    if (!space_model_get_1d_view(sc->model, &view)) {
        return false;
    }
    return space_model_view_1d_is_safe(&view, x, out_safe);
}

bool space_controller_is_2d_cell_safe(const SpaceController *sc, int x, int y, bool *out_safe) {
    if (!space_controller_has_data(sc) || !out_safe || sc->model->m < 2) {
        return false;
    }
    SpaceView2D view;
    if (!space_model_get_slice_view(sc->model, &sc->slice, &view)) {
        return false;
    }
    return space_model_view_2d_is_safe(&view, x, y, out_safe);
}

bool space_controller_2d_to_vector(const SpaceController *sc,
                                   int x,
                                   int y,
                                   int out_vec[BANKER_MAX_RES]) {
    if (!space_controller_has_data(sc) || !out_vec || sc->model->m < 2) {
        return false;
    }
    SpaceView2D view;
    if (!space_model_get_slice_view(sc->model, &sc->slice, &view)) {
        return false;
    }
    return space_model_view_2d_to_vector(&view, x, y, out_vec);
}
