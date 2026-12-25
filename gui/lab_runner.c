/* ResourceGuard Concurrency Lab Runner — implementation.
 * Pure C11 wrapper around engine/threading.h with zero GTK dependencies. */

#include "lab_runner.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_err(char *buf, size_t len, const char *msg) {
    if (buf && len > 0) {
        snprintf(buf, len, "%s", msg ? msg : "");
    }
}

static bool validate_single_pair_arm(const BankerState *initial,
                                     const char *label,
                                     int pid,
                                     const int req_vec[],
                                     char *err_buf,
                                     size_t err_len) {
    if (pid < 0 || pid >= initial->n) {
        char msg[LAB_ERR_LEN];
        snprintf(msg, sizeof(msg),
                 "%s process index P%d is out of range (0..%d).",
                 label, pid, initial->n - 1);
        set_err(err_buf, err_len, msg);
        return false;
    }

    int local_req[BANKER_MAX_RES] = {0};
    for (int j = 0; j < initial->m; j++) {
        local_req[j] = req_vec[j];
    }

    BankerState probe = *initial;
    RequestResult rr = banker_request(&probe, pid, local_req, NULL);
    if (rr != REQ_GRANTED) {
        char msg[LAB_ERR_LEN];
        snprintf(msg, sizeof(msg),
                 "%s (P%d) rejected: %s (each request in a TOCTOU pair must be individually grantable and safe).",
                 label, pid, request_result_str(rr));
        set_err(err_buf, err_len, msg);
        return false;
    }
    return true;
}

bool lab_validate_request(const LabRunRequest *req, char *err_buf, size_t err_len) {
    if (err_buf && err_len > 0) err_buf[0] = '\0';
    if (!req) {
        set_err(err_buf, err_len, "Null run request.");
        return false;
    }

    int bp = -1, br = -1;
    BankerStatus st = banker_validate(&req->initial, &bp, &br);
    if (st != BANKER_OK) {
        char msg[LAB_ERR_LEN];
        snprintf(msg, sizeof(msg), "Invalid initial state: %s.", banker_status_str(st));
        set_err(err_buf, err_len, msg);
        return false;
    }

    if (!banker_is_safe(&req->initial, NULL, NULL, NULL)) {
        set_err(err_buf, err_len, "Initial state is unsafe; Concurrency Lab requires a safe starting state.");
        return false;
    }

    if (req->config.active_processes < 1 || req->config.active_processes > req->initial.n) {
        char msg[LAB_ERR_LEN];
        snprintf(msg, sizeof(msg),
                 "Active processes (%d) must be between 1 and %d.",
                 req->config.active_processes, req->initial.n);
        set_err(err_buf, err_len, msg);
        return false;
    }

    if (req->config.requests_per_process < 1 ||
        req->config.requests_per_process > LAB_MAX_REQUESTS_PER_PROC) {
        char msg[LAB_ERR_LEN];
        snprintf(msg, sizeof(msg),
                 "Requests per process (%d) must be between 1 and %d.",
                 req->config.requests_per_process, LAB_MAX_REQUESTS_PER_PROC);
        set_err(err_buf, err_len, msg);
        return false;
    }

    if (req->config.think_time_us < 0 || req->config.think_time_us > LAB_MAX_DELAY_US ||
        req->config.gap_time_us < 0 || req->config.gap_time_us > LAB_MAX_DELAY_US) {
        char msg[LAB_ERR_LEN];
        snprintf(msg, sizeof(msg),
                 "Think/gap delays (%d us, %d us) must be between 0 and %d us.",
                 req->config.think_time_us, req->config.gap_time_us, LAB_MAX_DELAY_US);
        set_err(err_buf, err_len, msg);
        return false;
    }

    if (req->config.release_pct < 0 || req->config.release_pct > 100) {
        set_err(err_buf, err_len, "Release probability must be between 0% and 100%.");
        return false;
    }

    if (req->use_toctou_pair) {
        if (req->mode != TSIM_MODE_TOCTOU) {
            set_err(err_buf, err_len,
                    "Deterministic TOCTOU pair mode requires Split TOCTOU simulation mode.");
            return false;
        }
        if (req->initial.n < 2) {
            set_err(err_buf, err_len,
                    "Deterministic TOCTOU pair requires at least 2 processes.");
            return false;
        }
        if (req->pair.pid_a == req->pair.pid_b) {
            char msg[LAB_ERR_LEN];
            snprintf(msg, sizeof(msg),
                     "Pair rejected: Thread A and Thread B must use distinct processes (both set to P%d).",
                     req->pair.pid_a);
            set_err(err_buf, err_len, msg);
            return false;
        }
        if (!validate_single_pair_arm(&req->initial, "Thread A request",
                                      req->pair.pid_a, req->pair.request_a,
                                      err_buf, err_len)) {
            return false;
        }
        if (!validate_single_pair_arm(&req->initial, "Thread B request",
                                      req->pair.pid_b, req->pair.request_b,
                                      err_buf, err_len)) {
            return false;
        }
    }

    return true;
}

bool lab_execute_run(const LabRunRequest *req, LabRunResult *out) {
    if (!out) return false;
    memset(out, 0, sizeof(*out));
    if (!req) {
        set_err(out->error, sizeof(out->error), "Null run request.");
        return false;
    }

    out->mode = req->mode;
    out->used_toctou_pair = req->use_toctou_pair;

    if (!lab_validate_request(req, out->error, sizeof(out->error))) {
        return false;
    }

    BankerState initial_copy = req->initial;
    ThreadSimConfig cfg_copy = req->config;
    ThreadSim *sim = tsim_create(&initial_copy, &cfg_copy, req->mode);
    if (!sim) {
        set_err(out->error, sizeof(out->error), "Failed to initialize ThreadSim.");
        return false;
    }

    bool ran = false;
    if (req->use_toctou_pair) {
        ThreadSimToctouPair pair_copy = req->pair;
        ran = tsim_run_toctou_pair(sim, &pair_copy);
    } else {
        ran = tsim_run(sim);
    }

    if (!ran) {
        set_err(out->error, sizeof(out->error), "ThreadSim execution failed.");
        tsim_destroy(sim);
        return false;
    }

    out->results = tsim_results(sim);
    int cnt = tsim_event_count(sim);
    if (cnt > 0) {
        out->events = calloc((size_t)cnt, sizeof(ThreadSimEvent));
        if (!out->events) {
            set_err(out->error, sizeof(out->error), "Out of memory copying simulation events.");
            tsim_destroy(sim);
            return false;
        }
        for (int i = 0; i < cnt; i++) {
            const ThreadSimEvent *ev = tsim_event_at(sim, i);
            if (ev) {
                out->events[i] = *ev;
            }
        }
        out->event_count = cnt;
    }

    tsim_destroy(sim);
    out->ok = true;
    return true;
}

void lab_run_result_clear(LabRunResult *res) {
    if (!res) return;
    free(res->events);
    memset(res, 0, sizeof(*res));
}
