/* ResourceGuard Request-Space Data Model & Layout Engine — implementation.
 * Pure C11 — no GTK, Cairo, or threading dependencies. */

#include "space_model.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
    int  vec[BANKER_MAX_RES];
    bool safe;
} SpaceVisitorEntry;

typedef struct {
    int                m;
    SpaceVisitorEntry *entries;
    size_t             count;
    size_t             capacity;
    uint64_t           safe_count;
    bool               alloc_failed;
    bool               overflow;
} SpaceCollector;

static void space_model_reset_data(SpaceModel *sm) {
    if (!sm) return;
    free(sm->safe_bits);
    sm->safe_bits = NULL;
    sm->safe_bits_bytes = 0;
    sm->has_data = false;
    sm->pid = 0;
    sm->m = 0;
    sm->state_version = 0;
    memset(sm->rejected_request, 0, sizeof(sm->rejected_request));
    memset(&sm->report, 0, sizeof(sm->report));
    memset(sm->strides, 0, sizeof(sm->strides));
}

static void space_collect_visitor(const int request[BANKER_MAX_RES], bool safe, void *user_data) {
    SpaceCollector *col = (SpaceCollector *)user_data;
    if (!col || !request || col->alloc_failed || col->overflow) {
        return;
    }

    if ((uint64_t)col->count >= BANKER_WHY_MAX_CANDIDATES) {
        col->overflow = true;
        return;
    }

    if (col->count == col->capacity) {
        size_t new_cap = (col->capacity == 0) ? 64u : (col->capacity * 2u);
        if ((uint64_t)new_cap > BANKER_WHY_MAX_CANDIDATES) {
            new_cap = (size_t)BANKER_WHY_MAX_CANDIDATES;
        }
        SpaceVisitorEntry *grown =
            (SpaceVisitorEntry *)realloc(col->entries, new_cap * sizeof(SpaceVisitorEntry));
        if (!grown) {
            col->alloc_failed = true;
            return;
        }
        col->entries = grown;
        col->capacity = new_cap;
    }

    SpaceVisitorEntry *dst = &col->entries[col->count];
    memset(dst, 0, sizeof(*dst));
    /* Copy only the active resource vector elements inside the callback, as
     * request points to temporary engine storage valid only during this call. */
    memcpy(dst->vec, request, (size_t)col->m * sizeof(int));
    dst->safe = safe;
    col->count++;
    if (safe) {
        col->safe_count++;
    }
}

static bool compute_strides_from_bounds(const int bounds[BANKER_MAX_RES],
                                        int m,
                                        uint64_t out_strides[BANKER_MAX_RES],
                                        uint64_t *out_total) {
    if (!bounds || !out_strides || !out_total || m < 1 || m > BANKER_MAX_RES) {
        return false;
    }
    memset(out_strides, 0, sizeof(uint64_t) * BANKER_MAX_RES);

    uint64_t stride = 1ULL;
    for (int j = m - 1; j >= 0; j--) {
        if (bounds[j] < 0) {
            return false;
        }
        out_strides[j] = stride;
        uint64_t width = (uint64_t)bounds[j] + 1ULL;
        if (stride > BANKER_WHY_MAX_CANDIDATES / width) {
            return false;
        }
        stride *= width;
    }
    *out_total = stride;
    return true;
}

static bool bitset_get(const uint8_t *bits, uint64_t idx) {
    return (bits[idx >> 3] & (uint8_t)(1u << (idx & 7u))) != 0u;
}

static void bitset_set(uint8_t *bits, uint64_t idx) {
    bits[idx >> 3] |= (uint8_t)(1u << (idx & 7u));
}

static bool vector_matches_slice_pins(const int vec[BANKER_MAX_RES],
                                      int m,
                                      const SpaceSliceSpec *spec) {
    for (int j = 0; j < m; j++) {
        if (j == spec->axis_x || j == spec->axis_y) {
            continue;
        }
        if (vec[j] != spec->pinned[j]) {
            return false;
        }
    }
    return true;
}

void space_model_init(SpaceModel *sm) {
    if (!sm) return;
    memset(sm, 0, sizeof(*sm));
    sm->status = SPACE_MODEL_OK;
    sm->engine_status = WHY_OK;
}

void space_model_destroy(SpaceModel *sm) {
    if (!sm) return;
    space_model_reset_data(sm);
    sm->status = SPACE_MODEL_OK;
    sm->engine_status = WHY_OK;
}

