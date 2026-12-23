# ResourceGuard M6 Phase 4 — Implementation Plan (Simplified)
## Candidate Request-Space Visualization

- **Branch**: `feature/m6-phase4-visualization` (branched from `feature/why-not-intelligence` at `7b9314aa81153920e767b3845f109ed57ab7d70e`)
- **Scope**: M6.4.1 through M6.4.7

---

## 1. Threading Model (Verified & Simplified)

Direct inspection of `gui/*.c` and `gui/*.h` confirms:
- The GUI creates **zero** threads (`pthread_create` and `g_thread_new` do not appear in `gui/`).
- No file in `gui/*.c` or `gui/*.h` includes `engine/threading.h` or `<pthread.h>`.
- `notify_change()` (`gui/model.c:189–211`) iterates `m->observers[]` synchronously on the caller's thread.

### Single Threading Rule
**`GuiModel` is single-threaded and must be used from the GTK main thread only** (or from the single test-runner thread in headless unit tests such as `tests/test_model.c` and `tests/test_space_model.c`).

The runtime `owning_thread` guard, `fprintf(stderr, ...)`/`SIGPIPE` diagnostic contract, `GMainContext` contention checks, and `THR-*` subprocess tests from earlier draft revisions are **removed** and will **not** be implemented.

---

## 2. Architectural Constraints

1. **Authoritative Engine**: `engine/banker.c` and `engine/banker.h` are not modified. The GUI never duplicates Banker safety logic.
2. **Visitor-Based Collection**: Candidate safe/unsafe states are collected via `gui_model_run_why_not()` and its `BankerWhyVisitor` callback against the immutable `snapshot_state` in `GuiWhyNotContext`. Each vector is copied inside the callback.
3. **Bounded Search**: Supports up to `BANKER_WHY_MAX_CANDIDATES` (`100,000`) candidates. If `gui_model_run_why_not()` returns anything other than `WHY_OK` (such as `WHY_ERR_SEARCH_SPACE_TOO_LARGE`), no partial data is exposed.
4. **Pure C11 Data & Layout Separation**: `gui/space_model.c` and `gui/space_model.h` have zero GTK or Cairo dependencies and are independently unit-tested in `tests/test_space_model.c`.
5. **Views & Slicing**:
   - 1D view (`m == 1`),
   - 2D view (`m == 2`),
   - 2D slice (`m >= 3`) with chosen X and Y axes and all other dimensions pinned.
   - Reports whether the rejected request, nearest safe request, and component-wise maximum fall inside the active slice, preserving `componentwise_max_is_safe` (the combined maximum may be unsafe).
6. **Draw-Completion & Acknowledgement Semantics (Later Widget Milestones)**:
   - Software tracks successful Cairo draw completion (`last_draw_completed_seq`, `pending_draw_seq`) and `GuiModel` capture-failure acknowledgement (`acknowledged: false -> true`) without claiming compositor scanout or human perception.
   - Rendering failures and genuine acknowledgement rejections preserve `pending_draw_seq` for retry; obsolete sequences clear obsolete staging safely.

---

## 3. Milestones (M6.4.1 — M6.4.7)

1. **M6.4.1 — Data Model & Layout Engine**: `gui/space_model.h`, `gui/space_model.c`, `tests/test_space_model.c`, `Makefile` target, and CI step. No widgets or drawing yet.
2. **M6.4.2 — Refresh & State Controller**: Widget-model controller, swap-first result replacement, and failure/acknowledgement lifecycle.
3. **M6.4.3 — 1D Spectrum**: 1D Cairo rendering.
4. **M6.4.4 — 2D Heatmap**: 2D grid rendering and hover hit-testing.
5. **M6.4.5 — 3D+ Slicing**: Slice navigation controls and pinned-dimension selectors.
6. **M6.4.6 — GTK/Cairo Integration**: `SpaceVizWidget` integration into `gui/whynot_view.c` and sanitizer test targets.
7. **M6.4.7 — Benchmark & Hardening**: `bench_whynot` across 12 workloads (`WL-01`..`WL-12`, 3 warm-up + 10 recorded iterations; Cairo rendering explicitly UNMEASURED; no `<15ms` guarantee).
