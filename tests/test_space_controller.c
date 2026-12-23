/* ResourceGuard Request-Space Refresh & State Controller Test Suite (M6.4.2).
 * Pure C11 — no GTK or Cairo. Covers swap-first refresh, zero old/partial data
 * on failure, status preservation, axis/pin persistence and bound clamping,
 * dimension-change default reset, no-engine-rerun slice validation, historical
 * staleness, clearing on why-not clear, and zero dangling SpaceModel pointers. */

#include "space_controller.h"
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

static void make_3d_wide_model(GuiModel *m) {
    /* 3D with search_bound = [3, 3, 3]: P0 requests [3, 3, 3] -> unsafe */
    BankerState s;
    banker_init(&s, 3, 3);
    s.total[0] = 5; s.total[1] = 5; s.total[2] = 5;
    s.available[0] = 3; s.available[1] = 3; s.available[2] = 3;
    s.alloc[0][0] = 0; s.alloc[0][1] = 0; s.alloc[0][2] = 0;
    s.max[0][0]   = 4; s.max[0][1]   = 4; s.max[0][2]   = 4;
    s.alloc[1][0] = 1; s.alloc[1][1] = 1; s.alloc[1][2] = 1;
    s.max[1][0]   = 4; s.max[1][1]   = 4; s.max[1][2]   = 4;
    s.alloc[2][0] = 1; s.alloc[2][1] = 1; s.alloc[2][2] = 1;
    s.max[2][0]   = 4; s.max[2][1]   = 4; s.max[2][2]   = 4;
    init_custom_model(m, &s);
    int req[BANKER_MAX_RES] = {3, 3, 3};
    assert(gui_model_submit_request(m, 0, req, NULL) == REQ_DENIED_UNSAFE);
}

static void make_3d_narrow_r0_model(GuiModel *m) {
    /* 3D with search_bound = [1, 3, 2]: P0 requests [1, 3, 2] -> unsafe */
    BankerState s;
    banker_init(&s, 3, 3);
    s.total[0] = 3; s.total[1] = 5; s.total[2] = 4;
    s.available[0] = 1; s.available[1] = 3; s.available[2] = 2;
    s.alloc[0][0] = 0; s.alloc[0][1] = 0; s.alloc[0][2] = 0;
    s.max[0][0]   = 2; s.max[0][1]   = 4; s.max[0][2]   = 3;
    s.alloc[1][0] = 1; s.alloc[1][1] = 1; s.alloc[1][2] = 1;
    s.max[1][0]   = 2; s.max[1][1]   = 4; s.max[1][2]   = 3;
    s.alloc[2][0] = 1; s.alloc[2][1] = 1; s.alloc[2][2] = 1;
    s.max[2][0]   = 2; s.max[2][1]   = 4; s.max[2][2]   = 3;
    init_custom_model(m, &s);
    int req[BANKER_MAX_RES] = {1, 3, 2};
    assert(gui_model_submit_request(m, 0, req, NULL) == REQ_DENIED_UNSAFE);
}

static void make_2d_model(GuiModel *m) {
    BankerState s;
    banker_init(&s, 3, 2);
    s.total[0] = 4; s.total[1] = 4;
    s.available[0] = 2; s.available[1] = 2;
    s.alloc[0][0] = 0; s.alloc[0][1] = 0; s.max[0][0] = 3; s.max[0][1] = 3;
    s.alloc[1][0] = 1; s.alloc[1][1] = 1; s.max[1][0] = 3; s.max[1][1] = 2;
    s.alloc[2][0] = 1; s.alloc[2][1] = 1; s.max[2][0] = 2; s.max[2][1] = 3;
    init_custom_model(m, &s);
    int req[BANKER_MAX_RES] = {2, 2};
    assert(gui_model_submit_request(m, 0, req, NULL) == REQ_DENIED_UNSAFE);
}

static void make_1d_model(GuiModel *m) {
    BankerState s;
    banker_init(&s, 2, 1);
    s.total[0] = 10;
    s.available[0] = 8;
    s.alloc[0][0] = 0; s.max[0][0] = 9;
    s.alloc[1][0] = 2; s.max[1][0] = 3;
    init_custom_model(m, &s);
    int req[BANKER_MAX_RES] = {8};
    assert(gui_model_submit_request(m, 0, req, NULL) == REQ_DENIED_UNSAFE);
}

