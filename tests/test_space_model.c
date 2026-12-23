/* ResourceGuard Request-Space Data Model & Layout Engine Test Suite (M6.4.1).
 * Pure C11 — no GTK or Cairo. Covers 1D, 2D, and 3D+ resource spaces,
 * zero bounds, exact 100,000 limit, oversized searches, out-of-range pins,
 * unsafe componentwise_max preservation, non-WHY_OK no-partial-data guarantee,
 * vector <-> index bijections, and full agreement with WhyNotReport counts. */

#include "space_model.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void init_custom_model(GuiModel *m, const BankerState *s) {
    gui_model_init(m);
    m->current_state = *s;
    m->original_state = *s;
    m->draft_state = *s;
    m->is_loaded = true;
    m->state_version = 1;
    assert(gui_model_validate_draft(m) == BANKER_OK);
}

static void verify_bijection_and_counts(const SpaceModel *sm) {
    assert(sm->has_data);
    assert(sm->status == SPACE_MODEL_OK);
    assert(sm->engine_status == WHY_OK);
    assert(sm->report.candidate_count >= 1ULL);
    assert(sm->report.candidate_count <= BANKER_WHY_MAX_CANDIDATES);

    uint64_t safe_seen = 0;
    for (uint64_t idx = 0; idx < sm->report.candidate_count; idx++) {
        int vec[BANKER_MAX_RES];
        uint64_t roundtrip = 0;
        bool safe_by_idx = false;
        bool safe_by_vec = false;

        assert(space_model_index_to_vector(sm, idx, vec));
        assert(space_model_vector_to_index(sm, vec, &roundtrip));
        assert(roundtrip == idx);
        assert(space_model_is_index_safe(sm, idx, &safe_by_idx));
        assert(space_model_is_candidate_safe(sm, vec, &safe_by_vec));
        assert(safe_by_idx == safe_by_vec);
        if (safe_by_idx) {
            safe_seen++;
        }
    }
    assert(safe_seen == sm->report.safe_count);
    assert(sm->report.candidate_count - safe_seen == sm->report.unsafe_count);
}

static void test_empty_and_no_context(void) {
    printf("[TEST 1/7] Empty SpaceModel and missing Why-not context...\n");
    SpaceModel sm;
    space_model_init(&sm);
    assert(!sm.has_data);

    GuiModel m;
    gui_model_init_demo(&m);

    assert(space_model_collect(&sm, NULL) == SPACE_MODEL_ERR_BAD_INPUT);
    assert(!sm.has_data);

    assert(space_model_collect(&sm, &m) == SPACE_MODEL_ERR_NO_CONTEXT);
    assert(!sm.has_data);
    assert(sm.engine_status == WHY_ERR_BAD_STATE);

    int vec[BANKER_MAX_RES] = {0};
    uint64_t idx = 999;
    bool safe = true;
    SpaceView1D v1;
    SpaceView2D v2;
    SpaceSliceSpec spec;

    assert(!space_model_vector_to_index(&sm, vec, &idx));
    assert(!space_model_index_to_vector(&sm, 0, vec));
    assert(!space_model_is_candidate_safe(&sm, vec, &safe));
    assert(!space_model_is_index_safe(&sm, 0, &safe));
    assert(!space_model_default_slice(&sm, &spec));
    assert(!space_model_get_1d_view(&sm, &v1));
    assert(!space_model_get_2d_view(&sm, &v2));

    space_model_destroy(&sm);
}

