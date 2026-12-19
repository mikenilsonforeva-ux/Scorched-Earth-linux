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

Artifact: `tools/capture/s2_pilot_runner.py` (new). **No live DOSBox-X/MCP connection performed.** No import/use of sockets or `capture_harness.MCPServer`; `connect_live_forbidden()` raises; config rejects `mock_mode=False` / `allow_real_connection=True`.

Architecture (future-capable, currently mock-gated):
- Input/config: EXE path + expected SHA256, expected `load_seg`/MZ SS, mode, hit/time/event limits, output JSONL path.
- Client interface (`MCPClientProtocol`): read-only methods `ping/break_/run/ev/memread/exec/quit` (injected). Only `MockMCPClient` is provided in this task.
- BP plan (separate modes, never all-at-once by default): `anchors` (`rng_init 341C:0004`, `post_init_return 2BC4:01E3`), `wrapper` (expected `341C:048B`), `r250_step` (expected `341C:0099`).
- Per-hit flow (`observe_hit` / mock script): compute/verify `load_seg` (`SS - MZ_SS`) -> gate CS:IP + bytes + DS + load_seg -> read stack return (SS:SP 4B, mock/memread response) -> read RNG metadata (R250 index/LCG low/high via MEMREAD; 2B each) -> caller attribution (wrapper/step modes) -> emit JSONL event via `S2EventLogger` -> stop on any mandatory gate/limit error.
- Gates are mandatory before accepting a hit as confirmed. EXPECTED runtime addresses (`341C:048B`, `341C:0099`) remain **not runtime-confirmed** until a real hit passes bytes+CS:IP+DS+load_seg.
- On gate mismatch: emits error event (`expected_runtime_confirmed=false`, gate detail) and raises `GateFailure` (stop). No auto-fix/retry with alternate address.
- Limits: `max_events`, `max_total_hits`, `max_hits_per_bp`, `max_wall_seconds`.
- Shutdown: `graceful_quit_mock()` records mock quit response only; real QUIT protocol remains defined by existing harness but is not executed here.

Safety guards implemented:
- EXE SHA-256 mandatory check (`05e4...` default).
- load_seg gate (`SS - MZ_SS`, expected `0x0823`).
- CS:IP gate, instruction-bytes gate, DS gate.
- Init stack-return gate (`2BC4:01E3`) for anchor.
- Event/time/hit limits.
- No write commands: exec guard blocks write-like patterns; BP arming limited to `BP` command shape; no register/memory write API.
- Real connection disabled (`connect_live_forbidden`, mock-only config).

## 6. Tests (offline)

Commands run (offline only):

```bash
PYTHONPATH=tools/capture python3 tools/capture/test_s2_attribution.py
PYTHONPATH=tools/capture python3 tools/capture/test_s2_pilot_runner.py
```

Results: **12/12 PASS** (`test_s2_attribution.py`) + **16/16 PASS** (`test_s2_pilot_runner.py`) = **28/28 PASS**.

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

## 7. Remaining blockers for limited P0 pilot

1. **Runtime confirmation missing** for `341C:048B` and `341C:0099` (and P1 LCG points): expected only until first live BP hit + bytes/regs gate.
2. **Live MCP adapter/poll loop not implemented/exercised** (by design in this task). Runner has mock-only client; no real EV/MEMREAD/BP/RUN control loop against DOSBox-X.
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
