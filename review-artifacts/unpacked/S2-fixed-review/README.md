# S2 P0 preparation — code-review fixes (offline, mock only)

**Status: P0 is NOT declared ready to run.** Nothing here was executed against DOSBox-X, Ghidra or MCP.
All 66 tests are offline/mock tests. Whether to attempt a pilot in a real DOSBox-X is a separate decision for the owner.

Base: the uploaded `S2-code-review_tar.gz` (SHA-256 `7c99093089fa080082af524f2e858005c8dbfd5eddc81b397dba4a52bf6d90b7`).
Not committed, not pushed; the GitHub repository, `src/core/*`, the EXE and all earlier evidence were not touched.

## Contents

| Path | What |
|---|---|
| `S2-fixes.patch` | unified diff (`patch -p1`) against the original archive; 5 files |
| `files/` | the 5 changed files in full (same tree layout) |
| `TEST_OUTPUT.txt` | full, unedited output of both test suites |
| `BASELINE_SHA256SUMS` | hashes of the original files the patch is based on |
| `SHA256SUMS` | hashes of everything in this package |

Changed: `tools/capture/s2_pilot_runner.py`, `s2_caller_attribution.py`, `test_s2_pilot_runner.py`, `test_s2_attribution.py`, `docs/reverse-engineering/S2_RUNTIME_READINESS_AUDIT.md`.
Unchanged: `s2_event_logger.py`, `s2_callsite_return_map.json/.md`, `capture_harness.py`.

## Apply and run

```bash
tar -xzf S2-code-review_tar.gz && cd <extracted-root>
patch -p1 < S2-fixes.patch
PYTHONPATH=tools/capture python3 tools/capture/test_s2_attribution.py     # 18/18
PYTHONPATH=tools/capture python3 tools/capture/test_s2_pilot_runner.py    # 48/48
```
I verified that the patch applies to a fresh extraction of the original archive, reproduces the fixed tree byte for byte, and that both suites pass there. Python 3.12, standard library only.

## Results (see TEST_OUTPUT.txt)
- `test_s2_attribution.py`: **18/18** (12 original unchanged + 6 new)
- `test_s2_pilot_runner.py`: **48/48** (16 original, 2 of them modified, see below; 32 new)
- Run against the ORIGINAL code, the new attribution tests fail 5 of 6 (the 6th only checks the shipped map) and the new runner test file cannot even import (it needs `MCPError`, the allowlist helpers etc.), so the new tests do detect the old behaviour.

## Review finding → fix

| Finding | Fix | Where | Tests |
|---|---|---|---|
| S1 mock-only was a flag | `PilotConfig.__post_init__` validates; runner accepts only `MockMCPClient`; config re-validated before every client call; `require_*` flags must be True | runner | `test_s1_*`, `test_config_validation_at_construction`, `test_no_real_dosbox_connection` |
| S2 write guard | `check_exec_command` full-line allowlist, shared by mock and runner; `check_memread_args` bounds; all runner client access via guarded wrappers; blocked attempts recorded in `MockMCPClient.blocked`, not in `calls` | runner | `test_allowlist_*`, `test_mock_client_blocks_*`, `test_runner_exec_wrapper_*`, `test_memread_bounds_guard`, `test_session_never_sends_forbidden_commands` |
| S3 EXPECTED vs confirmed | confirmation = all four gates, independent of config; `confirmation_scope=this_hit_this_run_only`; every boolean gate result exported in `gate`; fake `return_match=True` for `post_init_return` removed | runner | `test_s3_*` |
| S4 gate order | gates first; after a failed gate no stack/RNG reads, no attribution (`not_applicable`); `load_seg` mismatch now logs an event; a logging error cannot mask the `GateFailure` | runner | `test_gate_failure_logs_event_without_attribution_or_guest_reads`, `test_init_return_mismatch_fails` |
| M1 limits | one wall-clock window per runner; event limit enforced by the runner as `GateFailure` (the dead `>` check is gone); `stopped_reason`/`errors` set on every limit; `seq` assigned only after the event validates | runner | `test_total_hit_and_event_limits`, `test_m1_*`, `test_session_time_limit_quits` |
| M2 MCP errors | mock raises queued exceptions; client errors and malformed replies become `MCPError` with `stopped_reason=mcp_error` | runner | `test_mcp_error` (now checks the type), `test_session_mcp_error_still_quits`, `test_session_malformed_responses_are_mcp_errors` |
| M3 shutdown/coverage | `run_mock_script` and new `run_polling_session` quit (mock) in `finally`; SHA gate failures are `GateFailure`; `ok=False` for `BP` is an error; previously untested paths now tested | runner | `test_m3_*`, `test_session_*`, `test_exe_sha256_gate` |
| M7 attribution | "exact" needs `decode_status=CONFIRMED`, accepted `return_status`, `target_matches_callee is True`, no `ambiguous_return` flag, and (via `load()`) `callee_entry==3bf9:048b`; strict HHHH:HHHH parsing; records without `return_static` raise | attribution | new tests in `test_s2_attribution.py` |

