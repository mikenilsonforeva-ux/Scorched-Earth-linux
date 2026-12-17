# S2 Runtime Readiness Audit (P0 pilot preparation) — NO RUNTIME EXECUTED

Date: 2026-12-16  
Branch: `integration/agents-dec-2026` (audit context)  
Scope: **offline preparation only**. No DOSBox-X started, no runtime measurements, no breakpoints set in a live process, no guest memory/register writes, no seed/DOS time changes.

## 0. Constraint compliance

- Did **not** run S2, DOSBox-X, or any new runtime measurement.
- Did **not** change `tools/capture/capture_harness.py`, `src/core/*`, original `SCORCH.EXE`, Ghidra project, or DOSBox-X config.
- Did **not** commit/push and did **not** modify unrelated pre-existing local changes.
- New files only (this task): `tools/capture/s2_callsite_return_map.json`, `tools/capture/s2_callsite_return_map.md`, `tools/capture/s2_event_logger.py`, `tools/capture/s2_caller_attribution.py`, `tools/capture/test_s2_attribution.py`, this document.

## 1. Inputs reviewed

- `docs/reverse-engineering/RNG_FUNCTION_CATALOG.md`
- `docs/reverse-engineering/RNG_CALL_GRAPH.md`
- `docs/reverse-engineering/S2_EXPERIMENT_PLAN.md`
- `docs/reverse-engineering/MECHANICS_STATUS.md`
- `tools/capture/rng_call_sites.txt`
- Stage C/S1 evidence: `docs/reverse-engineering/evidence/capture-2026-12-16/S1-completed/*` (s1_report/run results/snapshots/comparison), `docs/reverse-engineering/evidence/capture-2026-12-16/runtime-rng-mapping/*` (map_check_result/rng_memory_map)
- Static exports: `/home/pva/ReverseEngineeringLab/projects/ScorchedEarth/agent/exports/calls.tsv`, `functions.tsv`
- Original EXE bytes (read-only): `/home/pva/ReverseEngineeringLab/projects/ScorchedEarth/original/extracted/Scorched Earth/SCORCH.EXE` (SHA256 `05e4a11643ec7055b1c811531a73c5b4f5c67c463612f3e4910e557301c3179f`, matches S1 evidence)

## 2. P0 readiness (static/expected)

| P0 point | Static | Expected runtime (load_seg=0x0823, EXPECTED only) | Runtime confirmed? | Static evidence | Remaining for runtime confirmation |
|---|---|---|---:|---|---|
| RNG init | `3bf9:0004` | `341C:0004` | YES (S1/Stage C) | S1 gates + relocated bytes match | Reconfirm on target run (CS:IP/bytes/DS/stack return/load_seg). |
| Post-init anchor | `33a1:01e3` (return) | `2BC4:01E3` | YES (S1) | S1 post gate + return address | Reconfirm on target run. |
| RNG wrapper | `3bf9:048b` | `341C:048B` | NO | static decode/calls.tsv; relocated bytes prepared (`558bec...` 32B) | First live BP hit + EV regs + MEMREAD bytes@CS:IP + DS/load_seg gate. |
| RNG step | `3bf9:0099` | `341C:0099` | NO | static decode/calls.tsv; relocated bytes prepared (`558bec...` 32B) | Same as wrapper. |

Formula (CONFIRMED by S1): `runtime_seg = load_seg + (static_seg - 0x1000); runtime_off = static_off`; `load_seg = SS_runtime - MZ_SS_header` (S1: `0x0823`).

## 3. Caller attribution map (prepared)

Artifacts: `tools/capture/s2_callsite_return_map.json` / `.md`.

Method (offline, no guessing):
- Source rows: `calls.tsv` where `callee_entry == 3bf9:048b` (104 rows).
- For each callsite, bytes decoded from original EXE at file offset `load_start + (static_seg-0x1000)*16 + off`.
- Supported decoder cases: `E8 rel16` (near), `9A ptr16:16` (far direct), `FF /2` (near indirect), `FF /3` (far indirect). Unsupported/undecodable => `UNKNOWN`.
- Return static = `callsite_off + instr_len` (same segment). Expected runtime return = same formula with assumed `load_seg=0x0823`.
- For `9A`, raw target segment in EXE is pre-relocation (`2bf9` for static `3bf9`) and has MZ relocation entry; treated as match to static callee `3bf9:048b` only when raw target+reloc evidence matches.

