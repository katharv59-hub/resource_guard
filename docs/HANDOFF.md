# ResourceGuard M7.2 Handoff — Concurrency Lab (after M6.4 & M7.1 Merged into `main`)

- **Branch**: `feature/m7-concurrency-lab`
- **Base Commit**: `e6c21cc87303feaf5ee850325c54697f7e5d6d35` (`main`, containing fast-forward merged `M6 Phase 4` + `M7.1` Event History)
- **Host Environment**: Windows (MinGW GCC 6.3.0; no WSL, no `pkg-config`/GTK4, no `xvfb-run`, no `pthread.h`); CI verified on `ubuntu-26.04` (GCC 15.2.0, GTK 4.22.4, Xvfb).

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
9. **Rendering & Layout Fixes (`4e8acb0`, `5940b23`, `5212d23`)**:
   - Added `cairo_new_sub_path(cr)` before all four marker `cairo_arc()` calls in `gui/space_view.c` (1D and 2D) so circular marker arcs do not connect back to prior `cairo_show_text` glyph paths (`R`–`M!` stray-line fix).
   - Replaced wide single-row horizontal boxes/labels in `gui/space_view.c` and `gui/whynot_view.c` with `GtkFlowBox` / wrapped labels (`width_chars`), disabled `gtk_stack_set_hhomogeneous(..., FALSE)` in `gui/window.c`, and wrapped `System Resources` matrix grids in horizontal `GtkScrolledWindow`s (`gui/pages.c`).
   - Added `CHECK 14.3` in `gui/smoke.c` verifying that the `Why-not` page and window minimum widths fit the default `<= 1280px` window with `BANKER_MAX_RES` (`8` resources) and all 3 out-of-slice banners simultaneously visible (`page_min=492 <= def`, `win_min <= def`, `win_w <= 1280`).
10. **M6.4.7 Performance & Memory Benchmarks (`tests/bench_whynot.c`, `gui/smoke.c --benchmark`, `.github/workflows/ci.yml`)**:
    - Measured collection time, heap memory (`SpaceController + SpaceModel + bitset`), peak RSS, and GTK4+Cairo draw time across minimal `WHY_OK`, `1,000`, `10,000`, and `100,000` candidates (3 warmup + 10 measured runs per case).
    - Note: `banker_request()` returns `REQ_GRANTED` for an all-zero vector (`bound=[0], req=[0]`), so `banker_why_not()` returns `WHY_ERR_NOT_UNSAFE` at 1 candidate; benchmarks therefore record both `Empty/1-cand NO_DATA` draw and the minimum valid `WHY_OK` search (`2` candidates: `bound=[1], req=[1]`).
    - Both collection (`<= 3.15 ms` on Linux CI, `<= 6.18 ms` on Windows) and Cairo draw (`0.158 ms` 1D, `1.016 ms` 2D at `100,000` candidates) show $O(1)$ viewport draw scaling and tiny heap usage (`13,772 B` total at 100k); no optimization needed or performed.

11. **M7.1 Event History Recording (`gui/model.h`, `gui/model.c`, `tests/test_model.c`)**:
    - Fixed-capacity `500`-event ring buffer (`GUI_HISTORY_CAPACITY`) inside `GuiModel`, dropping oldest entries when full.
    - Records every scenario load (`load_demo`, `load_scenario` success/failure, `reset_to_original`), draft commit (`BANKER_OK` and validation-rejected), and request (`REQ_GRANTED`, `REQ_DENIED_UNSAFE`, `REQ_WAIT_UNAVAILABLE`, `REQ_ERR_*`) once inside `GuiModel`, copying all values (`seq`, `timestamp_us`, `type`, `result`, `raw_result`, `pid`, `res_count`, `request[]`, `version_before`, `version_after`, `detail`) with zero stored pointers and without altering return values or `observers` behavior.
    - Preserves `m->observers` silence on denied/waiting/invalid requests while notifying a separate `history_observers` list on every recorded event and `gui_model_clear_history()`.
12. **M7.1 Event History Page (`gui/history_view.h`, `gui/history_view.c`, `gui/window.c`, `gui/smoke.c`, `gui/app.c`, `gui/main.c`)**:
    - Replaces the Milestone 7 Event History placeholder with a newest-first audit log supporting result filtering (`All`, `Granted`, `Denied (Unsafe)`, `Waiting (Unavailable)`, `Invalid / Failed`, `Loaded / Committed`), `Clear History` button, explicit empty states, and no disk export/saving.
    - Uses `GtkListView` + `GListStore` + `GtkCustomFilter` + `GtkFilterListModel` + `GtkNoSelection` + `GtkSignalListItemFactory` so GTK4 allocates only a bounded viewport/pool widget window (`205` pooled rows vs `500` cards) with lightweight horizontal `GtkBox` badges and wrapped detail text, fitting the default window with `8` resources (`BANKER_MAX_RES`).
    - Checks `gtk_widget_get_mapped(page_box)` and `gtk_stack_get_visible_child(stack) == page_box` (`notify::visible-child` + `map`) so requests arriving while the Event History tab is hidden defer refresh (`needs_refresh = true`) without building/rebuilding until the page is opened, and uses incremental `O(k)` splice prepends when live.
    - Follows the page observer/teardown pattern (`destroy` on `page_box`, `list_view`, `hooked_stack` + `g_object_set_data_full` cleanup) and adds `--demo-history`, `--bench-history`, `CHECK 15` (denied live updates, filter, clear, hidden deferral, bounded rows at 500 events, 8-resource width), `CHECK 16` (removal/recreation/observer disposal), and CI `gtk4-history-screenshot`.