static void test_refresh_swap_and_view_pointer_safety(void) {
    printf("[TEST 1/6] Swap-first refresh and no dangling SpaceModel pointers in views...\n");

    GuiModel m1;
    gui_model_init_demo(&m1);
    int req_demo[BANKER_MAX_RES] = {3, 3, 0};
    assert(gui_model_submit_request(&m1, 4, req_demo, NULL) == REQ_DENIED_UNSAFE);

    SpaceController sc;
    space_controller_init(&sc);
    assert(!space_controller_has_data(&sc));

    assert(space_controller_refresh(&sc, &m1) == SPACE_MODEL_OK);
    assert(space_controller_has_data(&sc));
    assert(space_controller_get_status(&sc) == SPACE_MODEL_OK);
    assert(space_controller_get_engine_status(&sc) == WHY_OK);

    SpaceView2D old_view;
    assert(space_controller_get_2d_view(&sc, &old_view));
    /* View must never hold a pointer to SpaceController's owned SpaceModel */
    assert(old_view.model == NULL);
    assert(old_view.width == 4 && old_view.height == 4);

    /* Refresh into a NEW SpaceModel and free the old one */
    GuiModel m2;
    make_3d_narrow_r0_model(&m2);
    assert(space_controller_refresh(&sc, &m2) == SPACE_MODEL_OK);
    assert(space_controller_has_data(&sc));

    /* Even if a caller retained old_view across refresh, it has no dangling pointer */
    bool dummy_safe = false;
    assert(!space_model_view_2d_is_safe(&old_view, 0, 0, &dummy_safe));

    /* Live controller queries work against the newly swapped SpaceModel */
    WhyNotReport rep;
    assert(space_controller_get_report(&sc, &rep));
    assert(rep.search_bound[0] == 1 && rep.search_bound[1] == 3 && rep.search_bound[2] == 2);
    assert(space_controller_is_2d_cell_safe(&sc, 0, 0, &dummy_safe));

    space_controller_destroy(&sc);
}

static void test_failure_clears_old_and_keeps_status(void) {
    printf("[TEST 2/6] Refresh failure clears old/partial data and preserves status...\n");

    GuiModel m_ok;
    gui_model_init_demo(&m_ok);
    int req_demo[BANKER_MAX_RES] = {3, 3, 0};
    assert(gui_model_submit_request(&m_ok, 4, req_demo, NULL) == REQ_DENIED_UNSAFE);

    SpaceController sc;
    space_controller_init(&sc);
    assert(space_controller_refresh(&sc, &m_ok) == SPACE_MODEL_OK);
    assert(space_controller_has_data(&sc));

    /* Oversized search (>100,000 candidates) */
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

    assert(space_controller_refresh(&sc, &m_over) == SPACE_MODEL_ERR_ENGINE);
    assert(space_controller_get_status(&sc) == SPACE_MODEL_ERR_ENGINE);
    assert(space_controller_get_engine_status(&sc) == WHY_ERR_SEARCH_SPACE_TOO_LARGE);
    assert(!space_controller_has_data(&sc));
    assert(space_controller_get_dimension_count(&sc) == 0);

    WhyNotReport rep;
    SpaceSliceSpec spec;
    SpaceView2D v2;
    bool safe = false;
    assert(!space_controller_get_report(&sc, &rep));
    assert(!space_controller_get_slice(&sc, &spec));
    assert(!space_controller_get_2d_view(&sc, &v2));
    assert(!space_controller_is_2d_cell_safe(&sc, 0, 0, &safe));

    /* Also test engine BAD_STATE failure after valid refresh */
    assert(space_controller_refresh(&sc, &m_ok) == SPACE_MODEL_OK);
    m_ok.why_context.snapshot_state.n = 0;
    assert(space_controller_refresh(&sc, &m_ok) == SPACE_MODEL_ERR_ENGINE);
    assert(space_controller_get_status(&sc) == SPACE_MODEL_ERR_ENGINE);
    assert(space_controller_get_engine_status(&sc) == WHY_ERR_BAD_STATE);
    assert(!space_controller_has_data(&sc));

    space_controller_destroy(&sc);
}

