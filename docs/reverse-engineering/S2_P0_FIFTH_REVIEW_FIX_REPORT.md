# S2 P0 Fifth Review Fix Report (offline/mock only)

Date: 2026-12-17
Branch: `review/s2-fixed-review`

Scope: fix weak QUIT-test assertion and re-verify M8 logger constraints. Offline/mock only.

## Files actually changed by agent (this task)

- `tools/capture/test_s2_pilot_runner.py` — removed weak `or True` assertion; replaced with exact-once check for the same `transport lost` QUIT error in `runner.state.errors`.
- `docs/reverse-engineering/S2_P0_FIFTH_REVIEW_FIX_REPORT.md` — this report.

Files inspected but **not changed** (no concrete defect found): `tools/capture/s2_event_logger.py`, `tools/capture/test_s2_attribution.py`.

No other files were changed by this agent for this task. Pre-existing unrelated working-tree changes were not touched.

## 1) QUIT test fix

In `test_quit_transport_exception_after_successful_script` (`tools/capture/test_s2_pilot_runner.py`):

- Removed: `assert not any(err == "quit_failed:QUIT transport/call failed (quit_failed): transport lost" for err in runner.state.errors) or True`
- Replaced with:
  - `transport_errs = [err for err in runner.state.errors if "transport lost" in err]`
  - `assert len(transport_errs) == 1`
  - `assert transport_errs[0] == "QUIT transport/call failed (quit_failed): transport lost"`

This verifies the same `transport lost` QUIT error is present in `runner.state.errors` exactly once (no swallowed assertion, no duplicate).

No other tests were weakened or removed.

## 2) M8 re-verification (code + existing tests)

Re-checked `tools/capture/s2_event_logger.py` and existing `tools/capture/test_s2_attribution.py` tests. No logger rewrite was needed because the required constraints are already present.

Confirmed constraints:

- **Reopening existing file forbidden:** `S2EventLogger.__post_init__()` refuses existing non-empty file and by default refuses any existing file (`refusing to append to existing event file`). Covered by `test_logger_rejects_existing_file_and_runid_seq_mismatch`.
- **Mismatched `run_id` forbidden:** `log_event()` rejects when `event.run_id != logger.run_id` before write. Covered by `test_logger_rejects_existing_file_and_runid_seq_mismatch`.
- **Repeated/wrong `seq` forbidden:** `next_seq()`/`log_event()` enforce `seq == logger.seq` and `seq == events_written+1`; reused/wrong seq rejected before write; limit path does not create ghost seq. Covered by `test_logger_rejects_existing_file_and_runid_seq_mismatch` and `test_jsonl_and_event_limit`.
- **`unknown`/`ambiguous` cannot contain confirmed caller identity:** `_validate_caller()` rejects `caller_function`, `matched_callsite_static`, `caller_entry` for `unknown`/`ambiguous`; `exact` requires matched callsite+caller_function. Covered by `test_validation_rejects_bad_event` and caller attribution tests (`test_no_caller_assigned_on_unknown_or_ambiguous`, etc.).
- **Invalid event not written:** `validate_event()` runs before append; on validation failure seq is rolled back and `events_written` not incremented. Covered by validation/logger tests.
- **Partial write rolls back; rollback failure => fail-closed:** `log_event()` records original file size, writes after validation, on exception rolls back seq and truncates to original size; if truncate/rollback fails sets `_failed_closed=True`, closes logger, raises fail-closed error and blocks further writes. Covered by `test_logger_partial_write_rollback_restores_file` and `test_logger_failed_rollback_fails_closed`.

This is a re-verified M8 code/test state only. **It does not mean runtime S2 was conducted.**

## 3) Commands run and exact results

Commands run (offline only):

```bash
python3 -m py_compile tools/capture/s2_pilot_runner.py tools/capture/test_s2_pilot_runner.py tools/capture/s2_event_logger.py
PYTHONPATH=tools/capture python3 tools/capture/test_s2_attribution.py
PYTHONPATH=tools/capture python3 tools/capture/test_s2_pilot_runner.py
git diff --check
git status --short
git diff --stat
```

Results:

- `python3 -m py_compile ...`: **PASS** (exit code 0, no output)
- `PYTHONPATH=tools/capture python3 tools/capture/test_s2_attribution.py`: **15/15 PASS**
- `PYTHONPATH=tools/capture python3 tools/capture/test_s2_pilot_runner.py`: **35/35 PASS**
- `git diff --check`: **PASS** (no output)
- `git status --short`: see below
- `git diff --stat`: see below (includes pre-existing unrelated tracked modifications in working tree; not changed by this task)

## 4) Safety confirmation

- No DOSBox-X, MCP, Ghidra, or SCORCH.EXE launched.
- No game memory/register read or write.
- No changes to `src/core/*`, original EXE, Ghidra project, or DOSBox-X config.
- No commit/push. No `git add -A`.