13. **M7.1 Readability (`gui/history_view.c`, commit `d6cf419`)**:
    - Eliminates duplicated outcome phrasing in row detail lines (single concise explanation paired with the top result badge).
    - Formats event timestamps in local wall-clock time (`localtime_r` / `localtime` -> `HH:MM:SS.mmm`) instead of UTC.

---

## 2. What Is Done

- **M6 Phase 4 (`M6.4.1`–`M6.4.7`)**: Fast-forward merged into `main` at `837b480` (CI green on `main` run `51659109019`).
- `gui/model.[ch]` + `tests/test_model.c` (`TEST 1`–`35`): 500-event ring buffer, all event types, value copies, overflow, clearing, and isolated history-observer notifications on denied/waiting/invalid requests.
- `gui/history_view.[ch]`, `gui/pages.[ch]`, `gui/window.c`, `gui/style.[c/css]`, `gui/main.c`, `gui/app.c`, `gui/smoke.c` (`CHECK 15` & `CHECK 16`), `Makefile`, and `.github/workflows/ci.yml` (`--demo-history`, `--bench-history`, validation, and `gtk4-history-screenshot` artifact).

---

## 3. Test Results

### Executed & Passed on Local Host (MinGW GCC 6.3.0, `-std=c11 -O2 -Wall -Wextra -Wpedantic -Wshadow`)

1. **`test_banker`**: `24092 checks, 0 failures` (exit `0`).
2. **`test_space_model`**: `ALL 7 SpaceModel TEST SUITES PASSED!` (exit `0`).
3. **`test_space_controller`**: `ALL 6 SpaceController TEST SUITES PASSED!` (exit `0`).
4. Note on **`test_model`**: `TEST 1/15` through `TEST 12/15` pass locally on Windows; `TEST 13/15` (`mkdtemp("/tmp/...")`) is Linux/POSIX-only and passes in CI.
5. **`bench_whynot.exe` (Windows host: Windows 11, 13th Gen Intel Core i7-13620H, 15.64 GB RAM, MinGW GCC 6.3.0)**:
   - `1D min WHY_OK (2)`: avg `0.001 ms`, `1,261 B` (`bits=1 B`)
   - `1D 1,000`: avg `0.052 ms`, `1,385 B` (`bits=125 B`)
   - `2D 1,000 (10x100)`: avg `0.052 ms`, `1,385 B` (`bits=125 B`)
   - `1D 10,000`: avg `0.650 ms`, `2,510 B` (`bits=1,250 B`)
   - `2D 10,000 (100x100)`: avg `0.695 ms`, `2,510 B` (`bits=1,250 B`)
   - `1D 100,000`: avg `5.922 ms`, `13,760 B` (`bits=12,500 B`)
   - `2D 100,000 (100x1000)`: avg `6.183 ms`, `13,760 B` (`bits=12,500 B`)

### Verified in GitHub Actions `ubuntu-26.04` CI (Run `51648865811`, GCC 15.2.0, GTK 4.22.4, Intel Xeon 6975P-C)

- All 27 active CI steps passed: `test_banker` (+ UBSan, ASan+UBSan), `test_threading` (+ UBSan, TSan, ASan), `test_model`, `test_space_model`, `test_space_controller` (+ ASan+UBSan), GTK4 app build, all 15 `--smoke-test` assertions under Xvfb, M6.4.7 benchmarks, and non-blank screenshot validation/uploads (`gtk4-app-screenshot`, `gtk4-1d-spectrum-screenshot`, `gtk4-2d-heatmap-screenshot`, `gtk4-slice-screenshot`).
- **CI M6.4.7 Collection, Memory (`Peak RSS = 5,732 KB`) & GTK4+Cairo Draw Results**:
  - `Empty/1-cand NO_DATA` (0 cands): GTK collect `0.001 ms`, draw `0.000 ms`, `64 B`
  - `1D min WHY_OK` (2 cands): pure C collect `0.002 ms` (GTK `0.005 ms`), draw `0.000 ms`, `1,273 B`
  - `1D 1,000`: pure C collect `0.030 ms` (GTK `0.035 ms`), draw `0.152 ms`, `1,397 B`
  - `2D 1,000 (10x100)`: pure C collect `0.032 ms` (GTK `0.036 ms`), draw `0.358 ms`, `1,397 B`
  - `1D 10,000`: pure C collect `0.302 ms` (GTK `0.309 ms`), draw `0.156 ms`, `2,522 B`
  - `2D 10,000 (100x100)`: pure C collect `0.307 ms` (GTK `0.323 ms`), draw `1.008 ms`, `2,522 B`
  - `1D 100,000`: pure C collect `2.936 ms` (GTK `3.148 ms`), draw `0.158 ms`, `13,772 B`
  - `2D 100,000 (100x1000)`: pure C collect `3.120 ms` (GTK `3.148 ms`), draw `1.016 ms`, `13,772 B`