Results:
- Total call-sites: **104** (all accounted for; 58 unique callers).
- Decode confirmed: **104**. Decode unknown: **0**.
- Call types: **FAR_PTR16_16 (9A) = 104**. Near/direct-indirect/thunk: **0** in this callee set.
- Target matches callee: **104 true / 0 false / 0 null**.
- Ambiguous returns (same expected return): **0**.
- Exact attributable by static return key (given correct load_seg): **104**.

Important limits (not masked):
- Runtime addresses are **EXPECTED**, not runtime-confirmed for 048b/0099.
- Attribution is exact only when runtime return exactly matches a mapped return and `load_seg` is correct for the same run.
- Indirect/thunk cases are not present in this 104-row set; code handles them but would mark non-confirmed/ambiguous cases as `unknown/ambiguous` (no nearest-address guessing).

## 4. Event logger / attribution module (prepared, not wired to live DOSBox-X)

- `tools/capture/s2_caller_attribution.py`: pure functions for seg/off normalization, static<->runtime conversion, map load, exact/ambiguous/unknown return matching; preserves raw return; no heuristic nearest-match.
- `tools/capture/s2_event_logger.py`: offline JSONL event schema/validator/logger with required fields (`run_id`, `seq`, `bp_id`, expected static/runtime, hit regs, gate, caller, optional stack_return/rng_state), seq consistency, event limit, and basic u16/range validation.
- No integration into live capture/DOSBox-X; no existing harness semantics changed.

## 5. S2 P0 pilot runner (offline/mock only; prepared)

Artifact: `tools/capture/s2_pilot_runner.py`. **No live DOSBox-X/MCP connection performed.** No import/use of sockets or `capture_harness.MCPServer`; `connect_live_forbidden()` raises; `PilotConfig` rejects `mock_mode=False` / `allow_real_connection=True` **at construction**, the runner accepts only a `MockMCPClient` instance, and the config is re-validated before every client call (code review S1, see §10).

Architecture (future-capable, currently mock-gated):
- Input/config: EXE path + expected SHA256, expected `load_seg`/MZ SS, mode, hit/time/event limits, output JSONL path.
- Client interface (`MCPClientProtocol`): read-only methods `ping/break_/run/ev/memread/exec/quit` (injected). Only `MockMCPClient` is provided in this task.
- BP plan (separate modes, never all-at-once by default): `anchors` (`rng_init 341C:0004`, `post_init_return 2BC4:01E3`), `wrapper` (expected `341C:048B`), `r250_step` (expected `341C:0099`).
- Per-hit flow (`observe_hit` / mock script): compute/verify `load_seg` (`SS - MZ_SS`) -> gate CS:IP + bytes + DS + load_seg -> read stack return (SS:SP 4B, mock/memread response) -> read RNG metadata (R250 index/LCG low/high via MEMREAD; 2B each) -> caller attribution (wrapper/step modes) -> emit JSONL event via `S2EventLogger` -> stop on any mandatory gate/limit error.
- All four gates (CS:IP, relocated bytes, DS, load_seg) are always mandatory and cannot be disabled by configuration. `expected_runtime_confirmed=true` on an event means only: *this hit, in this run, passed all four gates* (`confirmation_scope=this_hit_this_run_only`). EXPECTED runtime addresses (`341C:048B`, `341C:0099`) remain **not runtime-confirmed** until a real hit passes them.
- On gate mismatch (including a `load_seg` mismatch): the gates are evaluated first; no stack/RNG reads and no caller attribution happen after a failed gate; an error event is logged with every gate result (`expected_runtime_confirmed=false`, `caller.match_status=not_applicable`) and `GateFailure` is raised (stop). No auto-fix/retry with alternate address.
- Limits: `max_events`, `max_total_hits`, `max_hits_per_bp`, `max_wall_seconds` (one wall-clock window per runner, not reset per hit). A limit stop sets `state.stopped_reason` and `state.errors` and raises `GateFailure`; it does **not** write a JSONL error event (open, see §10).
- Shutdown: `run_mock_script` and `run_polling_session` always issue the **mock** QUIT in `finally` (a failing quit is reported, never masks the original error). Real QUIT protocol remains defined by the existing harness and is not executed here.

