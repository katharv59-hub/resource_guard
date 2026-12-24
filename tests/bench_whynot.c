/* ResourceGuard M6.4.7 Candidate-Space Collection & Memory Benchmark (Pure C11).
 * Measures SpaceController/SpaceModel data collection time and exact memory
 * footprint across candidate-space sizes (min WHY_OK=2, 1,000, 10,000, 100,000)
 * using 3 warm-up iterations and 10 recorded iterations per workload. */

#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "space_controller.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/resource.h>
#include <sys/utsname.h>
#include <time.h>
#endif

static double now_us(void) {
#ifdef _WIN32
    static LARGE_INTEGER freq;
    static int init = 0;
    LARGE_INTEGER cnt;
    if (!init) {
        QueryPerformanceFrequency(&freq);
        init = 1;
    }
    QueryPerformanceCounter(&cnt);
    return ((double)cnt.QuadPart * 1e6) / (double)freq.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e6 + (double)ts.tv_nsec * 1e-3;
#endif
}

static void print_machine_info(void) {
#ifdef _WIN32
    const char *cpu = getenv("PROCESSOR_IDENTIFIER");
    const char *cores = getenv("NUMBER_OF_PROCESSORS");
    printf("Machine: Windows (MinGW GCC %d.%d.%d), CPU=%s, logical_cores=%s\n",
           __GNUC__, __GNUC_MINOR__, __GNUC_PATCHLEVEL__,
           cpu ? cpu : "unknown", cores ? cores : "?");
#else
    struct utsname u;
    uname(&u);
    char cpu_model[256] = "unknown";
    FILE *fp = fopen("/proc/cpuinfo", "r");
    if (fp) {
        char line[256];
        while (fgets(line, sizeof(line), fp)) {
            if (strncmp(line, "model name", 10) == 0) {
                char *colon = strchr(line, ':');
                if (colon) {
                    colon++;
                    while (*colon == ' ' || *colon == '\t') colon++;
                    size_t len = strcspn(colon, "\r\n");
                    if (len >= sizeof(cpu_model)) len = sizeof(cpu_model) - 1;
                    memcpy(cpu_model, colon, len);
                    cpu_model[len] = '\0';
                    break;
                }
            }
        }
        fclose(fp);
    }
    printf("Machine: %s %s %s (GCC %d.%d.%d), CPU=%s\n",
           u.sysname, u.release, u.machine,
           __GNUC__, __GNUC_MINOR__, __GNUC_PATCHLEVEL__,
           cpu_model);
#endif
}

static void setup_1d_model(GuiModel *m, int width) {
    BankerState s;
    banker_init(&s, 2, 1);
    s.total[0] = width;
    s.alloc[0][0] = 0; s.max[0][0] = width;
    s.alloc[1][0] = 1; s.max[1][0] = width;
    s.available[0] = width - 1;

    gui_model_init(m);
    m->current_state = s;
    m->original_state = s;
    m->draft_state = s;
    m->is_loaded = true;
    m->state_version = 1;
    gui_model_validate_draft(m);

    int req[BANKER_MAX_RES] = { width - 1 };
    RequestResult rr = gui_model_submit_request(m, 0, req, NULL);
    assert(rr == REQ_DENIED_UNSAFE);
}

static void setup_2d_model(GuiModel *m, int w, int h) {
    BankerState s;
    banker_init(&s, 2, 2);
    s.total[0] = w; s.total[1] = h;
    s.alloc[0][0] = 0; s.max[0][0] = w;
    s.alloc[0][1] = 0; s.max[0][1] = h;
    s.alloc[1][0] = 1; s.max[1][0] = w;
    s.alloc[1][1] = 1; s.max[1][1] = h;
    s.available[0] = w - 1;
    s.available[1] = h - 1;

    gui_model_init(m);
    m->current_state = s;
    m->original_state = s;
    m->draft_state = s;
    m->is_loaded = true;
    m->state_version = 1;
    gui_model_validate_draft(m);

    int req[BANKER_MAX_RES] = { w - 1, h - 1 };
    RequestResult rr = gui_model_submit_request(m, 0, req, NULL);
    assert(rr == REQ_DENIED_UNSAFE);
}

static void run_workload(const char *label, GuiModel *m) {
    SpaceController sc;
    space_controller_init(&sc);

    /* 3 warm-up iterations */
    for (int i = 0; i < 3; i++) {
        assert(space_controller_refresh(&sc, m) == SPACE_MODEL_OK);
    }

    /* 10 recorded iterations */
    double sum_us = 0.0, min_us = 1e18, max_us = 0.0;
    for (int i = 0; i < 10; i++) {
        double t0 = now_us();
        SpaceModelStatus st = space_controller_refresh(&sc, m);
        double dt = now_us() - t0;
        assert(st == SPACE_MODEL_OK);
        sum_us += dt;
        if (dt < min_us) min_us = dt;
        if (dt > max_us) max_us = dt;
    }

    WhyNotReport rpt;
    assert(space_controller_get_report(&sc, &rpt));
    size_t bit_bytes = (size_t)((rpt.candidate_count + 7ULL) / 8ULL);
    size_t model_bytes = sizeof(SpaceModel) + bit_bytes;
    size_t total_bytes = sizeof(SpaceController) + model_bytes;

    printf("%-22s | %10llu | %8.3f ms | %8.3f ms | %8.3f ms | %10zu B (bits=%zu B)\n",
           label,
           (unsigned long long)rpt.candidate_count,
           (sum_us / 10.0) / 1000.0,
           min_us / 1000.0,
           max_us / 1000.0,
           total_bytes,
           bit_bytes);

    space_controller_destroy(&sc);
}

int main(void) {
    printf("=== ResourceGuard M6.4.7 Collection & Memory Benchmark (3 warmup + 10 runs) ===\n");
    print_machine_info();
    printf("Note: 1-candidate search (bound=[0], req=[0]) returns REQ_GRANTED -> WHY_ERR_NOT_UNSAFE;\n");
    printf("      minimum valid WHY_OK candidate space is 2 candidates (bound=[1], req=[1]).\n\n");
    printf("%-22s | %10s | %11s | %11s | %11s | %s\n",
           "Workload", "Candidates", "Collect Avg", "Collect Min", "Collect Max", "Memory (Struct + Bitset)");
    printf("-----------------------+------------+-------------+-------------+-------------+-----------------------------\n");

    GuiModel m;
    setup_1d_model(&m, 2);
    run_workload("1D min WHY_OK (2)", &m);

    setup_1d_model(&m, 1000);
    run_workload("1D 1,000", &m);

    setup_2d_model(&m, 10, 100);
    run_workload("2D 1,000 (10x100)", &m);

    setup_1d_model(&m, 10000);
    run_workload("1D 10,000", &m);

    setup_2d_model(&m, 100, 100);
    run_workload("2D 10,000 (100x100)", &m);

    setup_1d_model(&m, 100000);
    run_workload("1D 100,000", &m);

    setup_2d_model(&m, 100, 1000);
    run_workload("2D 100,000 (100x1000)", &m);

#ifndef _WIN32
    struct rusage ru;
    if (getrusage(RUSAGE_SELF, &ru) == 0) {
        printf("\nPeak Process RSS: %ld KB\n", ru.ru_maxrss);
    }
#endif
    return 0;
}
