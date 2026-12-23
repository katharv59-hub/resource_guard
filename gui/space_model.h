/* ResourceGuard Request-Space Data Model & Layout Engine (M6.4.1).
 * Pure C11 — no GTK, Cairo, or threading dependencies.
 * Collects candidate safety results via gui_model_run_why_not() and
 * BankerWhyVisitor, stores safe/unsafe flags up to BANKER_WHY_MAX_CANDIDATES,
 * maps vectors <-> indices from report.search_bound, and builds 1D, 2D, and
 * 3D+ pinned 2D slice descriptors. */

#ifndef GUI_SPACE_MODEL_H
#define GUI_SPACE_MODEL_H

#include "model.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    SPACE_MODEL_OK = 0,
    SPACE_MODEL_ERR_BAD_INPUT,
    SPACE_MODEL_ERR_NO_CONTEXT,
    SPACE_MODEL_ERR_ENGINE,
    SPACE_MODEL_ERR_VISITOR_MISMATCH,
    SPACE_MODEL_ERR_ALLOC
} SpaceModelStatus;

typedef struct {
    bool             has_data;
    SpaceModelStatus status;
    WhyNotStatus     engine_status;
    int              pid;
    int              m;
    int              rejected_request[BANKER_MAX_RES];
    uint64_t         state_version;
    WhyNotReport     report;
    uint64_t         strides[BANKER_MAX_RES];
    uint8_t         *safe_bits;
    size_t           safe_bits_bytes;
} SpaceModel;

typedef struct {
    int axis_x;
    int axis_y;                     /* -1 for 1D */
    int pinned[BANKER_MAX_RES];     /* used for dimensions j != axis_x && j != axis_y */
} SpaceSliceSpec;

typedef struct {
    const SpaceModel *model;
    int  axis_x;
    int  width;                     /* search_bound[0] + 1 */
    int  max_x;                     /* search_bound[0] */
    bool rejected_in_view;
    int  rejected_x;
    bool nearest_safe_in_view;
    int  nearest_safe_x;
    bool comp_max_in_view;
    int  comp_max_x;
    bool comp_max_is_safe;
} SpaceView1D;

typedef struct {
    const SpaceModel *model;
    int            m;
    SpaceSliceSpec spec;
    int            width;           /* search_bound[axis_x] + 1 */
    int            height;          /* search_bound[axis_y] + 1 */
    int            max_x;           /* search_bound[axis_x] */
    int            max_y;           /* search_bound[axis_y] */
    bool           rejected_in_slice;
    int            rejected_x;
    int            rejected_y;
    bool           nearest_safe_in_slice;
    int            nearest_safe_x;
    int            nearest_safe_y;
    bool           comp_max_in_slice;
    int            comp_max_x;
    int            comp_max_y;
    bool           comp_max_is_safe;
} SpaceView2D;

/* Lifecycle */
void space_model_init(SpaceModel *sm);
void space_model_destroy(SpaceModel *sm);

/* Collect candidate vectors via gui_model_run_why_not() and BankerWhyVisitor.
 * On any non-WHY_OK engine return or error, sm is cleared (has_data == false)
 * and no partial data is exposed. */
SpaceModelStatus space_model_collect(SpaceModel *sm, GuiModel *m);

/* Vector <-> index mapping derived from report.search_bound */
bool space_model_vector_to_index(const SpaceModel *sm, const int vec[], uint64_t *out_index);
bool space_model_index_to_vector(const SpaceModel *sm, uint64_t index, int out_vec[BANKER_MAX_RES]);
bool space_model_is_candidate_safe(const SpaceModel *sm, const int vec[], bool *out_safe);
bool space_model_is_index_safe(const SpaceModel *sm, uint64_t index, bool *out_safe);

/* Slice configuration & validation */
bool space_model_default_slice(const SpaceModel *sm, SpaceSliceSpec *out_spec);
bool space_model_validate_slice(const SpaceModel *sm, const SpaceSliceSpec *spec);

/* 1D, 2D, and 3D+ pinned 2D slice views */
bool space_model_get_1d_view(const SpaceModel *sm, SpaceView1D *out_view);
bool space_model_get_2d_view(const SpaceModel *sm, SpaceView2D *out_view);
bool space_model_get_slice_view(const SpaceModel *sm, const SpaceSliceSpec *spec, SpaceView2D *out_view);

/* View coordinate queries */
bool space_model_view_1d_is_safe(const SpaceView1D *view, int x, bool *out_safe);
bool space_model_view_2d_is_safe(const SpaceView2D *view, int x, int y, bool *out_safe);
bool space_model_view_2d_to_vector(const SpaceView2D *view, int x, int y, int out_vec[BANKER_MAX_RES]);

#endif /* GUI_SPACE_MODEL_H */
