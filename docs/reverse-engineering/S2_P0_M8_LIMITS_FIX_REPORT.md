# S2 P0 M8 / limits fix report (offline/mock only)

Date: 2026-12-17  
Branch: `review/s2-fixed-review`  
Scope: offline/mock S2 P0 prep tooling only. **No DOSBox-X, no MCP, no Ghidra, no live memory/register reads/writes.**

## 1. Files changed

- `tools/capture/s2_event_logger.py`
- `tools/capture/s2_pilot_runner.py`
- `tools/capture/test_s2_attribution.py`
- `tools/capture/test_s2_pilot_runner.py`
- `docs/reverse-engineering/S2_P0_M8_LIMITS_FIX_REPORT.md` (this report)

Not changed: `tools/capture/capture_harness.py`, `tools/capture/s2_caller_attribution.py`, `tools/capture/s2_callsite_return_map.json/.md`, `src/core/*`, original `SCORCH.EXE`, Ghidra project, DOSBox-X config. No commit/push/merge/rebase/add.

## 2. M8 (event logger) fixes

Implemented in `s2_event_logger.py`:

1. **No silent append to existing file.** `S2EventLogger.__post_init__` refuses to use an existing non-empty file (and by default refuses any existing file) with `RuntimeError("refusing to append...")`. It creates/truncates only after validation for a new file.
2. **run_id/seq consistency enforced.** `log_event()` rejects mismatched `run_id`, mismatched `seq`, and `seq != events_written+1` before any write.
3. **Structure validated before write.** `validate_event()` is called before writing; gate/caller/expected_runtime_confirmed checks happen before file append.
4. **Exact caller identity requires exact match.** `caller.match_status == "exact"` requires `matched_callsite_static` and `caller_function`. `ambiguous`/`unknown` reject `caller_function` / `matched_callsite_static` / `caller_entry` (no single confirmed caller claim). Diagnostic `matches` list may remain.
5. **Required gates enforced.** `gate` must contain `csip_match`, `bytes_match`, `ds_match`, `load_seg_match` and all must be bool.
6. **`expected_runtime_confirmed` cannot lie.** Validation rejects `expected_runtime_confirmed=true` unless all required gates pass (and also checks `gate_detail` when present).
7. **No false success on write/validation failure.** `next_seq()` reserves seq; on validation/write failure logger rolls `seq` back to `events_written` so no ghost/gap sequence is left behind. `events_written` increments only after successful flush.
8. **Close/limit behavior preserved.** Closed logger rejects writes; max_events enforced.

## 3. Limit boundary fixes (runner)

Implemented in `s2_pilot_runner.py`:

- Added preflight limit check before mutating counters / reading stack/RNG / emitting events: `_check_limits(..., next_per_bp, next_total, next_event)`.
- Boundary semantics: `N` means N allowed, `N+1` rejected. Checks use `>` (`next_total > max_total_hits`, etc.), so max=1 allows first and rejects second.
- `max_events`, `max_total_hits`, `max_hits_per_bp`, `max_wall_seconds` are all checked preflight.
- Runner keeps logger/runner event cap aligned (`next_event > self.logger.max_events` also rejected).
- Counters (`total_hits`, `hits_per_bp`) are committed only after preflight passes; rejected hits do not consume counters.
- `run_mock_script()` preflights per hit, catches errors to set `stopped_reason/errors`, and performs mock QUIT in `finally`. No post-error events are accepted by sequence because the failing event is not written.
- Gate failure path does **not** read stack/RNG or attribute caller after failed gate; it logs a gate-failure event with `expected_runtime_confirmed=false` and no stack/RNG payload.

## 4. Safety audit fixes (kept strict)

- **EXEC allowlist strict**: only `BP <seg>:<off>` and exact `EV`/`BPLIST` allowed; rejects separators/chaining, write/modify commands (`SR/SM/WR/SET/POKE/FILL/REG/A/E/R/M/D/MW/FM` etc.), unknown commands. Mock client applies same allowlist before recording/sending.
- **MEMREAD validation before client**: checks u16 seg/off, len 1..256, no segment-boundary crossing; runner validates before `client.memread()`.
- **Config revalidated before client calls**: `observe_hit()`, `arm_breakpoints()`, `read_stack_return()`, `read_rng_state_metadata()`, `graceful_quit_mock()` call `config.validate()`.
- **Runner accepts only `MockMCPClient`** (isinstance check).
- **No gate can be disabled**: config rejects any `require_*_match != True`; gate evaluation always requires all four mandatory gates.
- **No stack/RNG/caller read after gate fail**.
- **`expected_runtime_confirmed` not manually trusted**: runner computes it from gate result and re-validates event; logger validates on log.
- **Standalone logger cannot be bypassed** by malformed events (validation rejects missing gates / false confirmation / caller identity on ambiguous-unknown).

