/* ResourceGuard Concurrency Lab Runner — header.
 * Pure C11 + POSIX-threads adapter (no GTK dependency). Validates limits,
 * copies initial BankerState/config, runs ThreadSim, and returns copied results. */

#ifndef GUI_LAB_RUNNER_H
#define GUI_LAB_RUNNER_H

#include "threading.h"
#include <stdbool.h>
#include <stddef.h>

#define LAB_MAX_REQUESTS_PER_PROC 100
#define LAB_MAX_DELAY_US          1000
#define LAB_ERR_LEN               192

typedef struct {
    BankerState         initial;
    ThreadSimMode       mode;
    ThreadSimConfig     config;
    bool                use_toctou_pair;
    ThreadSimToctouPair pair;
} LabRunRequest;

typedef struct {
    bool              ok;
    char              error[LAB_ERR_LEN];
    ThreadSimMode     mode;
    bool              used_toctou_pair;
    ThreadSimResults  results;
    ThreadSimEvent   *events;
    int               event_count;
} LabRunResult;

bool lab_validate_request(const LabRunRequest *req, char *err_buf, size_t err_len);
bool lab_execute_run(const LabRunRequest *req, LabRunResult *out);
void lab_run_result_clear(LabRunResult *res);

#endif /* GUI_LAB_RUNNER_H */
