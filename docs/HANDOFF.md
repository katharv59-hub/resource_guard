# ResourceGuard M6 Phase 4 — Handoff (`M6.4.1`)

- **Branch**: `feature/m6-phase4-visualization`
- **Base Commit**: `7b9314aa81153920e767b3845f109ed57ab7d70e` (`feature/why-not-intelligence`)
- **Host Environment**: Windows (MinGW GCC 6.3.0; no WSL, no `pkg-config`/GTK4, no `xvfb-run`, no `pthread.h`)

---

## 1. Decisions

1. **Single-Threaded GUI Rule (Task 1)**:
   - Verified `gui/*.c` and `gui/*.h` create zero threads and do not include `engine/threading.h` or `<pthread.h>`.
   - Removed the runtime `owning_thread` guard, `fprintf`/`SIGPIPE` diagnostic contract, `GMainContext` contention checks, and `THR-*` subprocess tests in favor of one documented rule in `docs/M6-Phase4-Implementation-Plan.md`: `GuiModel` is single-threaded and used from the GTK main thread only (or the single test-runner thread in headless tests).
2. **CI & Documentation (Task 2)**:
   - Updated `.github/workflows/ci.yml` to run on `ubuntu-26.04`.
   - Updated `README.md` to specify GTK **4.16 or newer** and reflect the implemented GUI (`gui/`), `GuiModel` (`tests/test_model.c`), and `engine/threading.c` (`tests/test_threading.c`) rather than outdated "not started / planned" text.
3. **M6.4.1 Data Model & Layout Engine (Task 3)**:
   - Implemented pure-C11 `gui/space_model.h` and `gui/space_model.c` with zero GTK or Cairo dependencies.
   - `space_model_collect()` runs `gui_model_run_why_not()` with a `BankerWhyVisitor` callback against the captured `WhyNotContext` snapshot, copying each active vector inside the callback.
   - Safe/unsafe flags are stored in a bitset (`safe_bits`) up to `BANKER_WHY_MAX_CANDIDATES` (`100,000`), using row-major strides derived directly from `report.search_bound`.
   - Provides 1D (`SpaceView1D`), 2D (`SpaceView2D`), and 3+ resource pinned 2D slice (`SpaceSliceSpec` + `SpaceView2D`) descriptors reporting whether the rejected request, nearest safe request, and component-wise maximum lie in the active view/slice while preserving `componentwise_max_is_safe` (even when `false`).
   - On any non-`WHY_OK` engine result (e.g., `WHY_ERR_SEARCH_SPACE_TOO_LARGE`, `WHY_ERR_BAD_STATE`) or error, `sm` is reset (`has_data = false`, `safe_bits = NULL`) so zero partial or stale data is exposed.
   - Engine files (`engine/banker.c`, `engine/banker.h`) were not modified.

---

## 2. What Is Done

- `docs/M6-Phase4-Implementation-Plan.md` — Simplified M6 Phase 4 plan with single GTK main-thread rule.
- `.github/workflows/ci.yml` — `runs-on: ubuntu-26.04` and new `Run Request-Space Model Tests` (`make test_space_model`) step.
- `README.md` — GTK 4.16+ requirement and accurate GUI/threading/test status.
- `gui/space_model.h` / `gui/space_model.c` — Pure-C11 `SpaceModel` collector, vector $\leftrightarrow$ index bijection, 1D/2D/3D+ slice views, marker presence checks, no-partial-data guard.
- `tests/test_space_model.c` — 7 unit test suites covering empty/no-context, 1D + 0-safe edge case, 2D + unsafe `componentwise_max`, zero bounds (2D & 3D), 3D demo & 4D slices + axis swaps + out-of-range pins, exact `100,000` limit (1D & 3D), and oversized (`100,001`) / non-`WHY_OK` zero-partial-data guarantees.
- `Makefile` — Added `test_space_model` target (`clean` and `.PHONY` updated).

---

## 3. Test Results

### Executed & Passed on Local Host (MinGW GCC 6.3.0, `-std=c11 -g -O2 -Wall -Wextra -Wpedantic -Wshadow`)

1. **`test_banker`**:
   - Command: `gcc -std=c11 -g -O2 -Wall -Wextra -Wpedantic -Wshadow -Iengine tests/test_banker.c engine/banker.c engine/scenario.c -o test_banker.exe; .\test_banker.exe`
   - Result: `random: 3533 safe / 1467 unsafe states; 1410 granted, 103 denied-unsafe, 707 wait, 2780 invalid` / `24092 checks, 0 failures` (exit `0`).
2. **`test_model`**:
   - Command: `gcc -std=c11 -g -O2 -Wall -Wextra -Wpedantic -Wshadow -Iengine -Igui tests/test_model.c gui/model.c engine/banker.c engine/scenario.c -o test_model.exe; .\test_model.exe`
   - Result: `ALL 31 APPLICATION MODEL TESTS PASSED SUCCESSFULLY!` (exit `0`).
3. **`test_space_model`**:
   - Command: `gcc -std=c11 -g -O2 -Wall -Wextra -Wpedantic -Wshadow -Iengine -Igui tests/test_space_model.c gui/space_model.c gui/model.c engine/banker.c engine/scenario.c -o test_space_model.exe; .\test_space_model.exe`
   - Result: `ALL 7 SpaceModel TEST SUITES PASSED!` (exit `0`).

### Could Not Run on This Windows Host (Must Run on Linux / GitHub Actions CI)

- `make ubsan`, `make sanitize`: MinGW GCC 6.3.0 aborted with an internal compiler error on `-fsanitize=undefined` (`pretty-print.c:630`).
- `make test_threads`, `make test_threads_ubsan`, `make tsan`, `make test_threads_sanitize`: Missing POSIX `<pthread.h>` on MinGW (`fatal error: pthread.h: No such file or directory`).
- `make gui`, `make test_gui` (`xvfb-run` smoke test): No `pkg-config`, GTK 4.16+ (`libgtk-4-dev`), `xvfb-run`, or WSL installed on host.
- `make` / `make demo`: Linux GNU `make` and interactive stdin not used; `banker_cli` compiled cleanly with `gcc`.

---

## 4. What Is Next

1. Verify green GitHub Actions CI run on `feature/m6-phase4-visualization` (`ubuntu-26.04`) covering all targets including `make test_space_model`, sanitizers, `make test_threads`, `make gui`, and Xvfb smoke test.
2. **M6.4.2**: Build pure-C11 `SpaceController` (`gui/space_controller.h`, `gui/space_controller.c`) owning `SpaceModel` and active slice, swap-first refresh, axis/pin persistence with bound clamping, and historical/cleared state tracking.
3. **M6.4.3 — M6.4.6**: Implement 1D spectrum, 2D heatmap, 3D+ slice controls, and GTK/Cairo integration in `gui/whynot_view.c`.
4. **M6.4.7**: Benchmark (`bench_whynot`) across `WL-01`..`WL-12` (Cairo rendering UNMEASURED).