static void test_same_dim_preserves_axes_and_clamps_pins(void) {
    printf("[TEST 3/6] Same-dimension refresh preserves axes and clamps pins...\n");

    GuiModel m_wide;
    make_3d_wide_model(&m_wide);

    SpaceController sc;
    space_controller_init(&sc);
    assert(space_controller_refresh(&sc, &m_wide) == SPACE_MODEL_OK);

    /* Choose non-default axes (1, 2) and pin resource 0 to 3 */
    assert(space_controller_set_axes(&sc, 1, 2));
    assert(space_controller_set_pin(&sc, 0, 3));

    SpaceSliceSpec s1;
    assert(space_controller_get_slice(&sc, &s1));
    assert(s1.axis_x == 1 && s1.axis_y == 2 && s1.pinned[0] == 3);

    /* Refresh with another 3D model whose search_bound[0] == 1 (< 3) */
    GuiModel m_narrow;
    make_3d_narrow_r0_model(&m_narrow);
    assert(space_controller_refresh(&sc, &m_narrow) == SPACE_MODEL_OK);

    SpaceSliceSpec s2;
    assert(space_controller_get_slice(&sc, &s2));
    assert(s2.axis_x == 1 && s2.axis_y == 2);
    assert(s2.pinned[0] == 1); /* clamped from 3 down to new search_bound[0] == 1 */

    SpaceView2D v2;
    assert(space_controller_get_2d_view(&sc, &v2));
    assert(v2.model == NULL);
    assert(v2.width == 4 && v2.height == 3); /* bounds [1, 3, 2] on axes (1, 2) */

    space_controller_destroy(&sc);
}

static void test_dim_change_resets_to_default_slice(void) {
    printf("[TEST 4/6] Dimension-count change resets to default slice...\n");

    GuiModel m3;
    make_3d_wide_model(&m3);

    SpaceController sc;
    space_controller_init(&sc);
    assert(space_controller_refresh(&sc, &m3) == SPACE_MODEL_OK);
    assert(space_controller_set_axes(&sc, 2, 1));
    assert(space_controller_set_pin(&sc, 0, 2));

    /* Switch 3D -> 2D: default slice is (0, 1) */
    GuiModel m2;
    make_2d_model(&m2);
    assert(space_controller_refresh(&sc, &m2) == SPACE_MODEL_OK);
    SpaceSliceSpec spec;
    assert(space_controller_get_slice(&sc, &spec));
    assert(spec.axis_x == 0 && spec.axis_y == 1);

    /* Customize 2D axes to (1, 0), then switch 2D -> 3D demo */
    assert(space_controller_set_axes(&sc, 1, 0));
    GuiModel m_demo;
    gui_model_init_demo(&m_demo);
    int req_demo[BANKER_MAX_RES] = {3, 3, 0};
    assert(gui_model_submit_request(&m_demo, 4, req_demo, NULL) == REQ_DENIED_UNSAFE);
    assert(space_controller_refresh(&sc, &m_demo) == SPACE_MODEL_OK);
    assert(space_controller_get_slice(&sc, &spec));
    assert(spec.axis_x == 0 && spec.axis_y == 1 && spec.pinned[2] == 0);

    /* Switch 3D -> 1D */
    GuiModel m1;
    make_1d_model(&m1);
    assert(space_controller_refresh(&sc, &m1) == SPACE_MODEL_OK);
    assert(space_controller_get_slice(&sc, &spec));
    assert(spec.axis_x == 0 && spec.axis_y == -1);

    SpaceView1D v1;
    assert(space_controller_get_1d_view(&sc, &v1));
    assert(v1.model == NULL);
    assert(v1.width == 9);
    bool cell_safe = false;
    assert(space_controller_is_1d_cell_safe(&sc, 7, &cell_safe) && cell_safe);
    assert(space_controller_is_1d_cell_safe(&sc, 8, &cell_safe) && !cell_safe);

    SpaceView2D v2;
    assert(!space_controller_get_2d_view(&sc, &v2));

    space_controller_destroy(&sc);
}

