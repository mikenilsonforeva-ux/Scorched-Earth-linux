# S2 P0 Third Review Fix Report (offline/mock only)

Date: 2026-12-17
Branch: `review/s2-fixed-review`
Scope: two independent-review defects from commit `7b81759` (BP arm response validation, QUIT response validation). Offline/mock only.

No DOSBox-X, no MCP, no Ghidra, no Scorched Earth run, no game memory read/write. No changes to original EXE, Ghidra project, DOSBox-X config, `src/core/*`, or other capture files.

## Exact changed files

- `tools/capture/s2_pilot_runner.py`
- `tools/capture/test_s2_pilot_runner.py`
- `docs/reverse-engineering/S2_P0_THIRD_REVIEW_FIX_REPORT.md`

## Changes

### 1) BP arm response validation (`s2_pilot_runner.py`)

- Added `_response_ok(resp)` helper with explicit contract:
  - accepts `MockResponse`-like object with `ok` attribute or dict with `"ok"` key;
  - missing explicit `ok` => `PilotError` (not treated as success);
  - `ok` must be `bool`;
  - returns the explicit bool.
- `arm_breakpoints()` now validates each BP response via `_response_ok()`:
  - invalid/missing `ok` => `stopped_reason="bp_arm_failure"`, error recorded, `PilotError` raised;
  - explicit `ok=False` => `stopped_reason="bp_arm_failure"`, error recorded (includes response), `PilotError` raised;
  - no hit processing continues after arm failure (`run_mock_script()` already aborts on exception and still runs QUIT in `finally`).

### 2) QUIT response validation (`s2_pilot_runner.py`)

- `graceful_quit_mock()` now validates response structure:
  - explicit `ok` required (dict key or attribute), must be bool;
  - explicit `exit_code` required (dict key or attribute), must be int (not bool);
  - explicit `ok=False` => error;
  - non-zero `exit_code` => error;
  - missing required fields => error (no false success).
- On any QUIT validation/failure case:
  - sets `state.stopped_reason="quit_failed"`;
  - appends error to `state.errors`;
  - raises `PilotError`.
- On valid success only (`ok is True` and `exit_code == 0`) returns `{"status": "quit", "response": resp}`.
- `run_mock_script()` was not weakened; it already records QUIT failures in `finally`, sets `stopped_reason="quit_failed"` when appropriate, and raises/returns error status (never masked as `status="ok"`). New tests confirm QUIT errors are not hidden.

## Tests added (`tools/capture/test_s2_pilot_runner.py`)

- `test_bp_arm_failure_dict_ok_false_stops_before_hits` — dict `{"ok": false}` causes BP arm failure, stopped_reason/error set, no memreads/events, QUIT still attempted.
- `test_bp_arm_missing_ok_is_error` — missing explicit `ok` is treated as error (not success), no hits/memreads.
- `test_quit_failure_dict_ok_false` — dict `{"ok": false, ...}` is QUIT failure, recorded/not masked.
- `test_quit_failure_nonzero_exit_code` — `{"ok": true, "exit_code": 1, ...}` is QUIT failure.
- `test_quit_missing_required_fields_is_error` — missing `exit_code` / missing `ok` are errors.
- `test_quit_successful_response_contract` — correct successful response (`ok=True`, `exit_code=0`) yields `status="ok"` and quit payload.

Existing tests were not weakened; they were kept and still pass.

## Commands run

```bash
python3 -m py_compile tools/capture/s2_pilot_runner.py tools/capture/test_s2_pilot_runner.py
PYTHONPATH=tools/capture python3 tools/capture/test_s2_attribution.py
PYTHONPATH=tools/capture python3 tools/capture/test_s2_pilot_runner.py
```

## Results

- `py_compile` (`s2_pilot_runner.py`, `test_s2_pilot_runner.py`): **PASS** (exit 0)
- `PYTHONPATH=tools/capture python3 tools/capture/test_s2_attribution.py`: **15/15 PASS**
- `PYTHONPATH=tools/capture python3 tools/capture/test_s2_pilot_runner.py`: **32/32 PASS**

## Notes / risk

- Mock/offline only; no live DOSBox-X/MCP/Ghidra behavior validated.
- S2 P0 is **not** declared ready for live pilot.