static void test_1d_view_and_zero_safe(void) {
    printf("[TEST 2/7] 1D view and 0-safe-vector edge case...\n");

    /* Part A: 1D with 8 safe vectors (0..7) and 1 unsafe vector (8) */
    BankerState s;
    banker_init(&s, 2, 1);
    s.total[0] = 10;
    s.available[0] = 8;
    s.alloc[0][0] = 0; s.max[0][0] = 9;
    s.alloc[1][0] = 2; s.max[1][0] = 3;

    GuiModel m;
    init_custom_model(&m, &s);

    int req[BANKER_MAX_RES] = {8};
    assert(gui_model_submit_request(&m, 0, req, NULL) == REQ_DENIED_UNSAFE);

    SpaceModel sm;
    space_model_init(&sm);
    assert(space_model_collect(&sm, &m) == SPACE_MODEL_OK);
    assert(sm.m == 1);
    assert(sm.report.search_bound[0] == 8);
    assert(sm.report.candidate_count == 9ULL);
    assert(sm.report.safe_count == 8ULL);
    verify_bijection_and_counts(&sm);

    SpaceView1D v1;
    assert(space_model_get_1d_view(&sm, &v1));
    assert(v1.width == 9);
    assert(v1.max_x == 8);
    assert(v1.rejected_in_view && v1.rejected_x == 8);
    assert(v1.nearest_safe_in_view && v1.nearest_safe_x == 7);
    assert(v1.comp_max_in_view && v1.comp_max_x == 7 && v1.comp_max_is_safe);

    for (int x = 0; x <= 8; x++) {
        bool safe = false;
        assert(space_model_view_1d_is_safe(&v1, x, &safe));
        assert(safe == (x < 8));
    }
    bool dummy = false;
    assert(!space_model_view_1d_is_safe(&v1, -1, &dummy));
    assert(!space_model_view_1d_is_safe(&v1, 9, &dummy));

    SpaceView2D v2;
    assert(!space_model_get_2d_view(&sm, &v2));

    /* Part B: 1D already-unsafe state -> 0 safe vectors */
    BankerState s2;
    banker_init(&s2, 2, 1);
    s2.total[0] = 4;
    s2.available[0] = 1;
    s2.alloc[0][0] = 1; s2.max[0][0] = 4;
    s2.alloc[1][0] = 2; s2.max[1][0] = 4;

    init_custom_model(&m, &s2);
    int req2[BANKER_MAX_RES] = {1};
    assert(gui_model_submit_request(&m, 0, req2, NULL) == REQ_DENIED_UNSAFE);
    assert(space_model_collect(&sm, &m) == SPACE_MODEL_OK);
    assert(sm.report.candidate_count == 2ULL);
    assert(sm.report.safe_count == 0ULL);
    verify_bijection_and_counts(&sm);

    assert(space_model_get_1d_view(&sm, &v1));
    assert(v1.width == 2);
    assert(v1.rejected_in_view && v1.rejected_x == 1);
    assert(!v1.nearest_safe_in_view);
    assert(!v1.comp_max_in_view);
    assert(!v1.comp_max_is_safe);

    space_model_destroy(&sm);
}