static void test_slice_changes_no_engine_rerun_and_invalid_rejected(void) {
    printf("[TEST 5/6] Axis/pin changes skip engine and reject invalid selections...\n");

    GuiModel m;
    gui_model_init_demo(&m);
    int req_demo[BANKER_MAX_RES] = {3, 3, 0};
    assert(gui_model_submit_request(&m, 4, req_demo, NULL) == REQ_DENIED_UNSAFE);

    SpaceController sc;
    space_controller_init(&sc);
    assert(space_controller_refresh(&sc, &m) == SPACE_MODEL_OK);

    /* Corrupt GuiModel's snapshot_state and reset analyzed flag AFTER refresh:
     * any engine rerun would fail or alter analyzed, proving slice updates do not touch engine. */
    m.why_context.snapshot_state.n = 0;
    m.why_context.analyzed = false;

    assert(space_controller_set_axes(&sc, 1, 2));
    assert(!m.why_context.analyzed);

    /* Turning old axis 0 into a pinned dimension must pin it to rejected_request[0] (3), not 0 */
    SpaceSliceSpec expected;
    assert(space_controller_get_slice(&sc, &expected));
    assert(expected.axis_x == 1 && expected.axis_y == 2 && expected.pinned[0] == 3);

    /* Switching axes back to (0, 1) pins dimension 2 to rejected_request[2] (0) */
    assert(space_controller_set_axes(&sc, 0, 1));
    assert(space_controller_get_slice(&sc, &expected));
    assert(expected.axis_x == 0 && expected.axis_y == 1 && expected.pinned[2] == 0);

    /* Switch back to (1, 2) and restore pin 0 == 3 */
    assert(space_controller_set_axes(&sc, 1, 2));
    assert(space_controller_get_slice(&sc, &expected));
    assert(expected.axis_x == 1 && expected.axis_y == 2 && expected.pinned[0] == 3);

    /* Invalid axis selections leave current slice unchanged */
    assert(!space_controller_set_axes(&sc, 1, 1));
    assert(!space_controller_set_axes(&sc, -1, 2));
    assert(!space_controller_set_axes(&sc, 0, 3));

    /* Invalid pin selections leave current slice unchanged */
    assert(!space_controller_set_pin(&sc, 1, 0));   /* active X axis */
    assert(!space_controller_set_pin(&sc, 2, 0));   /* active Y axis */
    assert(!space_controller_set_pin(&sc, -1, 0));  /* out-of-range resource */
    assert(!space_controller_set_pin(&sc, 3, 0));   /* out-of-range resource */
    assert(!space_controller_set_pin(&sc, 0, -1));  /* negative pin */
    assert(!space_controller_set_pin(&sc, 0, 4));   /* > search_bound[0] (3) */

    SpaceSliceSpec bad_spec = { .axis_x = 0, .axis_y = 1, .pinned = {0, 0, 2} };
    assert(!space_controller_set_slice(&sc, &bad_spec));

    SpaceSliceSpec after;
    assert(space_controller_get_slice(&sc, &after));
    assert(memcmp(&after, &expected, sizeof(SpaceSliceSpec)) == 0);

    SpaceView2D v2;
    assert(space_controller_get_2d_view(&sc, &v2));
    assert(v2.rejected_in_slice && v2.rejected_x == 3 && v2.rejected_y == 0);
    assert(v2.nearest_safe_in_slice && v2.nearest_safe_x == 2 && v2.nearest_safe_y == 0);
    assert(v2.comp_max_in_slice && v2.comp_max_x == 2 && v2.comp_max_y == 1);

    space_controller_destroy(&sc);
}