SpaceModelStatus space_model_collect(SpaceModel *sm, GuiModel *m) {
    if (!sm || !m) {
        if (sm) {
            space_model_reset_data(sm);
            sm->status = SPACE_MODEL_ERR_BAD_INPUT;
        }
        return SPACE_MODEL_ERR_BAD_INPUT;
    }

    if (!gui_model_has_why_not(m)) {
        space_model_reset_data(sm);
        sm->status = SPACE_MODEL_ERR_NO_CONTEXT;
        sm->engine_status = WHY_ERR_BAD_STATE;
        return SPACE_MODEL_ERR_NO_CONTEXT;
    }

    GuiWhyNotContext ctx;
    if (!gui_model_get_why_not_context(m, &ctx) ||
        ctx.snapshot_state.m < 1 ||
        ctx.snapshot_state.m > BANKER_MAX_RES) {
        space_model_reset_data(sm);
        sm->status = SPACE_MODEL_ERR_BAD_INPUT;
        sm->engine_status = WHY_ERR_BAD_STATE;
        return SPACE_MODEL_ERR_BAD_INPUT;
    }

    SpaceCollector col;
    memset(&col, 0, sizeof(col));
    col.m = ctx.snapshot_state.m;

    WhyNotStatus st = gui_model_run_why_not(m, space_collect_visitor, &col);
    if (st != WHY_OK) {
        free(col.entries);
        space_model_reset_data(sm);
        sm->status = SPACE_MODEL_ERR_ENGINE;
        sm->engine_status = st;
        return SPACE_MODEL_ERR_ENGINE;
    }

    if (col.alloc_failed) {
        free(col.entries);
        space_model_reset_data(sm);
        sm->status = SPACE_MODEL_ERR_ALLOC;
        sm->engine_status = WHY_OK;
        return SPACE_MODEL_ERR_ALLOC;
    }

    GuiWhyNotContext after_ctx;
    if (!gui_model_get_why_not_context(m, &after_ctx) ||
        !after_ctx.analyzed ||
        after_ctx.status != WHY_OK) {
        free(col.entries);
        space_model_reset_data(sm);
        sm->status = SPACE_MODEL_ERR_ENGINE;
        sm->engine_status = WHY_ERR_BAD_STATE;
        return SPACE_MODEL_ERR_ENGINE;
    }

    uint64_t expected_total = 0;
    uint64_t strides[BANKER_MAX_RES];
    if (col.overflow ||
        after_ctx.report.candidate_count == 0 ||
        after_ctx.report.candidate_count > BANKER_WHY_MAX_CANDIDATES ||
        (uint64_t)col.count != after_ctx.report.candidate_count ||
        col.safe_count != after_ctx.report.safe_count ||
        !compute_strides_from_bounds(after_ctx.report.search_bound,
                                     after_ctx.snapshot_state.m,
                                     strides,
                                     &expected_total) ||
        expected_total != after_ctx.report.candidate_count) {
        free(col.entries);
        space_model_reset_data(sm);
        sm->status = SPACE_MODEL_ERR_VISITOR_MISMATCH;
        sm->engine_status = WHY_OK;
        return SPACE_MODEL_ERR_VISITOR_MISMATCH;
    }

    size_t bit_bytes = (size_t)((expected_total + 7ULL) / 8ULL);
    uint8_t *safe_bits = (uint8_t *)calloc(bit_bytes, 1u);
    uint8_t *seen_bits = (uint8_t *)calloc(bit_bytes, 1u);
    if (!safe_bits || !seen_bits) {
        free(safe_bits);
        free(seen_bits);
        free(col.entries);
        space_model_reset_data(sm);
        sm->status = SPACE_MODEL_ERR_ALLOC;
        sm->engine_status = WHY_OK;
        return SPACE_MODEL_ERR_ALLOC;
    }

    /* Populate stage into temporary bitsets before publishing into sm */
    SpaceModel staged;
    memset(&staged, 0, sizeof(staged));
    staged.has_data = true;
    staged.m = after_ctx.snapshot_state.m;
    staged.report = after_ctx.report;
    memcpy(staged.strides, strides, sizeof(strides));

    bool map_ok = true;
    for (size_t k = 0; k < col.count; k++) {
        uint64_t idx = 0;
        if (!space_model_vector_to_index(&staged, col.entries[k].vec, &idx) ||
            idx >= expected_total ||
            bitset_get(seen_bits, idx)) {
            map_ok = false;
            break;
        }
        bitset_set(seen_bits, idx);
        if (col.entries[k].safe) {
            bitset_set(safe_bits, idx);
        }
    }

    free(seen_bits);
    free(col.entries);

    if (!map_ok) {
        free(safe_bits);
        space_model_reset_data(sm);
        sm->status = SPACE_MODEL_ERR_VISITOR_MISMATCH;
        sm->engine_status = WHY_OK;
        return SPACE_MODEL_ERR_VISITOR_MISMATCH;
    }

    space_model_reset_data(sm);
    sm->has_data = true;
    sm->status = SPACE_MODEL_OK;
    sm->engine_status = WHY_OK;
    sm->pid = after_ctx.pid;
    sm->m = after_ctx.snapshot_state.m;
    memcpy(sm->rejected_request, after_ctx.request, (size_t)sm->m * sizeof(int));
    sm->state_version = after_ctx.state_version;
    sm->report = after_ctx.report;
    memcpy(sm->strides, strides, sizeof(strides));
    sm->safe_bits = safe_bits;
    sm->safe_bits_bytes = bit_bytes;
    return SPACE_MODEL_OK;
}

