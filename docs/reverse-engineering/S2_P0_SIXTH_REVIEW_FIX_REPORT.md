# S2 P0 Sixth-Review Fix Report

## Scope

This pass fixes the two sixth-review runtime-readiness defects in the existing offline/mock S2 P0 tooling on `review/s2-fixed-review`:

- `tools/capture/s2_pilot_runner.py`
- `tools/capture/s2_event_logger.py`
- `tools/capture/test_s2_pilot_runner.py`
- `tools/capture/test_s2_attribution.py`

No live S2 experiment was run. No DOSBox-X process, MCP/GDB transport, SCORCH.EXE execution, guest memory/register reads/writes, or real breakpoint hits were performed. Runtime addresses remain unconfirmed until a real DOSBox-X/MCP run produces breakpoint hits that pass CS:IP/bytes/DS/load_seg gates and required return checks.

No `src/core/*`, original `SCORCH.EXE`, Ghidra project, DOSBox-X config, or `tools/capture/capture_harness.py` changes were made. `review-artifacts/unpacked/S2-fixed-review/` was not modified. No unrelated pre-existing working-tree changes were reverted or committed.

## Finding 1 (P0) - rng_init confirmation required wrong/omitted return_match

### Problem
`rng_init` events could be treated as runtime-confirmed by the 4 mandatory gates (CS:IP/bytes/DS/load_seg) even when `return_match` was false or missing. The logger did not reject such an event.

### Fix
- `tools/capture/s2_pilot_runner.py`
  - `observe_hit()` now computes confirmation as: mandatory 4 gates pass, and for `rng_init` also requires `gate_detail.return_match is True`. It also prevents confirmation when `return_match` is explicitly false for anchor breakpoints (`rng_init`, `post_init_return`).
  - `rng_init` now carries `gate_detail.return_match` as part of confirmation evidence (existing behavior retained; confirmation logic now depends on it).
  - Anchor sequencing/gate failure path records `return_match` in `gate_detail` and does not confirm events with explicit false return_match.
- `tools/capture/s2_event_logger.py`
  - `validate_event()` now rejects anchor-confirmed events where return_match evidence is explicitly false.
  - For `bp_id == "rng_init"`, `expected_runtime_confirmed==true` is rejected unless return_match is explicitly true (`gate_detail.return_match` when `gate_detail` is present; otherwise `gate.return_match`).
  - Existing required gate completeness and "no confirmed=true on failed mandatory gate" checks remain.

### Evidence preserved
- Gate-failure events still record `gate` (4 mandatory gates) and `gate_detail` including `return_match`/return addresses when available.
- Wrong init return is logged as a gate failure (`return_match=false`, `expected_runtime_confirmed=false`) and stops the run before wrapper/R250 observation.

## Finding 2 (P0) - wrapper/R250 observation not bound to same-session confirmed anchors

### Problem
Wrapper/R250-step events could be accepted without proving `rng_init` and `post_init_return` were confirmed in the same run/session state.

### Fix
- `tools/capture/s2_pilot_runner.py`
  - Added per-run anchor state in `PilotState`: `anchor_rng_init_confirmed`, `anchor_post_init_confirmed`, and `anchors_confirmed` (all start false per runner instance).
  - `observe_hit()` enforces same-run startup anchor sequencing:
    - wrapper/r250 hits are rejected before stack/RNG/caller reads when anchors are not confirmed in the current run (`anchor_sequence`, no event logged, no memreads);
    - `post_init_return` observed before confirmed `rng_init` is recorded as a gate-failure event (`return_match=false`, `expected_runtime_confirmed=false`) and stops with `gate_failure`.
  - `rng_init` confirmation sets only rng_init anchor state; `post_init_return` confirmation sets full anchors-confirmed state only after `rng_init` is already confirmed in the same run and return match passes.
  - Wrapper/R250 modes now arm required startup anchors too (`MODE_TO_BP_IDS`): `wrapper` => `rng_init, post_init_return, rng_wrapper`; `r250_step` => `rng_init, post_init_return, rng_step`. This prevents "armed wrapper but no anchors possible" drift while keeping anchors-only mode.
  - Existing BP-arm failure handling still stops before hit processing (`arm_breakpoints()` raises on any non-ok arm result; `run_mock_script()` exits before processing hits).
  - `S2PilotRunner` is now single-use for `run_mock_script()`: a reused instance raises `PilotError` immediately (before `_ensure_run_start()`, EXE verification, breakpoint arming, client calls, logger writes, or memreads). Old state is not reset/reused.