static void test_2d_view_and_unsafe_componentwise_max(void) {
    printf("[TEST 3/7] 2D view and unsafe componentwise_max preservation...\n");

    /* P0 requests [2,2]: [0,0], [1,0], [0,1] are safe; [1,1] is UNSAFE!
     * Therefore componentwise_max == [1,1] with componentwise_max_is_safe == false. */
    BankerState s;
    banker_init(&s, 3, 2);
    s.total[0] = 4; s.total[1] = 4;
    s.available[0] = 2; s.available[1] = 2;
    s.alloc[0][0] = 0; s.alloc[0][1] = 0; s.max[0][0] = 3; s.max[0][1] = 3;
    s.alloc[1][0] = 1; s.alloc[1][1] = 1; s.max[1][0] = 3; s.max[1][1] = 2;
    s.alloc[2][0] = 1; s.alloc[2][1] = 1; s.max[2][0] = 2; s.max[2][1] = 3;

    GuiModel m;
    init_custom_model(&m, &s);

    int req[BANKER_MAX_RES] = {2, 2};
    assert(gui_model_submit_request(&m, 0, req, NULL) == REQ_DENIED_UNSAFE);

    SpaceModel sm;
    space_model_init(&sm);
    assert(space_model_collect(&sm, &m) == SPACE_MODEL_OK);
    assert(sm.m == 2);
    assert(sm.report.search_bound[0] == 2 && sm.report.search_bound[1] == 2);
    assert(sm.report.candidate_count == 9ULL);
    assert(sm.report.safe_count == 3ULL);
    assert(sm.report.has_safe_request);
    assert(sm.report.componentwise_max[0] == 1 && sm.report.componentwise_max[1] == 1);
    assert(!sm.report.componentwise_max_is_safe);
    verify_bijection_and_counts(&sm);

    SpaceView1D v1;
    assert(!space_model_get_1d_view(&sm, &v1));

    SpaceView2D v2;
    assert(space_model_get_2d_view(&sm, &v2));
    assert(v2.width == 3 && v2.height == 3);
    assert(v2.rejected_in_slice && v2.rejected_x == 2 && v2.rejected_y == 2);
    assert(v2.nearest_safe_in_slice && v2.nearest_safe_x == 1 && v2.nearest_safe_y == 0);
    assert(v2.comp_max_in_slice && v2.comp_max_x == 1 && v2.comp_max_y == 1);
    assert(!v2.comp_max_is_safe);

    uint64_t safe_cells = 0;
    for (int y = 0; y < v2.height; y++) {
        for (int x = 0; x < v2.width; x++) {
            bool safe = false;
            assert(space_model_view_2d_is_safe(&v2, x, y, &safe));
            bool expected = ((x == 0 && y == 0) || (x == 1 && y == 0) || (x == 0 && y == 1));
            assert(safe == expected);
            if (safe) safe_cells++;
        }
    }
    assert(safe_cells == sm.report.safe_count);

    space_model_destroy(&sm);
}

static void test_zero_bounds_2d_and_3d(void) {
    printf("[TEST 4/7] Zero bounds in 2D and 3D spaces...\n");

    /* 2D with search_bound = [0, 3] */
    BankerState s2;
    banker_init(&s2, 3, 2);
    s2.total[0] = 2; s2.total[1] = 4;
    s2.available[0] = 0; s2.available[1] = 3;
    s2.alloc[0][0] = 0; s2.alloc[0][1] = 0; s2.max[0][0] = 0; s2.max[0][1] = 4;
    s2.alloc[1][0] = 1; s2.alloc[1][1] = 1; s2.max[1][0] = 2; s2.max[1][1] = 4;
    s2.alloc[2][0] = 1; s2.alloc[2][1] = 0; s2.max[2][0] = 2; s2.max[2][1] = 4;

    GuiModel m;
    init_custom_model(&m, &s2);
    int req2[BANKER_MAX_RES] = {0, 3};
    assert(gui_model_submit_request(&m, 0, req2, NULL) == REQ_DENIED_UNSAFE);

    SpaceModel sm;
    space_model_init(&sm);
    assert(space_model_collect(&sm, &m) == SPACE_MODEL_OK);
    assert(sm.report.search_bound[0] == 0 && sm.report.search_bound[1] == 3);
    assert(sm.report.candidate_count == 4ULL);
    verify_bijection_and_counts(&sm);

    SpaceView2D v2;
    assert(space_model_get_2d_view(&sm, &v2));
    assert(v2.width == 1 && v2.height == 4);
    assert(v2.rejected_in_slice && v2.rejected_x == 0 && v2.rejected_y == 3);

    /* 3D with search_bound[1] == 0 */
    BankerState s3;
    banker_init(&s3, 3, 3);
    s3.total[0] = 3; s3.total[1] = 2; s3.total[2] = 3;
    s3.available[0] = 2; s3.available[1] = 0; s3.available[2] = 2;
    s3.alloc[0][0] = 0; s3.alloc[0][1] = 0; s3.alloc[0][2] = 0;
    s3.max[0][0]   = 2; s3.max[0][1]   = 0; s3.max[0][2]   = 2;
    s3.alloc[1][0] = 1; s3.alloc[1][1] = 1; s3.alloc[1][2] = 1;
    s3.max[1][0]   = 3; s3.max[1][1]   = 2; s3.max[1][2]   = 3;
    s3.alloc[2][0] = 0; s3.alloc[2][1] = 1; s3.alloc[2][2] = 0;
    s3.max[2][0]   = 3; s3.max[2][1]   = 2; s3.max[2][2]   = 3;

    init_custom_model(&m, &s3);
    int req3[BANKER_MAX_RES] = {2, 0, 2};
    assert(gui_model_submit_request(&m, 0, req3, NULL) == REQ_DENIED_UNSAFE);

    assert(space_model_collect(&sm, &m) == SPACE_MODEL_OK);
    assert(sm.report.search_bound[0] == 2);
    assert(sm.report.search_bound[1] == 0);
    assert(sm.report.search_bound[2] == 2);
    assert(sm.report.candidate_count == 9ULL);
    verify_bijection_and_counts(&sm);

    SpaceSliceSpec spec;
    memset(&spec, 0, sizeof(spec));
    spec.axis_x = 0;
    spec.axis_y = 2;
    spec.pinned[1] = 0;
    assert(space_model_validate_slice(&sm, &spec));
    assert(space_model_get_slice_view(&sm, &spec, &v2));
    assert(v2.width == 3 && v2.height == 3);
    assert(v2.rejected_in_slice && v2.rejected_x == 2 && v2.rejected_y == 2);

    /* Out-of-range pin on zero-bound dimension */
    spec.pinned[1] = 1;
    assert(!space_model_validate_slice(&sm, &spec));
    assert(!space_model_get_slice_view(&sm, &spec, &v2));

    space_model_destroy(&sm);
}