## 5. Tests added/updated

Updated:
- `test_s2_attribution.py`: updated sample event to include `load_seg_match`; adjusted limit test to expect rejection at `next_seq()`/no ghost seq; added logger existing-file/run_id/seq-mismatch test; expanded validation test for ambiguous/unknown caller identity, missing gate, false `expected_runtime_confirmed`.

Added/updated in `test_s2_pilot_runner.py`:
- `test_hit_limit_exceeded`: boundary checks for per-BP (1 allows 1, rejects 2nd) and total-hits (2 allows 2, rejects 3rd), no counter/event advance on reject.
- `test_time_limit_exceeded`: boundary `<= limit` allowed, `> limit` rejected.
- `test_event_limit_blocks_next_event`: N=1 allows 1 event, blocks 2nd before memread/logging.
- `test_mock_quit_on_error_and_no_post_error_events`: mock QUIT in `finally` on error; no post-error event written.
- `test_exec_allowlist_blocks_write_and_bad_commands`: direct allowlist checks + client-path blocking.
- `test_memread_validation_before_client`: rejects bad seg/off/len/cross-boundary and ensures runner-initiated bad read does not hit client.
- `test_gate_failure_prevents_stack_rng_caller_reads`: no memread calls and no stack/rng in event on gate fail.
- `test_runner_revalidates_config_before_client_calls`: mutated gate/unsafe config rejected before client calls.
- `test_logger_rejects_bad_events_and_write_failure_rolls_back_seq`: invalid event/write failure rolls back seq and leaves no bytes.
- Existing tests adjusted for stricter safe behavior (e.g. no-write allowlist expectations, safety checks).

## 6. Test commands and results

Commands run (offline only):

```bash
python3 -m py_compile tools/capture/s2_event_logger.py tools/capture/s2_pilot_runner.py tools/capture/s2_caller_attribution.py tools/capture/test_s2_attribution.py tools/capture/test_s2_pilot_runner.py
PYTHONPATH=tools/capture python3 tools/capture/test_s2_attribution.py
PYTHONPATH=tools/capture python3 tools/capture/test_s2_pilot_runner.py
```

Results:

- `py_compile`: PASS (exit 0, no output)
- `test_s2_attribution.py`: **13/13 PASS**
- `test_s2_pilot_runner.py`: **23/23 PASS**

Pytest was not available in this environment (`/usr/bin/python3: No module named pytest`), so the existing offline test entrypoints were executed directly.

## 7. Mock-only limitations

- No live DOSBox-X/MCP validation; no real EV/BP/MEMREAD traffic.
- `MockMCPClient` is a scripted in-process mock; it does not prove real debugger timing/polling/QUIT behavior.
- Runner remains intentionally mock-only (`MockMCPClient` type required, real connection forbidden).
- `expected_runtime_confirmed` is only meaningful when real gates pass on real runtime data; no such runtime evidence was produced.
- S2 P0 is **not** declared ready to run.

## 8. Remaining problems / follow-ups

- Live read-only MCP adapter/poll loop is still not implemented/exercised (by design).
- Real runtime confirmation for `341C:048B` / `341C:0099` remains pending (first real hit + bytes/CS:IP/DS/load_seg gate).
- BP frequency/rate-limit behavior is unknown on real runs.
- Real artifact manifest/QUIT integration path for S2 runner remains untested on DOSBox-X.
- The runner/test scripts are standalone (not pytest-discovered) in this environment.

## 9. Safety confirmations

- DOSBox-X was **not** launched.
- MCP was **not** connected.
- Ghidra was **not** launched.
- No DOSBox-X memory/register reads or writes were performed.
- `src/core/*` was **not** changed.
- Original `SCORCH.EXE` was **not** changed.
- Ghidra project was **not** changed.
- DOSBox-X config was **not** changed.
- No game patch applied; no commit/push/merge/rebase/add performed.
