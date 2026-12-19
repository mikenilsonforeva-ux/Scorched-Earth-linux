# S2 Experiment Plan — RNG consumption during gameplay (original DOS SCORCH.EXE)

Date: 2026-12-16
Status: **PREPARATION ONLY — S2 NOT EXECUTED.**
Scope: original `SCORCH.EXE` under DOSBox-X debugger MCP (read-only observation). No Linux-port behavior changes.

## 0. Goal and boundary

**Goal:** measure how the original DOS Scorched Earth consumes RNG during gameplay (after initialization), by correlating confirmed RNG call sites/state changes with controlled in-game scenarios.

**Boundary (strict):**
- S1 measured RNG *initialization* only. S2 targets *consumption* (calls after init). These are different phases.
- This document is a plan. No S2 measurements were run in this session.
- No memory/register writes to DOSBox-X guest. No seed/DOS-time changes. No config changes. No original EXE/Ghidra project changes. No Linux-port gameplay changes.

## 1. Inputs / evidence base

| Input | What it provides | Status |
|---|---|---|
| `tools/capture/rng_call_sites.txt` | Reconstructed static RNG symbols/addresses and known call-edge facts | CONFIRMED as static reconstruction (not runtime) |
| `docs/reverse-engineering/source-reports/INFRASTRUCTURE.md` | R250/LCG description, `FUN_3bf9_048b(n)=FUN_3bf9_0099()%n` | HIGH CONFIDENCE (report-level; treat addresses as static IDs) |
| `pseudocode/3bf9_0004_*.c`, `3bf9_0099_*.c`, `3bf9_048b_*.c`, `1000_1f90_*.c`, `1000_1fa5_*.c` (original project) | Static decompiled logic | CONFIRMED as static pseudocode artifacts (not runtime) |
| `agent/exports/calls.tsv` | Static call edges (`33a1:01de -> 3bf9:0004`, 106 rows to `3bf9:048b`) | CONFIRMED as static export |
| S1 completed evidence (`docs/reverse-engineering/evidence/capture-2026-12-16/S1-completed/`) | Runtime-confirmed init/post-init BP, DS, R250/LCG addresses, cold-start behavior | CONFIRMED (runtime, init-only) |
| Stage C runtime mapping (`docs/reverse-engineering/evidence/capture-2026-12-16/runtime-rng-mapping/*.json`) | Runtime map formula and address evidence | CONFIRMED (runtime) |
| `tools/capture/capture_harness.py` | Read-only MCP harness (PING/BREAK/RUN/EV/MEMREAD/BPLIST/BP/QUIT) | CONFIRMED (code present) |
| Linux-port code (`src/core/common.h` etc.) | Port RNG implementation context (not used for S2 measurement) | CONFIRMED code exists; equivalence NOT TESTED |

## 2. Confirmed runtime anchors (S1/Stage C) — CONFIRMED

These may be used as S2 anchors without re-deriving, but S2 must still log their verification at session start:

- EXE identity (S1): `/tmp/scorch/SCORCH.EXE` SHA-256 `05e4a11643ec7055b1c811531a73c5b4f5c67c463612f3e4910e557301c3179f`.
- Config (S1): `tests/reference/dosbox-x-t0.conf` SHA-256 `2db500a645cd085ea6df0a84cf1233fe32995a79b5eebafa95c9bae2fa950064` (unchanged).
- Load/runtime mapping formula: `runtime_seg = load_seg + (static_seg - 0x1000); runtime_off = static_off` (load seg observed `0x0823` in S1/Stage C).
- RNG init entry: static `3BF9:0004` -> runtime `341C:0004` (bytes matched; BP hit).
- Post-init return/caller-site context: static `33A1:01E3` -> runtime `2BC4:01E3` (BP hit).
- Runtime DS at init context: `575B`.
- RNG state addresses (runtime, DS-based): R250 state `575B:EA12` len 500 bytes (250 words), R250 index `575B:EC06` word, LCG low `575B:C2E6` word, LCG high `575B:C2E8` word.
- Read-only MCP only; QUIT is graceful shutdown special case (no framed response expected).

## 3. Confirmed RNG call sites / functions (static) — CONFIRMED STATIC / NOT RUNTIME-TRACED IN S2