static void test_3d_and_4d_slices_and_pins(void) {
    printf("[TEST 5/7] 3D demo slices, 4D slices, marker presence, and out-of-range pins...\n");

    /* Demo scenario: P4 requests [3, 3, 0] -> 32 candidates, 24 safe, bound [3, 3, 1],
     * nearest_safe = [3, 2, 0], comp_max = [3, 2, 1] (safe). */
    GuiModel m;
    gui_model_init_demo(&m);
    int req_demo[BANKER_MAX_RES] = {3, 3, 0};
    assert(gui_model_submit_request(&m, 4, req_demo, NULL) == REQ_DENIED_UNSAFE);

    /* Also test snapshot isolation: grant P1 [1, 0, 2] after rejection so state_version advances */
    int req_grant[BANKER_MAX_RES] = {1, 0, 2};
    assert(gui_model_submit_request(&m, 1, req_grant, NULL) == REQ_GRANTED);

    SpaceModel sm;
    space_model_init(&sm);
    assert(space_model_collect(&sm, &m) == SPACE_MODEL_OK);
    assert(sm.m == 3);
    assert(sm.report.candidate_count == 32ULL);
    assert(sm.report.safe_count == 24ULL);
    verify_bijection_and_counts(&sm);

    /* Default slice: axis_x=0, axis_y=1, pinned[2]=0 */
    SpaceSliceSpec def_spec;
    assert(space_model_default_slice(&sm, &def_spec));
    assert(def_spec.axis_x == 0 && def_spec.axis_y == 1 && def_spec.pinned[2] == 0);

    SpaceView2D slice0;
    assert(space_model_get_slice_view(&sm, &def_spec, &slice0));
    assert(slice0.width == 4 && slice0.height == 4);
    assert(slice0.rejected_in_slice && slice0.rejected_x == 3 && slice0.rejected_y == 3);
    assert(slice0.nearest_safe_in_slice && slice0.nearest_safe_x == 3 && slice0.nearest_safe_y == 2);
    assert(!slice0.comp_max_in_slice); /* comp_max has z=1, current slice has z=0 */
    assert(slice0.comp_max_is_safe);

    /* Slice z=1: comp_max is in slice; rejected and nearest_safe are not */
    SpaceSliceSpec spec1 = def_spec;
    spec1.pinned[2] = 1;
    SpaceView2D slice1;
    assert(space_model_get_slice_view(&sm, &spec1, &slice1));
    assert(!slice1.rejected_in_slice);
    assert(!slice1.nearest_safe_in_slice);
    assert(slice1.comp_max_in_slice && slice1.comp_max_x == 3 && slice1.comp_max_y == 2);
    assert(slice1.comp_max_is_safe);

    /* Sum safe cells across z=0 and z=1 slices -> must equal report.safe_count (24) */
    uint64_t sum_safe = 0;
    for (int y = 0; y < slice0.height; y++) {
        for (int x = 0; x < slice0.width; x++) {
            bool s_a = false, s_b = false;
            assert(space_model_view_2d_is_safe(&slice0, x, y, &s_a));
            assert(space_model_view_2d_is_safe(&slice1, x, y, &s_b));
            if (s_a) sum_safe++;
            if (s_b) sum_safe++;
        }
    }
    assert(sum_safe == sm.report.safe_count);

    /* Swap axes (axis_x = 1, axis_y = 2, pinned[0] = 3) -> all 3 markers present */
    SpaceSliceSpec swapped;
    memset(&swapped, 0, sizeof(swapped));
    swapped.axis_x = 1;
    swapped.axis_y = 2;
    swapped.pinned[0] = 3;
    SpaceView2D v_swap;
    assert(space_model_get_slice_view(&sm, &swapped, &v_swap));
    assert(v_swap.width == 4 && v_swap.height == 2);
    assert(v_swap.rejected_in_slice && v_swap.rejected_x == 3 && v_swap.rejected_y == 0);
    assert(v_swap.nearest_safe_in_slice && v_swap.nearest_safe_x == 2 && v_swap.nearest_safe_y == 0);
    assert(v_swap.comp_max_in_slice && v_swap.comp_max_x == 2 && v_swap.comp_max_y == 1);

    /* Out-of-range pins and invalid axis configurations */
    SpaceSliceSpec bad = def_spec;
    bad.pinned[2] = -1;
    assert(!space_model_validate_slice(&sm, &bad));
    assert(!space_model_get_slice_view(&sm, &bad, &slice0));
    bad.pinned[2] = 2; /* > search_bound[2] (1) */
    assert(!space_model_validate_slice(&sm, &bad));
    assert(!space_model_get_slice_view(&sm, &bad, &slice0));
    bad = def_spec;
    bad.axis_x = 1; bad.axis_y = 1;
    assert(!space_model_validate_slice(&sm, &bad));
    bad.axis_x = -1; bad.axis_y = 1;
    assert(!space_model_validate_slice(&sm, &bad));
    bad.axis_x = 0; bad.axis_y = 3;
    assert(!space_model_validate_slice(&sm, &bad));

    /* 4D space with two pinned dimensions */
    BankerState s4;
    banker_init(&s4, 3, 4);
    s4.total[0] = 4; s4.total[1] = 4; s4.total[2] = 4; s4.total[3] = 4;
    s4.available[0] = 2; s4.available[1] = 2; s4.available[2] = 2; s4.available[3] = 2;
    s4.alloc[0][0] = 0; s4.alloc[0][1] = 0; s4.alloc[0][2] = 0; s4.alloc[0][3] = 0;
    s4.max[0][0]   = 3; s4.max[0][1]   = 3; s4.max[0][2]   = 3; s4.max[0][3]   = 3;
    s4.alloc[1][0] = 1; s4.alloc[1][1] = 1; s4.alloc[1][2] = 1; s4.alloc[1][3] = 1;
    s4.max[1][0]   = 3; s4.max[1][1]   = 3; s4.max[1][2]   = 3; s4.max[1][3]   = 3;
    s4.alloc[2][0] = 1; s4.alloc[2][1] = 1; s4.alloc[2][2] = 1; s4.alloc[2][3] = 1;
    s4.max[2][0]   = 3; s4.max[2][1]   = 3; s4.max[2][2]   = 3; s4.max[2][3]   = 3;

    init_custom_model(&m, &s4);
    int req4[BANKER_MAX_RES] = {2, 2, 2, 2};
    assert(gui_model_submit_request(&m, 0, req4, NULL) == REQ_DENIED_UNSAFE);
    assert(space_model_collect(&sm, &m) == SPACE_MODEL_OK);
    assert(sm.m == 4);
    assert(sm.report.candidate_count == 81ULL); /* 3^4 */
    verify_bijection_and_counts(&sm);

    /* Sum all 2D slices across pinned (z, w) */
    uint64_t total_4d_safe = 0;
    for (int p2 = 0; p2 <= sm.report.search_bound[2]; p2++) {
        for (int p3 = 0; p3 <= sm.report.search_bound[3]; p3++) {
            SpaceSliceSpec sp4;
            memset(&sp4, 0, sizeof(sp4));
            sp4.axis_x = 0;
            sp4.axis_y = 1;
            sp4.pinned[2] = p2;
            sp4.pinned[3] = p3;
            SpaceView2D sv4;
            assert(space_model_get_slice_view(&sm, &sp4, &sv4));
            for (int y = 0; y < sv4.height; y++) {
                for (int x = 0; x < sv4.width; x++) {
                    bool sf = false;
                    assert(space_model_view_2d_is_safe(&sv4, x, y, &sf));
                    if (sf) total_4d_safe++;
                }
            }
        }
    }
    assert(total_4d_safe == sm.report.safe_count);

    /* Out-of-range pin in 4D */
    SpaceSliceSpec bad4 = { .axis_x = 0, .axis_y = 1, .pinned = {0, 0, 0, 3} };
    assert(!space_model_validate_slice(&sm, &bad4));

    space_model_destroy(&sm);
}

