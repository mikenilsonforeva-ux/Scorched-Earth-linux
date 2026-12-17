# S2 P0 Fourth Review Fix Report (offline/mock only)

Date: 2026-12-17
Branch: `review/s2-fixed-review`
Base: after commit `552faf7`

Scope: fix QUIT transport-exception handling in offline/mock S2 pilot runner. No DOSBox-X, no MCP, no Ghidra, no SCORCH.EXE run, no game memory read/write.

## Changed files (exact)

- `tools/capture/s2_pilot_runner.py`
- `tools/capture/test_s2_pilot_runner.py`
- `docs/reverse-engineering/S2_P0_FOURTH_REVIEW_FIX_REPORT.md`

## Defect fixed

`graceful_quit_mock()` previously called `self.client.quit()` outside exception handling. A transport/call exception escaped without QUIT classification/state recording.

### Fix (`tools/capture/s2_pilot_runner.py`)

- Wrapped `self.client.quit()` in `try/except Exception`.
- On QUIT transport/call exception:
  - records clear QUIT-prefixed error: `QUIT transport/call failed (quit_failed): ...`
  - sets `stopped_reason="quit_failed"` only if no primary reason was already set (does not overwrite e.g. `bp_arm_failure` / `error`)
  - raises `PilotError` with exception chaining (`from e`)
- Existing QUIT response validation (`ok`/`exit_code` required, explicit failure/non-zero exit_code rejected) unchanged.
- QUIT validation failures also no longer overwrite an existing primary `stopped_reason`; they still record QUIT error and raise.
- `run_mock_script()` finally block still attempts QUIT and does not mask primary script errors:
  - primary exception is preserved and re-raised
  - QUIT failure is added to `state.errors`
  - no successful status on QUIT failure (`status="error"`, raises)
  - avoids pointless duplicate generic `quit_failed:...` line when detailed `QUIT ...` error already recorded.

## Tests added (`tools/capture/test_s2_pilot_runner.py`)

- `test_quit_transport_exception_after_successful_script`
  - QUIT throws after successful main script
  - run fails (no success status), `stopped_reason="quit_failed"`, QUIT error recorded
- `test_quit_transport_exception_after_bp_arm_failure_preserves_primary_reason`
  - BP arm fails first, QUIT also throws
  - primary `stopped_reason` remains `bp_arm_failure`
  - QUIT error also recorded; no memreads/events; no duplicate QUIT transport error entry
- `test_quit_transport_exception_does_not_mask_primary_script_error`
  - primary script error (missing mock memread response) preserved/raised
  - QUIT transport exception also recorded
  - `stopped_reason` remains primary `error` (not overwritten by quit)

Existing tests preserved (including all prior QUIT/BP arm/load_seg/limit/logger safety tests).

## Commands run

```bash
python3 -m py_compile tools/capture/s2_pilot_runner.py tools/capture/test_s2_pilot_runner.py
PYTHONPATH=tools/capture python3 tools/capture/test_s2_attribution.py
PYTHONPATH=tools/capture python3 tools/capture/test_s2_pilot_runner.py
```

## Results

- `python3 -m py_compile tools/capture/s2_pilot_runner.py tools/capture/test_s2_pilot_runner.py`: **PASS** (exit 0)
- `PYTHONPATH=tools/capture python3 tools/capture/test_s2_attribution.py`: **15/15 PASS**
- `PYTHONPATH=tools/capture python3 tools/capture/test_s2_pilot_runner.py`: **35/35 PASS**

## Safety / scope confirmation

- Offline/mock only. No DOSBox-X/MCP/Ghidra/SCORCH.EXE launched.
- No game memory/register reads or writes.
- No changes to `src/core/*`, original EXE, Ghidra project, or DOSBox-X config.
- No commit/push. No `git add -A`.