bool space_model_vector_to_index(const SpaceModel *sm, const int vec[], uint64_t *out_index) {
    if (!sm || !sm->has_data || !vec || !out_index || sm->m < 1 || sm->m > BANKER_MAX_RES) {
        return false;
    }
    uint64_t idx = 0;
    for (int j = 0; j < sm->m; j++) {
        if (vec[j] < 0 || vec[j] > sm->report.search_bound[j]) {
            return false;
        }
        idx += (uint64_t)vec[j] * sm->strides[j];
    }
    if (idx >= sm->report.candidate_count) {
        return false;
    }
    *out_index = idx;
    return true;
}

bool space_model_index_to_vector(const SpaceModel *sm, uint64_t index, int out_vec[BANKER_MAX_RES]) {
    if (!sm || !sm->has_data || !out_vec || sm->m < 1 || sm->m > BANKER_MAX_RES) {
        return false;
    }
    if (index >= sm->report.candidate_count) {
        return false;
    }
    memset(out_vec, 0, sizeof(int) * BANKER_MAX_RES);
    for (int j = 0; j < sm->m; j++) {
        uint64_t width = (uint64_t)sm->report.search_bound[j] + 1ULL;
        out_vec[j] = (int)((index / sm->strides[j]) % width);
    }
    return true;
}

bool space_model_is_candidate_safe(const SpaceModel *sm, const int vec[], bool *out_safe) {
    if (!sm || !sm->has_data || !sm->safe_bits || !vec || !out_safe) {
        return false;
    }
    uint64_t idx = 0;
    if (!space_model_vector_to_index(sm, vec, &idx)) {
        return false;
    }
    *out_safe = bitset_get(sm->safe_bits, idx);
    return true;
}

bool space_model_is_index_safe(const SpaceModel *sm, uint64_t index, bool *out_safe) {
    if (!sm || !sm->has_data || !sm->safe_bits || !out_safe) {
        return false;
    }
    if (index >= sm->report.candidate_count) {
        return false;
    }
    *out_safe = bitset_get(sm->safe_bits, index);
    return true;
}

bool space_model_default_slice(const SpaceModel *sm, SpaceSliceSpec *out_spec) {
    if (!sm || !sm->has_data || !out_spec || sm->m < 1 || sm->m > BANKER_MAX_RES) {
        return false;
    }
    memset(out_spec, 0, sizeof(*out_spec));
    out_spec->axis_x = 0;
    out_spec->axis_y = (sm->m >= 2) ? 1 : -1;
    for (int j = 0; j < sm->m; j++) {
        if (j == out_spec->axis_x || j == out_spec->axis_y) {
            out_spec->pinned[j] = 0;
        } else {
            int val = sm->rejected_request[j];
            if (val < 0) val = 0;
            if (val > sm->report.search_bound[j]) val = sm->report.search_bound[j];
            out_spec->pinned[j] = val;
        }
    }
    return true;
}

bool space_model_validate_slice(const SpaceModel *sm, const SpaceSliceSpec *spec) {
    if (!sm || !sm->has_data || !spec || sm->m < 1 || sm->m > BANKER_MAX_RES) {
        return false;
    }
    if (sm->m == 1) {
        return (spec->axis_x == 0 && spec->axis_y < 0);
    }
    if (spec->axis_x < 0 || spec->axis_x >= sm->m ||
        spec->axis_y < 0 || spec->axis_y >= sm->m ||
        spec->axis_x == spec->axis_y) {
        return false;
    }
    for (int j = 0; j < sm->m; j++) {
        if (j == spec->axis_x || j == spec->axis_y) {
            continue;
        }
        if (spec->pinned[j] < 0 || spec->pinned[j] > sm->report.search_bound[j]) {
            return false;
        }
    }
    return true;
}