| Symbol | Static addr | Role (static evidence) | Runtime status for S2 |
|---|---:|---|---|
| `FUN_3bf9_0004` | `3bf9:0004` | R250 init; seeds/fills state/index | CONFIRMED runtime entry in S1 (`341C:0004`) |
| `FUN_1000_1f90` | `1000:1f90` | LCG seed store (`c2e6/c2e8`) | NOT RUNTIME-TRACED |
| `FUN_1000_1fa5` | `1000:1fa5` | Borland LCG step; returns high&0x7fff | NOT RUNTIME-TRACED |
| `FUN_1000_1f14` | `1000:1f14` | 32-bit multiply helper used by LCG step | NOT RUNTIME-TRACED |
| `FUN_3bf9_0099` | `3bf9:0099` | R250 step (core generator advance) | NOT RUNTIME-TRACED |
| `FUN_3bf9_048b` | `3bf9:048b` | RNG bounded wrapper (`rand(n)` / `% n`); **104 call sites to it across 58 callers**; 106 total `calls.tsv` rows mentioning symbol (incl. 2 outgoing edges) | NOT RUNTIME-TRACED |
| `FUN_3bf9_0165` | `3bf9:0165` | Direct LCG consumer (`1000:1fa5`), no callers in calls.tsv | NOT RUNTIME-TRACED / reachability NOT TESTED |
| `FUN_5571_0067` | `5571:0067` | Direct LCG consumer (`1000:1fa5`), no callers in calls.tsv | NOT RUNTIME-TRACED / reachability NOT TESTED |

**Important:** call counts/roles beyond the cited static evidence are HYPOTHESIS until runtime-traced. See `RNG_FUNCTION_CATALOG.md` and `RNG_CALL_GRAPH.md` for the full static map.

## 4. Scenarios to investigate (S2)

Each scenario must be run as a fresh cold start unless a deviation is explicitly justified and recorded. Record whether scenario reached intended state.

| ID | Scenario | Purpose | Status |
|---|---|---|---|
| S2-A | Baseline: reach main menu / idle (no shot fired) | Measure RNG consumption during startup/menu idle (if any) vs init-only | NOT TESTED |
| S2-B | Start game setup and begin a match (minimal inputs) | Observe RNG calls during round/map/tank setup | NOT TESTED |
| S2-C | Fire a single basic shot (simplest weapon) and observe until projectile resolves | Attribute RNG consumption to shot/flight/explosion window | NOT TESTED |
| S2-D | Projectile flight window only (breakpoint windowing around active projectile) | Separate flight-step RNG from impact/explosion RNG | NOT TESTED |
| S2-E | Explosion/damage resolution window | Observe RNG use in damage/debris/terrain effects (if any) | NOT TESTED |
| S2-F | AI turn (CPU fires) | Observe AI decision RNG consumption | NOT TESTED |
| S2-G | Random events / wind/other round events (if observed) | Detect non-shot RNG consumers | NOT TESTED |

Notes:
- "Simplest weapon" must be identified from evidence before execution (HYPOTHESIS: baby missile/small missile is simplest; confirm in-game/manual/code).
- Scenarios C-G depend on UI navigation feasibility under MCP+debugger; if input automation is unreliable, mark BLOCKED with evidence.

## 5. What to observe (registers / memory / code points)

### 5.1 Registers (per breakpoint/event) — CONFIRMED fields to capture
- `CS, IP, DS, ES, SS, SP, BP, SI, DI, AX, BX, CX, DX, FLAGS` (as available via EV).
- Record which breakpoint/event produced the snapshot.

### 5.2 Memory regions (read-only) — CONFIRMED addresses
- `575B:EA12` len 500 (R250 state) — before/after selected events.
- `575B:EC06` len 2 (R250 index).
- `575B:C2E6` len 2 (LCG low).
- `575B:C2E8` len 2 (LCG high).
- Optional small stack window at `SS:SP` (read-only) for caller/return context evidence when hit occurs (size to be decided; default 16 bytes). HYPOTHESIS: useful for confirming wrapper call path.

### 5.3 Code breakpoints to place (proposed)
| BP | Static | Runtime (expected by map) | Purpose | Classification |
|---|---:|---:|---|---|
| BP_INIT | `3BF9:0004` | `341C:0004` | Re-verify session/load seg (session start) | CONFIRMED anchor |
| BP_POST_INIT | `33A1:01E3` | `2BC4:01E3` | Re-verify post-init anchor | CONFIRMED anchor |
| BP_R250_STEP | `3BF9:0099` | `341C:0099` (expected) | Count/observe R250 state advances | HYPOTHESIS (runtime addr derived, not hit) |
| BP_RNG_WRAPPER | `3BF9:048b` | `341C:048b` (expected) | Count RNG requests (n/mod consumer) | HYPOTHESIS (runtime addr derived, not hit) |
| BP_LCG_SEED | `1000:1f90` | `0823:1F90` (expected) | Detect unexpected reseeding | HYPOTHESIS |
| BP_LCG_STEP | `1000:1fa5` | `0823:1FA5` (expected) | Detect LCG stepping (init/reseed paths) | HYPOTHESIS |

**Rule:** a derived runtime address is NOT confirmed until a real breakpoint hit with bytes/register context matches expected function prologue/context.

## 6. How to distinguish RNG calls from other calls