## Compatibility with the original files (NOT fully backward compatible)
- `PilotConfig(...)` with `mock_mode=False`, `allow_real_connection=True` or any `require_*=False` now raises at construction.
- `S2PilotRunner` raises `SafetyViolation` for any client that is not a `MockMCPClient` (a future real adapter will need a deliberate, reviewed change here).
- `MockMCPClient`: queued exception objects are raised, not returned; `exec` accepts only allowlisted commands (it used to accept almost anything); `READ_ONLY_EXEC` / `WRITE_LIKE_PATTERNS` constants were removed; `_forbid_write_exec` returns the normalised command.
- `run_mock_script` now also performs the mock quit and returns extra keys (`quit`, `live_runtime_executed`); `process_mock_hit` raises `PilotError` (was `KeyError`) for an unknown `bp_id`; `observe_hit` rejects a BP that is not armed in the current mode.
- Event JSON: `gate` now carries all boolean gate results (`load_seg_match`, `return_match` as well); new key `confirmation_scope`; `post_init_return` events have no `return_match`. Consumers of the old JSONL need no change (keys were only added/removed in that one case).
- `CallerAttributionMap(map_data, expected_callee=None)`: new optional argument; `load()` enforces `3bf9:048b` by default; stricter "exact"; records without a valid `return_static` raise `ValueError`. The shipped 104-record map still loads and every record stays usable.
- Two original runner tests were changed: `test_mcp_error` (asserts `MCPError` and `stopped_reason`); `test_no_real_dosbox_connection` (in the review archive it had been rewritten to call `cfg.validate()` by hand; it now requires construction itself to raise, as before that rewrite). All other original tests are unchanged and pass.

## Not fixed / still open (not hidden)
- **M6**: at `0099` the return address always points into the wrapper, so the wrapper-caller map gives `unknown`; `r250_step` mode cannot name the real caller.
- **M8** (`s2_event_logger.py` unchanged): append mode on existing files at logger level (the runner refuses a non-empty events file itself), `unknown`/`ambiguous` events may carry `caller_function`, empty/partial `gate` validates.
- Limit stops are recorded in `state`/the returned report, **not** as JSONL error events.
- Minor review items unchanged: EV dict strings parsed as decimal, `bool` accepted as register value, CLI defaults point to `/home/pva/...`, `post_init_return` still reads 4 bytes at `SS:SP` and stores them as `stack_return` although they have no meaning there, `verify_load_seg` is kept but no longer used by `observe_hit`.
- The mock `run_polling_session` is a model of the Stage C BREAK/EV/MEMREAD/RUN pattern, not evidence of how DOSBox-X behaves (timing, hit rate, BP semantics).
- The capture_harness command guard was not re-reviewed or changed.

## Unverified (no EXE / no runtime available)
Relocated expected bytes of the four breakpoints, `MZ_SS=0x5EBA`, EXE SHA-256 `05e4…`, DS at wrapper/step entry. `341C:048B` and `341C:0099` remain **EXPECTED**, not runtime-confirmed. Only `341C:0004` and `2BC4:01E3` have S1 evidence, and it must be re-gated on every run.
