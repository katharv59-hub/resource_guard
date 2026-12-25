/* ResourceGuard Concurrency Lab Runner Tests (pure C11 + pthread, no GTK).
 * Covers SAFE mode, deterministic TOCTOU pair, 100-req/1000us caps,
 * pair rejection diagnostics, and copied result/event ownership. */

#define _POSIX_C_SOURCE 200809L

#include "lab_runner.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void init_demo_state(BankerState *s) {
    banker_init(s, 5, 3);
    s->total[0] = 10; s->total[1] = 5; s->total[2] = 7;
    s->available[0] = 3; s->available[1] = 3; s->available[2] = 2;

    int al[5][3] = {{0,1,0},{2,0,0},{3,0,2},{2,1,1},{0,0,2}};
    int mx[5][3] = {{7,5,3},{3,2,2},{9,0,2},{2,2,2},{4,3,3}};
    for (int i = 0; i < 5; i++) {
        for (int j = 0; j < 3; j++) {
            s->alloc[i][j] = al[i][j];
            s->max[i][j]   = mx[i][j];
        }
    }
}

static LabRunRequest make_base_req(ThreadSimMode mode) {
    LabRunRequest req;
    memset(&req, 0, sizeof(req));
    init_demo_state(&req.initial);
    req.mode = mode;
    req.config.active_processes = 5;
    req.config.requests_per_process = 25;
    req.config.seed = 42;
    req.config.think_time_us = 10;
    req.config.gap_time_us = 10;
    req.config.release_pct = 40;
    return req;
}

static void test_limits_and_state_validation(void) {
    printf("[TEST 1/4] Enforcing 100-request and 1000-us delay caps and safe-state checks...\n");

    LabRunRequest req = make_base_req(TSIM_MODE_SAFE);
    LabRunResult res;
    char err[LAB_ERR_LEN] = {0};

    /* Over 100 requests per process rejected */
    req.config.requests_per_process = 101;
    assert(!lab_validate_request(&req, err, sizeof(err)));
    assert(strstr(err, "100") != NULL);
    assert(!lab_execute_run(&req, &res) && !res.ok);
    lab_run_result_clear(&res);

    /* Over 1000 us delays rejected */
    req = make_base_req(TSIM_MODE_SAFE);
    req.config.think_time_us = 1001;
    assert(!lab_validate_request(&req, err, sizeof(err)));
    assert(strstr(err, "1000") != NULL);

    req = make_base_req(TSIM_MODE_TOCTOU);
    req.config.gap_time_us = 1001;
    assert(!lab_validate_request(&req, err, sizeof(err)));
    assert(strstr(err, "1000") != NULL);

    /* Boundary values (100 requests, 1000 us delay) accepted */
    req = make_base_req(TSIM_MODE_SAFE);
    req.config.requests_per_process = 100;
    req.config.think_time_us = 1000;
    req.config.gap_time_us = 1000;
    assert(lab_validate_request(&req, err, sizeof(err)));

    /* Unsafe initial state rejected */
    BankerState unsafe = req.initial;
    int al_unsafe[5][3] = {{0,1,0},{2,0,0},{3,0,2},{2,1,1},{3,3,2}};
    unsafe.available[0] = 0; unsafe.available[1] = 0; unsafe.available[2] = 2;
    for (int i = 0; i < 5; i++)
        for (int j = 0; j < 3; j++)
            unsafe.alloc[i][j] = al_unsafe[i][j];
    assert(banker_validate(&unsafe, NULL, NULL) == BANKER_OK);
    assert(!banker_is_safe(&unsafe, NULL, NULL, NULL));
    req.initial = unsafe;
    assert(!lab_validate_request(&req, err, sizeof(err)));
    assert(strstr(err, "unsafe") != NULL);

    printf("  -> Passed.\n");
}

