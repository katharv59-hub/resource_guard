# ResourceGuard M6 Phase 4 — Handoff (`M6.4.1`–`M6.4.5`)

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
   - Labels historical snapshots (`1D SPECTRUM (HISTORICAL)` + amber border), clear `NO DATA` and `OVERSIZED (>100k)` states.
6. **M6.4.4 2D Heatmap (`gui/space_view.h`, `gui/space_view.c`, `gui/smoke.c`)**:
   - Extended `SpaceView` inside `GtkGrid` with paired horizontal + vertical `GtkScrollbar`/`GtkAdjustment`s (`SPACE_VIEW_MIN_CELL_WIDTH_2D = 18.0`, `SPACE_VIEW_MIN_CELL_HEIGHT_2D = 18.0`), drawing only visible cells `[first_x..last_x] x [first_y..last_y]`.
   - Origin `(0, 0)` at bottom-left, X (`R<axis_x>`) left-to-right and Y (`R<axis_y>`) bottom-to-top with numeric ticks and resource axis labels.
   - Shares safe/unsafe cell patterns (`[OK]`/top bar vs `[NO]`/diagonal hatching) and `R`/`N`/`M`/`M!` markers; updates legend chip and status text explicitly when component-wise max is unsafe (`M! ○ = Comp. Max (UNSAFE)`).
   - Hover and click show full candidate vector, safety classification, and marker tags. Verified with unsafe-max `2x2`, very wide (`2001x3`), very tall (`3x2001`), and near-100k (`316x316 = 99,856`) smoke scenarios.
7. **M6.4.5 3+ Resource Slices (`gui/space_view.h`, `gui/space_view.c`, `gui/smoke.c`, `gui/main.c`, `gui/app.c`, `.github/workflows/ci.yml`)**:
   - Reuses the exact 2D heatmap renderer/scrolling/hit-testing for `dim_count >= 3`.
   - Adds `GtkDropDown` X/Y axis selectors and bounded per-pin `GtkSpinButton` controls (`0 .. report.search_bound[j]`) driven solely through `SpaceController` (`space_controller_set_axes()`, `space_controller_set_pin()`, `space_controller_set_slice()`) without rerunning the engine.
   - Always displays active pinned coordinates (`label_pinned_summary` + status line) and detects out-of-slice `Rejected`, `Nearest Safe`, and `Comp. Max` markers with dedicated `"Jump to ... Slice"` buttons.
   - Added `--demo-2d` and `--demo-slice` CLI flags and CI screenshot capture, validation, and artifact upload (`gtk4-2d-heatmap-screenshot`, `gtk4-slice-screenshot`).
8. **GTK 4.14 `gtk_stack_remove` Investigation (Item 4 — Investigated Only, No Code Change)**:
   - Inspected all dynamic page lifecycles (`safety_view.c`, `request_view.c`, `whynot_view.c`, `pages.c`, `window.c`) and GTK 4.14 vs 4.16 source (`gtk/gtkstack.c`, `gtk/gtkstacksidebar.c`).
   - ResourceGuard attaches `"destroy"` on inner `page_box` and `g_object_set_data_full(..., on_*_free)` on outer `scrolled` (`GtkScrolledWindow`), unregistering model observers during `gtk_widget_dispose(scrolled)` before `g_free(w)` in `finalize(scrolled)`.
   - The GTK 4.14 segfault in `gtk_stack_remove()` matches upstream **GNOME/gtk issue `#5917`** (*"`GtkStackSidebar`: segfault when removing a `GtkStack` page"*): in GTK 4.14, `stack_remove()` unrefs/frees the removed `GtkStackPage` before emitting `items-changed`, while `GtkStackSidebar::add_child()` inserted `page` into `self->rows` (`g_hash_table_new(NULL, NULL)`) without holding a reference — so `clear_sidebar()` dereferences the freed `GtkStackPage` in `g_signal_handlers_disconnect_by_func()`.
   - Fixed upstream in GTK 4.16 via commit `a484e8fc` (`stack-sidebar: Hold reference to page`), which aligns with `gtk_stack_remove` crashing on GTK 4.14 (Ubuntu 24.04) and passing on GTK 4.16+ (Ubuntu 26.04).
   - Engine files (`engine/banker.c`, `engine/banker.h`) remain untouched.

---

## 2. What Is Done

- `docs/M6-Phase4-Implementation-Plan.md` — Simplified plan with single GTK main-thread rule and no draw-acknowledgement section.
- `gui/space_model.[ch]` + `tests/test_space_model.c` (7 suites).
- `gui/space_controller.[ch]` + `tests/test_space_controller.c` (6 suites, including context replacement on second rejection & re-evaluation, ordinary staleness, and rejected-value pinning on `set_axes`).
- `gui/space_view.[ch]`, `gui/whynot_view.[ch]`, `gui/app.c`, `gui/main.c`, `gui/smoke.c` (`CHECK 12` 1D spectrum, `CHECK 13` 2D heatmap including wide/tall/near-100k virtualized grids, `CHECK 14` 3D/4D slice controls + out-of-slice jump buttons + zero engine rerun, `CHECK 15` page removal; `--demo-1d-spectrum`, `--demo-2d`, `--demo-slice` flags).
- `Makefile` & `.github/workflows/ci.yml` — `test_space_model`, `test_space_controller`, `test_space_controller_asan`, GUI build sources, and CI capture/validation/upload for `gtk4-1d-spectrum-screenshot`, `gtk4-2d-heatmap-screenshot`, and `gtk4-slice-screenshot`.

---

## 3. Test Results

### Executed & Passed on Local Host (MinGW GCC 6.3.0, `-std=c11 -g -O2 -Wall -Wextra -Wpedantic -Wshadow`)

1. **`test_banker`**: `24092 checks, 0 failures` (exit `0`).
2. **`test_space_model`**: `ALL 7 SpaceModel TEST SUITES PASSED!` (exit `0`).
3. **`test_space_controller`**: `ALL 6 SpaceController TEST SUITES PASSED!` (exit `0`).
4. Note on **`test_model`**: `TEST 1/15` through `TEST 12/15` pass locally on Windows; `TEST 13/15` (`mkdtemp("/tmp/...")`) is Linux/POSIX-only and verified in CI.
5. **GTK GUI strict C11 syntax/shadow check** (`gcc -std=c11 -Wall -Wextra -Wpedantic -Wshadow -Werror -c` against GTK stub header on `space_view.c`, `main.c`, `app.c`, `smoke.c`): passed cleanly.

### Could Not Run on This Windows Host (Verified in GitHub Actions `ubuntu-26.04` CI)

- `make test_space_controller_asan`, `make ubsan`, `make sanitize`, `make test_threads*`, `make tsan` (MinGW GCC 6.3.0 ICE on `-fsanitize=undefined` and no `<pthread.h>`).
- `make test_model` (POSIX `/tmp` lookup regression test in `TEST 13/15`).
- `make gui`, `make test_gui`, and `--demo-1d-spectrum` / `--demo-2d` / `--demo-slice` screenshot capture (no GTK4 / `pkg-config` / `xvfb-run` on Windows host).

---

## 4. What Is Next

1. Review Item 4 finding with user before deciding whether any GTK 4.14 compatibility workaround (e.g., clearing `GtkStackSidebar` stack binding before bulk removals or keeping GTK >= 4.16 requirement) is desired.
2. **M6.4.6 — M6.4.7**: Final GTK/Cairo polish, sanitizer targets, and `bench_whynot` across `WL-01`..`WL-12`.
