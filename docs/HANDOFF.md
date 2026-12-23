# ResourceGuard M6 Phase 4 — Handoff (`M6.4.1`–`M6.4.3`)

- **Branch**: `feature/m6-phase4-visualization`
- **Base Commit**: `7b9314aa81153920e767b3845f109ed57ab7d70e` (`feature/why-not-intelligence`)
- **Host Environment**: Windows (MinGW GCC 6.3.0; no WSL, no `pkg-config`/GTK4, no `xvfb-run`, no `pthread.h`)

---

## 1. Decisions

1. **Single-Threaded GUI Rule (`docs/M6-Phase4-Implementation-Plan.md`)**:
   - Verified `gui/*.c` and `gui/*.h` create zero threads and do not include `engine/threading.h` or `<pthread.h>`.
   - `GuiModel` is single-threaded and used from the GTK main thread only (or the single test-runner thread in headless tests).
   - Removed section 6 (draw-completion sequences / acknowledgement) from the implementation plan.
2. **CI & Documentation**:
   - `.github/workflows/ci.yml` targets `ubuntu-26.04` and runs all pure-C11, sanitizer, threading, GTK4 smoke, and screenshot checks.
   - `README.md` specifies GTK **4.16 or newer** and reflects implemented GUI, `GuiModel`, and `engine/threading.c` modules.
3. **M6.4.1 Data Model & Layout Engine (`gui/space_model.h`, `gui/space_model.c`)**:
   - Pure C11 (zero GTK/Cairo). Collects candidate safety via `gui_model_run_why_not()` + `BankerWhyVisitor` (copying each active vector inside the callback), stores up to `BANKER_WHY_MAX_CANDIDATES` (`100,000`) bits, maps vectors $\leftrightarrow$ indices from `report.search_bound`, builds 1D/2D/3D+ pinned 2D slice views, preserves `componentwise_max_is_safe`, and exposes zero partial data on non-`WHY_OK`.
4. **M6.4.2 Refresh & State Controller (`gui/space_controller.h`, `gui/space_controller.c`)**:
   - Pure C11 (zero GTK/Cairo). Owns a heap-allocated `SpaceModel` and active `SpaceSliceSpec`; refreshes into a new `SpaceModel` before swapping and freeing the old one; clears old/partial data and keeps status codes on failure.
   - `space_controller_sync_model_state()` detects cleared or replaced contexts (different `pid`, `m`, `rejected_request`, or `state_version` vs collected `SpaceModel`), clearing stale data and returning `false` so callers refresh; state changes leaving the context intact mark `is_historical = gui_model_is_why_not_stale(m)`.
   - `space_controller_set_axes()` pins dimensions that cease to be axes to `rejected_request[j]` clamped to `[0, search_bound[j]]`; invalid slice selections leave `slice` unchanged and never rerun the engine. Views returned by `space_controller_get_1d_view()` / `get_2d_view()` clear `model = NULL` so no view holds a dangling `SpaceModel *`.
5. **M6.4.3 1D Spectrum View (`gui/space_view.h`, `gui/space_view.c`, `gui/whynot_view.c`)**:
   - `GtkDrawingArea` + Cairo widget mounted inside `gui/whynot_view.c` (`whynot_refresh()` refreshes it on model changes, map, and re-evaluation). Reads solely from `SpaceController` (never computes safety itself).
   - For 1 resource: renders one cell per candidate with non-color encodings (`[OK]` + top bar for safe; `[NO]` + diagonal hatching for unsafe) plus distinct marker shapes/letters (`R` triangle for rejected, `N` diamond for nearest safe, `M`/`M!` solid/open circle for component-wise max) and a visible legend.
   - Hover (`GtkEventControllerMotion`) and click (`GtkGestureClick`) update the readout with candidate value, classification, and markers.
   - Supports up to `100,000` cells via virtualized horizontal `GtkScrollbar`/`GtkAdjustment` scrolling (`SPACE_VIEW_MIN_CELL_WIDTH = 14.0`): widget and Cairo surface stay viewport-sized and only visible cells `[first_cell .. last_cell]` are drawn.
   - Labels historical snapshots (`1D SPECTRUM (HISTORICAL)` + amber border), clear `NO DATA` and `OVERSIZED (>100k)` states, and `"view not implemented yet"` for 2+ resources.
   - Engine files (`engine/banker.c`, `engine/banker.h`) remain untouched.

---

## 2. What Is Done

- `docs/M6-Phase4-Implementation-Plan.md` — Simplified plan with single GTK main-thread rule and no draw-acknowledgement section.
- `gui/space_model.[ch]` + `tests/test_space_model.c` (7 suites).
- `gui/space_controller.[ch]` + `tests/test_space_controller.c` (6 suites, including context replacement on second rejection & re-evaluation, ordinary staleness, and rejected-value pinning on `set_axes`).
- `gui/space_view.[ch]`, `gui/whynot_view.[ch]`, `gui/app.c`, `gui/main.c`, `gui/smoke.c` (Check 12/13 1D spectrum tests; `--demo-1d-spectrum` flag for CI screenshot).
- `Makefile` & `.github/workflows/ci.yml` — `test_space_model`, `test_space_controller`, `test_space_controller_asan`, GUI build sources, and `gtk4-1d-spectrum-screenshot` CI capture/validation/upload.

---

## 3. Test Results

### Executed & Passed on Local Host (MinGW GCC 6.3.0, `-std=c11 -g -O2 -Wall -Wextra -Wpedantic -Wshadow`)

1. **`test_banker`**: `24092 checks, 0 failures` (exit `0`).
2. **`test_model`**: `ALL 31 APPLICATION MODEL TESTS PASSED SUCCESSFULLY!` (exit `0`).
3. **`test_space_model`**: `ALL 7 SpaceModel TEST SUITES PASSED!` (exit `0`).
4. **`test_space_controller`**: `ALL 6 SpaceController TEST SUITES PASSED!` (exit `0`).

### Could Not Run on This Windows Host (Verified in GitHub Actions `ubuntu-26.04` CI)

- `make test_space_controller_asan`, `make ubsan`, `make sanitize`, `make test_threads*`, `make tsan` (MinGW GCC 6.3.0 ICE on `-fsanitize=undefined` and no `<pthread.h>`).
- `make gui`, `make test_gui`, and `resourceguard_gui --demo-1d-spectrum` screenshot capture (no GTK4 / `pkg-config` / `xvfb-run` on Windows host).

---

## 4. What Is Next

1. Verify green GitHub Actions CI run (`ubuntu-26.04`) and inspect `gtk4-1d-spectrum-screenshot` artifact.
2. **M6.4.4**: 2D heatmap Cairo rendering, aspect-ratio sizing, and hover/click cell hit-testing inside `gui/space_view.c`.
3. **M6.4.5**: 3D+ axis selectors and pinned-dimension slice controls wired to `space_controller_set_axes()` / `space_controller_set_pin()`.
4. **M6.4.6 — M6.4.7**: Final GTK/Cairo polish, sanitizer targets, and `bench_whynot` across `WL-01`..`WL-12`.