1. **Breakpoint identity:** only count hits where `CS:IP` equals the expected runtime BP address and captured bytes at entry match the known static bytes relocated by the same formula. CONFIRMED method pattern from S1.
2. **Caller context (best effort):** on hit, capture regs and a small stack window (read-only) to record return address; map return address to static segment if possible. HYPOTHESIS until validated per hit.
3. **State-change corroboration:** for `3bf9_0099`/wrapper hits, read R250 index/state before/after stepping window (using controlled RUN/step strategy) and verify index/state changed as expected. A hit with no plausible state advance is inconclusive.
4. **Do not infer from DS changes alone.** DS may remain `575B`; use CS:IP + bytes.
5. **Avoid over-broad tracing:** do not set breakpoints on unrelated hot functions; use RNG-specific BPs first.

## 7. Repeatability / control strategy

- Fresh DOSBox-X process per run (cold start). Record PID/log paths.
- Same EXE/config SHA-256 as S1; verify before run.
- Record DOS date/time read-only at defined checkpoints (pre/post init; scenario start/end) for correlation only.
- Minimize input nondeterminism: scripted/recorded key sequence with fixed timing; log every injected input event with timestamp.
- For each scenario, define a maximum instruction/run window and a hard timeout; on timeout mark FAIL/BLOCKED, not guessed.
- Capture full command/event logs (`jsonl`) and per-hit snapshots.
- Do not claim determinism unless two runs with identical recorded inputs produce identical RNG-hit sequences and state deltas (NOT TESTED).

## 8. Evidence required per conclusion

A conclusion is acceptable only with:

- Exact artifact paths and SHA-256 manifest.
- EXE/config SHA-256 and DOSBox-X binary path/version.
- Per-run startup gate evidence (init/post-init BP hit + bytes + DS + return).
- For every claimed RNG hit: BP name, hit count/index, `CS:IP`, DS/SS:SP, relevant registers, bytes at CS:IP, timestamp/sequence number.
- For every claimed state change: before/after hashes and relevant word values for R250 index/LCG; R250 state hash and (if diff) bounded diff summary.
- Raw logs: command log, breakpoint/event log, PTY/MCP logs.
- Explicit negative results (e.g., "no BP_RNG_WRAPPER hit in window") recorded as evidence, not silence.

## 9. PASS / FAIL / BLOCKED criteria

### PASS (per scenario)
- Session gates pass (init/post-init anchors confirmed, DS=`575B`, expected bytes).
- Intended scenario state reached (evidence: screenshot/log/known memory cue/BP context).
- RNG-relevant BPs (at least wrapper or step) either hit with complete evidence, or conclusively not hit within a defined window (with window evidence).
- All artifacts saved, hashed, and internally consistent.

### FAIL
- Any gate mismatch (wrong BP address/bytes/DS/return) and not recovered.
- Missing logs/snapshots for claimed hits.
- Memory/register write attempted (forbidden) or unauthorized config/EXE change.
- Uncontrolled run with no attributable evidence.

### BLOCKED
- Cannot reliably drive UI to scenario under debugger/MCP.
- Breakpoint causes execution instability preventing observation (must be documented).
- Required symbol/runtime mapping cannot be confirmed.

## 10. Risks and limitations

- **Runtime mapping assumption:** derived BP addresses for `3bf9_0099/048b/1f90/1fa5` are HYPOTHESIS until first hit+bytes match.
- **Input automation risk:** DOSBox-X MCP in this harness is debugger-oriented; scripted gameplay inputs may be timing-sensitive. May require manual input markers (BLOCKED risk).
- **Breakpoint overhead / timing:** many BP hits (RNG wrapper likely frequent) can perturb timing and make UI interaction hard. Need sampling/windowing strategy.
- **Attribution ambiguity:** wrapper hits prove RNG consumption but not semantic cause without caller/context correlation.
- **No causal claim from time:** S1 showed time differed; S2 must not claim time/seed causes behavior without controlled proof.
- **Original-vs-port gap:** S2 observes original DOS binary only; results do not automatically validate Linux port.

## 11. Deliverables for S2 execution (when approved)

- `docs/reverse-engineering/evidence/capture-YYYY-MM-DD/S2-*/` with raw logs, snapshots, manifests.
- `S2_report.md` / `S2_report.json` summarizing per-scenario hit counts, sequences, and state deltas.
- Updated `MECHANICS_STATUS.md` / `REFERENCE_TEST_GAPS.md` with CONFIRMED/HYPOTHESIS/NOT TESTED labels.
- No changes to original EXE, Ghidra project, DOSBox-X config, or Linux gameplay logic.

## 12. Classification summary

**CONFIRMED:** S1 runtime anchors/addresses/gates; static RNG symbols/addresses from pseudocode/call-site notes; read-only harness command set; S2 not executed.
**HYPOTHESIS:** derived runtime addresses for non-init RNG functions; easiest weapon/scenario controllability; usefulness of stack return capture for attribution.
**NOT TESTED:** all S2 scenarios; runtime hit counts for `3bf9_0099/048b/1f90/1fa5`; gameplay RNG determinism; AI/weapon/event-specific RNG consumption.