### Sequencing properties
- No cross-run anchor reuse: anchor confirmation is stored only in the runner instance state for the current run; a new runner starts unconfirmed.
- No wrapper/r250 reads before anchors confirmed: the anchor precondition in `observe_hit()` runs before `read_stack_return()`/`read_rng_state_metadata()`.
- Missing/out-of-order/failed anchors fail closed and stop the run.
- Anchors-only mode remains supported.
- Runner instances are single-use for `run_mock_script()`; a second call is rejected before any client/logger/memread operations.

## Tests added/updated

### `tools/capture/test_s2_attribution.py`
- Added `test_rng_init_return_match_required_for_confirmation()`:
  - confirms rng_init event is valid when return_match is explicitly true;
  - rejects rng_init confirmed event when return_match is false;
  - rejects rng_init confirmed event when return_match is missing;
  - keeps non-init event validation behavior.

### `tools/capture/test_s2_pilot_runner.py`
- Updated fixtures for anchor-aware sequencing (`wrapper`/`r250_step` now include anchors; helper to observe valid anchors in same run).
- Added/covered required sixth-review cases:
  - wrong init return => `return_match=false`, `expected_runtime_confirmed=false`, gate_failure stop, no post-failure event.
  - wrapper before anchors rejected (`anchor_sequence`, no event, no memreads).
  - wrapper after valid anchors in same run accepted.
  - previous-run anchors do not authorize a new runner instance.
  - missing/out-of-order anchors stop before wrapper memreads (missing post_init_return; post_init_return before rng_init).
  - BP arm failure still prevents hit processing (existing tests retained; wrapper mode now arms anchors+wrapper and still fails closed on arm error).
  - graceful QUIT attempted on stop; QUIT failures preserve primary error (existing transport-exception tests retained; updated to include valid anchors before wrapper-induced primary errors).
  - runner is single-use: first `run_mock_script()` with valid anchors passes; second call on same runner is rejected before any client/logger operations.
  - new runner instance starts with unconfirmed anchors/counters.

## Exact offline validation run

Commands run:

```bash
python3 -m py_compile tools/capture/s2_pilot_runner.py tools/capture/s2_event_logger.py tools/capture/test_s2_pilot_runner.py tools/capture/test_s2_attribution.py
PYTHONPATH=tools/capture python3 tools/capture/test_s2_attribution.py
PYTHONPATH=tools/capture python3 tools/capture/test_s2_pilot_runner.py
git diff --check
git status --short
git diff --stat -- tools/capture/s2_event_logger.py tools/capture/s2_pilot_runner.py tools/capture/test_s2_attribution.py tools/capture/test_s2_pilot_runner.py
```

Results:

- `py_compile`: PASS (`COMPILE_OK`)
- `test_s2_attribution.py`: PASS (`16/16 passed`)
- `test_s2_pilot_runner.py`: PASS (`42/42 passed`)
- `git diff --check`: PASS (no output)

## Files actually changed for this task

- `tools/capture/s2_event_logger.py`
- `tools/capture/s2_pilot_runner.py`
- `tools/capture/test_s2_attribution.py`
- `tools/capture/test_s2_pilot_runner.py`
- `docs/reverse-engineering/S2_P0_SIXTH_REVIEW_FIX_REPORT.md`

## Runtime-readiness statement (explicit)

This is **not** runtime-confirmed S2 evidence. The fixes are offline/mock-only and were validated only by local Python compile/tests and mock harness behavior. Do not mark S2 P0 ready for live pilot or runtime-confirmed based on this report.

The unconfirmed runtime addresses (`341C:048B`, `341C:0099`, and related expected points) remain unconfirmed until a real DOSBox-X session provides breakpoint hits that pass CS:IP, bytes, DS, load_seg gates and required return checks (including rng_init return_match and same-session startup anchor confirmation).