static void test_safe_mode_runner(void) {
    printf("[TEST 2/4] Executing SAFE mode via lab_runner...\n");

    LabRunRequest req = make_base_req(TSIM_MODE_SAFE);
    req.config.requests_per_process = 50;
    req.config.think_time_us = 0;
    req.config.gap_time_us = 0;

    LabRunResult res;
    assert(lab_execute_run(&req, &res));
    assert(res.ok);
    assert(res.mode == TSIM_MODE_SAFE);
    assert(!res.used_toctou_pair);
    assert(res.results.total_requests > 0);
    assert(res.results.granted > 0);
    assert(res.results.invariant_violations == 0);
    assert(res.results.unsafe_states_observed == 0);
    assert(res.results.final_state_valid);
    assert(res.results.final_state_safe);
    assert(res.event_count > 0);
    assert(res.events != NULL);

    lab_run_result_clear(&res);
    assert(res.events == NULL);
    assert(res.event_count == 0);

    printf("  -> Passed.\n");
}

static void test_toctou_pair_runner(void) {
    printf("[TEST 3/4] Executing deterministic TOCTOU pair via lab_runner...\n");

    LabRunRequest req = make_base_req(TSIM_MODE_TOCTOU);
    req.config.requests_per_process = 1;
    req.config.think_time_us = 0;
    req.config.gap_time_us = 0;
    req.use_toctou_pair = true;
    req.pair.pid_a = 1;
    req.pair.request_a[0] = 1; req.pair.request_a[1] = 2; req.pair.request_a[2] = 0;
    req.pair.pid_b = 4;
    req.pair.request_b[0] = 3; req.pair.request_b[1] = 2; req.pair.request_b[2] = 0;

    LabRunResult res;
    assert(lab_execute_run(&req, &res));
    assert(res.ok);
    assert(res.used_toctou_pair);
    assert(res.results.granted == 2);
    assert(res.results.invariant_violations + res.results.unsafe_states_observed > 0);
    assert(!res.results.final_state_valid);
    assert(res.event_count > 0);

    bool saw_split = false, saw_blind = false, saw_viol = false;
    for (int i = 0; i < res.event_count; i++) {
        if (res.events[i].type == TSIM_TOCTOU_SPLIT)        saw_split = true;
        if (res.events[i].type == TSIM_TOCTOU_BLIND_COMMIT) saw_blind = true;
        if (res.events[i].type == TSIM_VIOLATION_INVALID)   saw_viol  = true;
    }
    assert(saw_split && saw_blind && saw_viol);

    lab_run_result_clear(&res);
    printf("  -> Passed.\n");
}

static void test_toctou_pair_rejections(void) {
    printf("[TEST 4/4] Rejecting invalid/unsafe TOCTOU pairs with clear explanations...\n");

    LabRunRequest req = make_base_req(TSIM_MODE_SAFE);
    req.use_toctou_pair = true;
    req.pair.pid_a = 1; req.pair.request_a[0] = 1;
    req.pair.pid_b = 4; req.pair.request_b[0] = 1;
    char err[LAB_ERR_LEN] = {0};

    /* Wrong mode */
    assert(!lab_validate_request(&req, err, sizeof(err)));
    assert(strstr(err, "TOCTOU") != NULL);

    /* Same PID */
    req.mode = TSIM_MODE_TOCTOU;
    req.pair.pid_b = 1;
    assert(!lab_validate_request(&req, err, sizeof(err)));
    assert(strstr(err, "distinct") != NULL);

    /* Individually unsafe request */
    req.pair.pid_b = 4;
    req.pair.request_b[0] = 3; req.pair.request_b[1] = 3; req.pair.request_b[2] = 0;
    assert(!lab_validate_request(&req, err, sizeof(err)));
    assert(strstr(err, "Thread B") != NULL);
    assert(strstr(err, "DENIED") != NULL || strstr(err, "safe") != NULL);

    printf("  -> Passed.\n");
}

int main(void) {
    printf("\n=== ResourceGuard Concurrency Lab Runner Tests ===\n");
    test_limits_and_state_validation();
    test_safe_mode_runner();
    test_toctou_pair_runner();
    test_toctou_pair_rejections();
    printf("ALL 4 LabRunner TEST SUITES PASSED!\n\n");
    return 0;
}