static void test_historical_and_clear_on_context_cleared(void) {
    printf("[TEST 6/6] Historical staleness tracking and clear on why-not clear...\n");

    GuiModel m;
    gui_model_init_demo(&m);
    int req_demo[BANKER_MAX_RES] = {3, 3, 0};
    assert(gui_model_submit_request(&m, 4, req_demo, NULL) == REQ_DENIED_UNSAFE);

    SpaceController sc;
    space_controller_init(&sc);
    assert(space_controller_refresh(&sc, &m) == SPACE_MODEL_OK);
    assert(space_controller_has_data(&sc));
    assert(!space_controller_is_historical(&sc));

    /* Grant a safe request -> state_version advances, why-not becomes stale */
    int req_grant[BANKER_MAX_RES] = {1, 0, 2};
    assert(gui_model_submit_request(&m, 1, req_grant, NULL) == REQ_GRANTED);
    assert(gui_model_is_why_not_stale(&m));

    /* sync updates historical without rerunning engine */
    assert(space_controller_sync_model_state(&sc, &m));
    assert(space_controller_is_historical(&sc));

    /* Refresh also reflects historical flag accurately */
    assert(space_controller_refresh(&sc, &m) == SPACE_MODEL_OK);
    assert(space_controller_is_historical(&sc));

    /* Clearing why-not clears everything in controller */
    gui_model_clear_why_not(&m);
    assert(space_controller_refresh(&sc, &m) == SPACE_MODEL_ERR_NO_CONTEXT);
    assert(!space_controller_has_data(&sc));
    assert(!space_controller_is_historical(&sc));
    assert(space_controller_get_status(&sc) == SPACE_MODEL_ERR_NO_CONTEXT);

    /* Re-populate from baseline demo and verify reset_to_original + sync clears everything too */
    gui_model_load_demo(&m);
    assert(gui_model_submit_request(&m, 4, req_demo, NULL) == REQ_DENIED_UNSAFE);
    assert(space_controller_refresh(&sc, &m) == SPACE_MODEL_OK);
    assert(space_controller_has_data(&sc));

    assert(gui_model_reset_to_original(&m));
    assert(!space_controller_sync_model_state(&sc, &m));
    assert(!space_controller_has_data(&sc));
    assert(!space_controller_is_historical(&sc));

    /* Second rejection replaces why-not context -> sync must clear data and report refresh needed */
    assert(gui_model_submit_request(&m, 4, req_demo, NULL) == REQ_DENIED_UNSAFE);
    assert(space_controller_refresh(&sc, &m) == SPACE_MODEL_OK);
    assert(space_controller_has_data(&sc));

    int req_second[BANKER_MAX_RES] = {3, 3, 1};
    assert(gui_model_submit_request(&m, 0, req_second, NULL) == REQ_DENIED_UNSAFE);
    assert(!space_controller_sync_model_state(&sc, &m));
    assert(!space_controller_has_data(&sc));

    /* Successful re-evaluation updates context state_version -> sync must clear data and report refresh needed */
    gui_model_load_demo(&m);
    assert(gui_model_submit_request(&m, 4, req_demo, NULL) == REQ_DENIED_UNSAFE);
    assert(space_controller_refresh(&sc, &m) == SPACE_MODEL_OK);
    assert(!space_controller_is_historical(&sc));

    /* Advance state via safe grant, then add 1 unit of R0 via draft commit so [3,3,0] is still unsafe */
    assert(gui_model_submit_request(&m, 1, req_grant, NULL) == REQ_GRANTED);
    assert(space_controller_sync_model_state(&sc, &m));
    assert(space_controller_is_historical(&sc));

    gui_model_init_draft_from_current(&m);
    gui_model_set_draft_total(&m, 0, m.draft_state.total[0] + 1);
    gui_model_auto_calculate_draft_available(&m);
    assert(gui_model_commit_draft(&m));

    WhyNotReport rep;
    assert(gui_model_reevaluate_why_not(&m, &rep) == WHY_OK);
    m.why_context.report = rep;
    m.why_context.snapshot_state = m.current_state;
    m.why_context.state_version = m.state_version;
    m.why_context.analyzed = true;
    m.why_context.status = WHY_OK;

    assert(!space_controller_sync_model_state(&sc, &m));
    assert(!space_controller_has_data(&sc));

    space_controller_destroy(&sc);
}

int main(void) {
    printf("=== ResourceGuard SpaceController Tests (M6.4.2) ===\n");
    test_refresh_swap_and_view_pointer_safety();
    test_failure_clears_old_and_keeps_status();
    test_same_dim_preserves_axes_and_clamps_pins();
    test_dim_change_resets_to_default_slice();
    test_slice_changes_no_engine_rerun_and_invalid_rejected();
    test_historical_and_clear_on_context_cleared();
    printf("ALL 6 SpaceController TEST SUITES PASSED!\n");
    return 0;
}