static void test_exact_100k_limit(void) {
    printf("[TEST 6/7] Exact 100,000-candidate limit (1D and 3D)...\n");

    /* 1D exact 100,000 */
    BankerState s1;
    banker_init(&s1, 2, 1);
    s1.total[0] = 100000;
    s1.available[0] = 99999;
    s1.alloc[0][0] = 0; s1.max[0][0] = 100000;
    s1.alloc[1][0] = 1; s1.max[1][0] = 100000;

    GuiModel m;
    init_custom_model(&m, &s1);
    int req1[BANKER_MAX_RES] = {99999};
    assert(gui_model_submit_request(&m, 0, req1, NULL) == REQ_DENIED_UNSAFE);

    SpaceModel sm;
    space_model_init(&sm);
    assert(space_model_collect(&sm, &m) == SPACE_MODEL_OK);
    assert(sm.has_data);
    assert(sm.report.candidate_count == BANKER_WHY_MAX_CANDIDATES);
    verify_bijection_and_counts(&sm);

    SpaceView1D v1;
    assert(space_model_get_1d_view(&sm, &v1));
    assert(v1.width == 100000);

    /* 3D exact 100,000: [49, 49, 39] -> 50 * 50 * 40 = 100,000 */
    BankerState s3;
    banker_init(&s3, 2, 3);
    s3.total[0] = 50; s3.total[1] = 50; s3.total[2] = 40;
    s3.available[0] = 49; s3.available[1] = 49; s3.available[2] = 39;
    s3.alloc[0][0] = 0; s3.alloc[0][1] = 0; s3.alloc[0][2] = 0;
    s3.max[0][0]   = 50; s3.max[0][1]  = 50; s3.max[0][2]  = 40;
    s3.alloc[1][0] = 1; s3.alloc[1][1] = 1; s3.alloc[1][2] = 1;
    s3.max[1][0]   = 50; s3.max[1][1]  = 50; s3.max[1][2]  = 40;

    init_custom_model(&m, &s3);
    int req3[BANKER_MAX_RES] = {49, 49, 39};
    assert(gui_model_submit_request(&m, 0, req3, NULL) == REQ_DENIED_UNSAFE);

    assert(space_model_collect(&sm, &m) == SPACE_MODEL_OK);
    assert(sm.has_data);
    assert(sm.report.candidate_count == BANKER_WHY_MAX_CANDIDATES);
    verify_bijection_and_counts(&sm);

    space_model_destroy(&sm);
}

