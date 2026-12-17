# S2 P0 Second Review Fix Report (offline/mock only)

Date: 2026-12-17
Branch: `review/s2-fixed-review`
Base commit: `b61467a Fix S2 event logger validation and pilot limits`

Scope: offline/mock S2 P0 tooling fixes only. **No DOSBox-X, no MCP, no Ghidra, no live memory/register reads/writes.** No game implementation changes.

## 1. Files changed (this task)

- `tools/capture/s2_event_logger.py`
- `tools/capture/s2_pilot_runner.py`
- `tools/capture/test_s2_attribution.py`
- `tools/capture/test_s2_pilot_runner.py`
- `docs/reverse-engineering/S2_P0_SECOND_REVIEW_FIX_REPORT.md`

Not changed: `src/core/*`, `tools/capture/capture_harness.py`, `tools/capture/s2_caller_attribution.py`, `tools/capture/s2_callsite_return_map.json/.md`, original `SCORCH.EXE`, Ghidra project, DOSBox-X config, `review-artifacts/unpacked/S2-fixed-review/*`.

## 2. Fixes

### 2.1 load_seg gate failure emits event (no reads after failure)

- `observe_hit()` now computes load_seg and evaluates gates before stack/RNG/caller reads.
- On `load_seg` mismatch it emits a gate-failure JSONL event with `gate.load_seg_match=false`, `gate_detail.load_seg_match=false`, and `expected_runtime_confirmed=false`.
- No stack return read, no RNG metadata read, no caller attribution is performed after load_seg/gate failure.
- Runner sets `stopped_reason="gate_failure"`, appends error detail, and refuses new events after stop.
- `load_seg` check remains mandatory (not weakened).

### 2.2 Logger partial-write protection / fail-closed

- `S2EventLogger.log_event()` records original file size before append.
- On write/flush exception it rolls back reserved seq (no false successful sequence) and attempts to truncate file back to original size.
- If rollback succeeds, the JSONL file is restored to its previous valid state and logger remains usable for next valid event.
- If rollback fails, logger enters fail-closed state (`_failed_closed=True`, closed) and rejects further writes; the error states rollback failed (no false promise of repair).
- `events_written` increments only after successful flush.

### 2.3 Wall-clock limit fixed to one run start

- Added `PilotState.run_start_mono`; `_ensure_run_start()` anchors once.
- First call sets anchor from explicit `start_mono` (test support) or `now_fn()`. Subsequent calls reuse stored anchor, so repeated `observe_hit()` calls without `start_mono` cannot reset the timer.
- Limit checks run before counter mutation / reads / logging.
- `run_mock_script()` anchors start once for the whole run.

### 2.4 BP arm failure and QUIT handling

- `arm_breakpoints()` treats BP response `ok=False` as error, sets `stopped_reason="bp_arm_failure"`, records error, and raises; no hit processing continues.
- `run_mock_script()` wraps verify/arm/hit lifecycle in try/except/finally; mock QUIT is attempted in `finally`.
- QUIT failure is recorded (`quit_failed:...`, `stopped_reason="quit_failed"` when appropriate) and returned/raised as explicit error (`status="error"`), never masked as `status="ok"`.

### 2.5 Test quality fixes

- Removed swallowed direct bad `client.memread()` call from MEMREAD validation test; test now asserts runner-initiated invalid read does not hit client.
- Added assertions for actual absence of client memread calls in gate-failure/limit cases.
- Existing safety checks were preserved; new regressions added.

## 3. Regression tests added/updated

### `tools/capture/test_s2_attribution.py` (15/15 PASS)

- Added `test_logger_partial_write_rollback_restores_file` (partial JSON line written, OSError raised, file restored, seq/events_written not advanced falsely, next write succeeds, JSONL valid).
- Added `test_logger_failed_rollback_fails_closed` (rollback/truncate fails => fail-closed RuntimeError, no further writes allowed).
- Existing logger validation/limit tests retained.

### `tools/capture/test_s2_pilot_runner.py` (26/26 PASS)

- Updated `test_wrong_load_seg`: asserts gate-failure event in JSONL, `load_seg_match=false`, `expected_runtime_confirmed=false`, no memreads, no stack/rng in event, stopped_reason/errors set, no new events after failure.
- Updated `test_hit_limit_exceeded`: asserts boundary N/N+1, no counter/event advance after reject, runner stopped/refuses new events.
- Added `test_wall_clock_limit_persists_without_start_mono`: multiple direct `observe_hit()` calls without `start_mono`; first passes, later after wall-clock exceeds limit is rejected; timer not reset; no memread on rejected hit.
- Added `test_bp_arm_failure_stops_before_hits`: BP `ok=False` stops run, QUIT still attempted in finally, no hit memreads/events.
- Added `test_quit_failure_is_reported_not_masked`: QUIT error yields explicit error state (`status=error`, `stopped_reason=quit_failed`, error recorded), not `ok`.
- Rewrote `test_memread_validation_before_client` to remove swallowed exception and assert no client memread on invalid runner-initiated read.

Existing tests retained (26 total in runner suite, 15 in attribution suite).

## 4. Commands run (offline only)

```bash
python3 -m py_compile tools/capture/s2_event_logger.py tools/capture/s2_pilot_runner.py tools/capture/s2_caller_attribution.py tools/capture/test_s2_attribution.py tools/capture/test_s2_pilot_runner.py
PYTHONPATH=tools/capture python3 tools/capture/test_s2_attribution.py
PYTHONPATH=tools/capture python3 tools/capture/test_s2_pilot_runner.py
```

## 5. Results

- `py_compile`: PASS (exit 0)
- `test_s2_attribution.py`: **15/15 PASS**
- `test_s2_pilot_runner.py`: **26/26 PASS**

## 6. Remaining risks

- Mock/offline only; no real DOSBox-X/MCP/Ghidra runtime validation.
- Real BP timing/rate/QUIT behavior may differ from mock.
- `expected_runtime_confirmed` remains meaningful only when real gates pass on real runtime evidence; none collected.
- Live read-only MCP adapter/poll loop is still not implemented (by design).
- `341C:048B` / `341C:0099` remain EXPECTED until first real hit+bytes/CS:IP/DS/load_seg gate.

## 7. Safety confirmation

- DOSBox-X not launched.
- MCP not connected.
- Ghidra not launched.
- No DOSBox-X memory/register reads or writes performed.
- `src/core/*`, original `SCORCH.EXE`, Ghidra project, DOSBox-X config unchanged.
- No game patch applied. No git add/commit/push/merge/rebase performed.