Safety guards implemented:
- EXE SHA-256 mandatory check (`05e4...` default).
- load_seg gate (`SS - MZ_SS`, expected `0x0823`).
- CS:IP gate, instruction-bytes gate, DS gate.
- Init stack-return gate (`2BC4:01E3`) for anchor.
- Event/time/hit limits.
- No write commands: every command goes through `check_exec_command`, a strict allowlist of full-line patterns (`BP SSSS:OOOO`, `BPLIST`, `EV <register names>`, `MEMREAD SSSS:OOOO <len 1..256>`, `RUN`, `QUIT`); anything else (unknown, lower-case write verbs, chained `;`/newline, `EV X=..`) raises `SafetyViolation`. The mock client uses the same guard and records blocked attempts separately. `MEMREAD` arguments are bounded like `capture_harness` (16-bit, 1..256 bytes, no 64 KiB wrap, below `A0000h`). There is no register/memory write API.
- Real connection disabled (`connect_live_forbidden`, mock-only config, mock-only client type, config re-validated per client call).
- Existing evidence is never appended to: the runner refuses a non-empty events file.

## 6. Tests (offline)

Commands run (offline only):

```bash
PYTHONPATH=tools/capture python3 tools/capture/test_s2_attribution.py
PYTHONPATH=tools/capture python3 tools/capture/test_s2_pilot_runner.py
```

Results (after the code-review fixes, §10): **18/18 PASS** (`test_s2_attribution.py`) + **48/48 PASS** (`test_s2_pilot_runner.py`) = **66/66 PASS**. All offline/mock; nothing was run against DOSBox-X.

New runner mock coverage (`test_s2_pilot_runner.py`):
- successful init gate
- successful wrapper gate
- successful caller exact match
- unknown caller
- ambiguous caller
- wrong CS:IP
- byte mismatch
- wrong DS
- wrong load_seg
- hit limit exceeded
- time limit exceeded
- MCP/read error propagation
- graceful shutdown protocol in mock mode
- no write commands / BP-only arming
- no real DOSBox-X/MCP connection (config/constructor/guard/source checks)
- mode separation (anchors/wrapper/r250_step)
- review-fix coverage: strict command allowlist, MEMREAD bounds, config/client-type guards, gates not disable-able, confirmation scope, per-hit gate export, wall-clock window, seq gaps, `run_mock_script` quit/re-raise, SHA gate, failed BP arming, polling session (success, unexpected stop, MCP errors, malformed replies, gate failure, quit failure, time limit)

## 7. Remaining blockers for limited P0 pilot

1. **Runtime confirmation missing** for `341C:048B` and `341C:0099` (and P1 LCG points): expected only until first live BP hit + bytes/regs gate.
2. **Live MCP adapter not implemented/exercised** (by design). `run_polling_session` is only a mock-driven model of the BREAK/EV/MEMREAD/RUN loop (Stage C pattern); it has never talked to DOSBox-X, and its real timing/behaviour is unknown.
3. **BP-hit volume/perf risk**: wrapper/step may be very frequent; polling BREAK/EV/RUN may miss/overload without limits and batching strategy. Real hit rate unknown.
4. **Caller attribution depends on proven `load_seg` per run** (must be re-gated by init anchor/bytes every run).
5. **Phase attribution risk**: gameplay scenarios can mix; needs operator markers / scenario protocol.
6. **No live QUIT/artifact-manifest integration test** for S2 runner path (only mock shutdown record).

## 8. What is needed for the first real P0 pilot (separate decision)