static void test_oversized_and_non_why_ok_no_partial_data(void) {
    printf("[TEST 7/7] Oversized searches (>100,000) and non-WHY_OK expose zero partial data...\n");

    /* Seed sm with valid demo data first so we verify stale data is also cleared */
    GuiModel m_ok;
    gui_model_init_demo(&m_ok);
    int req_demo[BANKER_MAX_RES] = {3, 3, 0};
    assert(gui_model_submit_request(&m_ok, 4, req_demo, NULL) == REQ_DENIED_UNSAFE);

    SpaceModel sm;
    space_model_init(&sm);
    assert(space_model_collect(&sm, &m_ok) == SPACE_MODEL_OK);
    assert(sm.has_data);

    /* Oversized: 100,001 candidates */
    BankerState s_over;
    banker_init(&s_over, 2, 1);
    s_over.total[0] = 100001;
    s_over.available[0] = 100000;
    s_over.alloc[0][0] = 0; s_over.max[0][0] = 100001;
    s_over.alloc[1][0] = 1; s_over.max[1][0] = 100001;

    GuiModel m_over;
    init_custom_model(&m_over, &s_over);
    int req_over[BANKER_MAX_RES] = {100000};
    assert(gui_model_submit_request(&m_over, 0, req_over, NULL) == REQ_DENIED_UNSAFE);

    assert(space_model_collect(&sm, &m_over) == SPACE_MODEL_ERR_ENGINE);
    assert(sm.engine_status == WHY_ERR_SEARCH_SPACE_TOO_LARGE);
    assert(!sm.has_data);
    assert(sm.safe_bits == NULL);
    assert(sm.safe_bits_bytes == 0);
    assert(sm.report.candidate_count == 0ULL);
    assert(sm.report.search_bound[0] == 0);
    assert(sm.m == 0);

    int vec[BANKER_MAX_RES] = {0};
    uint64_t idx = 0;
    bool safe = false;
    SpaceView1D v1;
    SpaceView2D v2;
    assert(!space_model_vector_to_index(&sm, vec, &idx));
    assert(!space_model_index_to_vector(&sm, 0, vec));
    assert(!space_model_is_candidate_safe(&sm, vec, &safe));
    assert(!space_model_is_index_safe(&sm, 0, &safe));
    assert(!space_model_get_1d_view(&sm, &v1));
    assert(!space_model_get_2d_view(&sm, &v2));

    /* Non-WHY_OK with corrupted/invalid snapshot in why_context -> WHY_ERR_BAD_STATE */
    assert(space_model_collect(&sm, &m_ok) == SPACE_MODEL_OK);
    assert(sm.has_data);
    m_ok.why_context.snapshot_state.n = 0; /* force WHY_ERR_BAD_STATE in engine */
    assert(space_model_collect(&sm, &m_ok) == SPACE_MODEL_ERR_ENGINE);
    assert(sm.engine_status == WHY_ERR_BAD_STATE);
    assert(!sm.has_data);
    assert(sm.safe_bits == NULL);

    space_model_destroy(&sm);
}

int main(void) {
    printf("=== ResourceGuard SpaceModel Tests (M6.4.1) ===\n");
    test_empty_and_no_context();
    test_1d_view_and_zero_safe();
    test_2d_view_and_unsafe_componentwise_max();
    test_zero_bounds_2d_and_3d();
    test_3d_and_4d_slices_and_pins();
    test_exact_100k_limit();
    test_oversized_and_non_why_ok_no_partial_data();
    printf("ALL 7 SpaceModel TEST SUITES PASSED!\n");
    return 0;
}