### M7.1 500-Event History UI Benchmark (`ubuntu-26.04`, GTK `4.22.4`, `./resourceguard_gui --bench-history`)

Measured across 2 warm-up + 10 recorded iterations per case at 500 stored events (target `< 50 ms`):

| Operation (500 events) | Before (`6bf612e`, Run `51742789829`) Avg / Max | After (`97910e8`, Run `51744200673`) Avg / Max | Target (`< 50 ms`) |
|---|---|---|---|
| Request with History hidden | `79.745 ms` / `81.679 ms` | `0.002 ms` / `0.003 ms` | Pass |
| Opening History page | `221.234 ms` / `228.023 ms` | `0.151 ms` / `0.179 ms` | Pass |
| Request with History visible | `225.364 ms` / `233.702 ms` | `0.110 ms` / `0.155 ms` | Pass |
| Changing result filter | `205.591 ms` / `207.015 ms` | `42.567 ms` / `43.490 ms` | Pass |

`GtkListView` pooled rows at `500` events: `setup_rows = 205`, `bound_rows = 205` (`< 250`).

14. **M7.2 Concurrency Lab Engine Checks, Runner & GTK4 Page (`engine/threading.c`, `gui/lab_runner.[ch]`, `gui/concurrency_view.[ch]`, `tests/test_lab_runner.c`)**:
    - `engine/threading.c` (`6e6bc8b`): `worker_safe` now calls `banker_validate` and `banker_is_safe` after every grant and every release (zero-Need, probabilistic, completion) while still holding `state_mtx`, incrementing `invariant_violations` and `unsafe_states_observed` and logging `TSIM_VIOLATION_INVALID`/`TSIM_VIOLATION_UNSAFE` outside the lock. Verified deliberately broken invalid + unsafe state detection temporarily on `tmp/verify-safe-check` (`51747925633`, `51748142199`) before deleting the throwaway branch.
    - `gui/lab_runner.[ch]` (`0dad6b8`): Pure C11 + POSIX-threads adapter (no GTK) that copies initial `BankerState`, `ThreadSimConfig`, and `ThreadSimToctouPair`, enforces limits (`1..100` requests/proc, `0..1000 us` think/gap delays), validates safe initial state and distinct individually-grantable TOCTOU pair requests with clear rejection reasons, runs `tsim`, and returns copied `ThreadSimResults` + `ThreadSimEvent[]`. Covered by `tests/test_lab_runner.c` (normal, TSan, ASan+UBSan in CI).
    - `gui/concurrency_view.[ch]` (`dcfb0f9`): Executes each simulation asynchronously via one `GTask` without exposing `GuiModel` or widgets to the worker thread, holds `GApplication` until `GTask` completes, disables Run while running / unloaded / uncommitted draft / unsafe current state, keeps TOCTOU pair inputs editable with clear rejection explanations, displays invalid violations and unsafe states separately, renders events in a virtualized `GtkListView`, fits the default window with `8` resources, and safely ignores completion updates when closed or removed mid-run via a main-thread `ConcurrencyViewToken`.
    - Added `--demo-concurrency`, `CHECK 16`–`17` in `gui/smoke.c` (including conflicting pair `invariant_violations + unsafe_states_observed > 0`, mid-run page removal, and mid-run window close), CI `gtk4-concurrency-screenshot`, and updated `README.md`.
15. **M7.2 Hardening (`gui/concurrency_view.c`, `gui/smoke.c`, `gui/app.c`, `.github/workflows/ci.yml`)**:
    - Replaced `gtk_box_remove` on `GtkFlowBox` in `clear_flow_box()` with `gtk_flow_box_remove()` (`3a75828`) and added exact pair-input child count assertions on `3 -> 8` and `8 -> 3` transitions.
    - Added `g_log_set_writer_func()` in `gui/smoke.c` (`4fe28fb`) so `--smoke-test` fails on any GTK/GLib `CRITICAL`/`ERROR` log; verified failure before `3a75828` (492 `gtk_box_remove` criticals, zero other criticals) and zero criticals after.
    - Wrapped `Concurrency Lab` inside a vertical `GtkScrolledWindow` (`outer_scrolled`), added compact `.card.metric-tile` padding, set `min-content-height = 260` on `list_scrolled`, and added `1280x800` height, reachability, and `GtkListView` virtualization checks at `8` resources with TOCTOU pair inputs open (`b89a603`).
    - Added earlier-state warning banner (`banner_stale`) tracking `last_result_state_version` vs `model->state_version` (`aceacd6`) plus `--demo-concurrency-8res` and CI `gtk4-concurrency-8res-screenshot`.

---

## 4. What Is Next

1. Review `feature/m7-concurrency-lab` for merge into `main` (do not merge without explicit user authorization).
2. Phase 6 Release documentation/tags when ready.