- A reviewed read-only MCP adapter around existing `capture_harness` primitives (no harness semantic change) with explicit command whitelist and no write commands.
- A controlled BP poll loop with strict limits (time/hits/per-bp), safe pause/resume policy, and stop-on-gate-failure.
- Real run gating sequence: EXE SHA256 -> connect to already-running DOSBox-X MCP (separate approval) -> confirm anchors (`341C:0004`, `2BC4:01E3`) -> only then wrapper/step probe in isolated mode.
- Artifact capture: JSONL events, raw command log, manifest SHA256, report; graceful QUIT handling per known DOSBox-X behavior.
- Explicit operator scenario markers and stop conditions.

This runner preparation does **not** authorize S2 execution.

## 9. Verdict

- **Preparation status:** runner + map + attribution + logger + offline tests are prepared.
- **Runtime status:** NOT validated on live DOSBox-X/original game in this task. No MCP connection was made.
- **Go/No-Go:** **NO-GO for S2 now**. A limited P0 pilot may only be considered as a **separate explicit decision** after code review of the live adapter/poll loop and acceptance of hit-volume/stop conditions; `048b/0099` remain EXPECTED until first real hit+bytes gate passes.

## 10. Independent code review follow-up (fixes applied offline; nothing run against DOSBox-X)

Review findings S1-S4, M1-M3, M7 were addressed in `s2_pilot_runner.py`, `s2_caller_attribution.py` and both test files. Status per finding:

| ID | Status | Note |
|---|---|---|
| S1 | fixed | config validated at construction and before each client call; only `MockMCPClient` accepted; gates cannot be disabled |
| S2 | fixed (runner + mock) | strict allowlist, MEMREAD bounds, blocked attempts recorded separately. The `capture_harness` guard itself was not touched or re-reviewed |
| S3 | fixed | confirmation independent of config, scope field, all gate results exported, fake `return_match` for `post_init_return` removed. Logger `validate_event` still accepts an empty/partial `gate` (see open items) |
| S4 | fixed | gates first; no reads/attribution after failure; `load_seg` mismatch now logs an event |
| M1 | partly fixed | window not reset per hit, `max_events` enforced by the runner as `GateFailure`, no `seq` gap. Limit stops are **not** logged as JSONL events |
| M2 | fixed | mock raises queued exceptions; client errors become `MCPError`; `stopped_reason=mcp_error` |
| M3 | fixed | quit in `finally` for `run_mock_script` and `run_polling_session`; SHA gate errors are `GateFailure`; `ok=False` on `BP` is an error. Quit is a mock call only |
| M7 | fixed | "exact" needs `decode_status=CONFIRMED`, an accepted `return_status`, `target_matches_callee is True`, no `ambiguous_return` flag, and (via `load()`) `callee_entry == 3bf9:048b`; records without a valid `return_static` now raise at load time |

Open / not addressed (not hidden):
- **Outside the requested scope:** M4 (failed `BP` arming ignored) and M5 (unknown/inactive `bp_id`) were fixed incidentally and are tested. **M6 is unchanged:** the return address at `0099` always points into the wrapper, so the wrapper-caller map yields `unknown` and `r250_step` mode cannot name the real caller. **M8 is unchanged** (`s2_event_logger.py`: append mode on existing files at logger level, `unknown`/`ambiguous` may carry `caller_function`, empty/partial `gate` accepted); the runner only adds its own refusal to write into a non-empty events file. The minor review items are unchanged except where listed below.
- `_parse_ev_response` still parses dict string values as decimal and `_u16_regs` still accepts `bool`; CLI defaults still point to `/home/pva/...`.
- `post_init_return` still reads 4 bytes at `SS:SP` and records them as `stack_return`, which has no meaning at that address.
- Unverifiable here: relocated expected bytes, `MZ_SS=0x5EBA`, SHA-256 of the EXE (no EXE available), DS at wrapper/step entry. `341C:048B` and `341C:0099` remain EXPECTED.
- Limit stops are not JSONL events (see M1).

This follow-up does **not** make a P0 pilot ready to run. Whether to attempt one in a real DOSBox-X remains a separate decision.