bool space_model_get_1d_view(const SpaceModel *sm, SpaceView1D *out_view) {
    if (!sm || !sm->has_data || !out_view || sm->m != 1) {
        return false;
    }
    memset(out_view, 0, sizeof(*out_view));
    out_view->model = sm;
    out_view->axis_x = 0;
    out_view->max_x = sm->report.search_bound[0];
    out_view->width = out_view->max_x + 1;

    out_view->rejected_in_view = true;
    out_view->rejected_x = sm->rejected_request[0];

    if (sm->report.has_nearest_safe_request) {
        out_view->nearest_safe_in_view = true;
        out_view->nearest_safe_x = sm->report.nearest_safe_request[0];
    }

    if (sm->report.has_safe_request) {
        out_view->comp_max_in_view = true;
        out_view->comp_max_x = sm->report.componentwise_max[0];
        out_view->comp_max_is_safe = sm->report.componentwise_max_is_safe;
    }

    return true;
}

bool space_model_get_2d_view(const SpaceModel *sm, SpaceView2D *out_view) {
    if (!sm || !sm->has_data || !out_view || sm->m != 2) {
        return false;
    }
    SpaceSliceSpec spec;
    memset(&spec, 0, sizeof(spec));
    spec.axis_x = 0;
    spec.axis_y = 1;
    return space_model_get_slice_view(sm, &spec, out_view);
}

bool space_model_get_slice_view(const SpaceModel *sm,
                                const SpaceSliceSpec *spec,
                                SpaceView2D *out_view) {
    if (!sm || !sm->has_data || !spec || !out_view || sm->m < 2) {
        return false;
    }
    if (!space_model_validate_slice(sm, spec)) {
        return false;
    }

    memset(out_view, 0, sizeof(*out_view));
    out_view->model = sm;
    out_view->m = sm->m;
    out_view->spec = *spec;
    out_view->max_x = sm->report.search_bound[spec->axis_x];
    out_view->max_y = sm->report.search_bound[spec->axis_y];
    out_view->width = out_view->max_x + 1;
    out_view->height = out_view->max_y + 1;

    if (vector_matches_slice_pins(sm->rejected_request, sm->m, spec)) {
        out_view->rejected_in_slice = true;
        out_view->rejected_x = sm->rejected_request[spec->axis_x];
        out_view->rejected_y = sm->rejected_request[spec->axis_y];
    }

    if (sm->report.has_nearest_safe_request &&
        vector_matches_slice_pins(sm->report.nearest_safe_request, sm->m, spec)) {
        out_view->nearest_safe_in_slice = true;
        out_view->nearest_safe_x = sm->report.nearest_safe_request[spec->axis_x];
        out_view->nearest_safe_y = sm->report.nearest_safe_request[spec->axis_y];
    }

    out_view->comp_max_is_safe =
        sm->report.has_safe_request ? sm->report.componentwise_max_is_safe : false;
    if (sm->report.has_safe_request &&
        vector_matches_slice_pins(sm->report.componentwise_max, sm->m, spec)) {
        out_view->comp_max_in_slice = true;
        out_view->comp_max_x = sm->report.componentwise_max[spec->axis_x];
        out_view->comp_max_y = sm->report.componentwise_max[spec->axis_y];
    }

    return true;
}

bool space_model_view_1d_is_safe(const SpaceView1D *view, int x, bool *out_safe) {
    if (!view || !view->model || !view->model->has_data || view->model->m != 1 || !out_safe) {
        return false;
    }
    if (x < 0 || x > view->max_x) {
        return false;
    }
    int vec[BANKER_MAX_RES] = {0};
    vec[0] = x;
    return space_model_is_candidate_safe(view->model, vec, out_safe);
}

bool space_model_view_2d_to_vector(const SpaceView2D *view,
                                   int x,
                                   int y,
                                   int out_vec[BANKER_MAX_RES]) {
    if (!view || !view->model || !view->model->has_data || !out_vec ||
        view->m < 2 || view->m > BANKER_MAX_RES) {
        return false;
    }
    if (x < 0 || x > view->max_x || y < 0 || y > view->max_y) {
        return false;
    }
    memset(out_vec, 0, sizeof(int) * BANKER_MAX_RES);
    for (int j = 0; j < view->m; j++) {
        out_vec[j] = view->spec.pinned[j];
    }
    out_vec[view->spec.axis_x] = x;
    out_vec[view->spec.axis_y] = y;
    return true;
}

bool space_model_view_2d_is_safe(const SpaceView2D *view, int x, int y, bool *out_safe) {
    if (!view || !out_safe) {
        return false;
    }
    int vec[BANKER_MAX_RES];
    if (!space_model_view_2d_to_vector(view, x, y, vec)) {
        return false;
    }
    return space_model_is_candidate_safe(view->model, vec, out_safe);
}
