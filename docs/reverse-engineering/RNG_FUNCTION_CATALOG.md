# RNG Function Catalog (original DOS SCORCH.EXE) — static analysis

Date: 2026-12-16
Status: **STATIC ANALYSIS ONLY. No S2 runtime measurements executed.**
Scope: original `SCORCH.EXE` decompilation/call-export evidence. No Linux-port code used as proof.

## Evidence sources

| Source | Role | Status |
|---|---|---|
| `/home/pva/ReverseEngineeringLab/projects/ScorchedEarth/pseudocode/3bf9_0004_FUN_3bf9_0004.c` (+ 0099/048b/1f90/1fa5/1f14/0165, 5571_0067) | Decompiled function bodies | CONFIRMED static artifact |
| `/home/pva/ReverseEngineeringLab/projects/ScorchedEarth/agent/exports/calls.tsv` | Call edges (caller/site/callee/ref type) | CONFIRMED static export |
| `/home/pva/ReverseEngineeringLab/projects/ScorchedEarth/agent/exports/functions.tsv` | Function sizes/names/entries | CONFIRMED static export |
| `tools/capture/rng_call_sites.txt` | Prior reconstructed notes (cross-check) | CONFIRMED static note (reconstruction) |
| `docs/reverse-engineering/source-reports/INFRASTRUCTURE.md`, `AI.md`, `WEAPONS.md`, `PHYSICS_PROJECTILES.md` | Subsystem mapping hints | HIGH CONFIDENCE / HYPOTHESIS unless backed by code |
| `docs/reverse-engineering/evidence/capture-2026-12-16/S1-completed/*`, `runtime-rng-mapping/*` | Runtime anchors (init only) | CONFIRMED runtime (init-only) |

## Call-site count reconciliation (important)

`calls.tsv` rows mentioning `3bf9:048b` = **106** total:
- **104** rows: caller -> `3bf9:048b` (`callee_entry == 3bf9:048b`), all `UNCONDITIONAL_CALL`.
- **2** rows: `3bf9:048b` -> callee (`1000:a2ce` stack/guard, `3bf9:0099` R250 step).

So there are **104 static call sites to** `FUN_3bf9_048b` (the RNG wrapper), across **58 unique caller functions**. The "106 call rows" figure in prior notes counts both directions; this is not 106 separate gameplay RNG events and not 106 callers.

## RNG function catalog

### FUN_3bf9_0004 (R250 initialization)

- **Address:** `3bf9:0004` (static). **Runtime (S1 CONFIRMED):** `341C:0004` (load-seg mapped), bytes matched, BP hit.
- **Purpose (CONFIRMED by decompile):** Initializes R250 state/index and primes taps using Borland LCG values.
- **Args:** 1 param (`param_1`, passed as seed/value; decompile type `undefined2`). Caller `33a1:001d` passes result of `FUN_1000_2150(0,0)` (per `rng_call_sites.txt` pseudocode note) — **HYPOTHESIS** for seed source semantics (not re-proven here).
- **Returns:** void.
- **Globals/memory written:** `DAT_5f38_ec06` (index) set to 0; `DAT_5f38_ea12[0..0xF9]` (250 words / 500 bytes) filled then bit-mixed; via calls writes LCG state (`DAT_5f38_c2e6/c2e8`).
- **Globals/memory read:** `DAT_5f38_519a` (stack guard threshold).
- **Callers (calls.tsv, CONFIRMED):** `33a1:001d FUN_33a1_001d` at site `33a1:01de` -> `3bf9:0004` (UNCONDITIONAL_CALL).
- **Callees (calls.tsv, CONFIRMED):** `1000:a2ce` (guard) at `3bf9:0010`; `1000:1f90` at `3bf9:0018`; `1000:1fa5` at `3bf9:0028`; `1000:1fa5` at `3bf9:0040`.
- **Conditions (CONFIRMED by decompile):** guard check against `DAT_5f38_519a`; loops fixed-count (0..0xF9, 0..0xF9, 0..0x10).
- **RNG-sequence effect:** Resets R250 index to 0 and fully overwrites R250 table; reseeds LCG via `1f90`. Therefore determines subsequent R250/LCG-derived sequence. **CONFIRMED**.

### FUN_3bf9_0099 (R250 step)

- **Address:** `3bf9:0099` (static). Runtime expected `341C:0099` by S1 mapping — **NOT RUNTIME-CONFIRMED**.
- **Purpose (CONFIRMED by decompile):** One R250 step: XOR two table words (current and i-147 or i+103 wrap), store result, advance index, return value.
- **Args:** none.
- **Returns:** `uint` (16-bit word) — XOR result.
- **Globals/memory read:** `DAT_5f38_519a`, `DAT_5f38_ec06`, `DAT_5f38_ea12[]`.
- **Globals/memory written:** `DAT_5f38_ea12[DAT_5f38_ec06]`, `DAT_5f38_ec06`.
- **Callers (calls.tsv, CONFIRMED):** only `3bf9:048b FUN_3bf9_048b` at site `3bf9:04a6`.
- **Callees (calls.tsv, CONFIRMED):** `1000:a2ce` guard at `3bf9:00a2`.
- **Conditions:** guard check; index wrap (`<0x93` add 0x67 else subtract 0x93; increment/wrap at 0xF9).
- **RNG-sequence effect:** Advances R250 state by one step per call; consumes one table slot update and moves index. **CONFIRMED**.

### FUN_3bf9_048b (R250 bounded wrapper)

- **Address:** `3bf9:048b` (static). Runtime expected `341C:048b` by S1 mapping — **NOT RUNTIME-CONFIRMED**.
- **Purpose (CONFIRMED by decompile):** Returns `0` if `param_1 == 0`, else `FUN_3bf9_0099() % param_1`.
- **Args:** 1 param (`param_1`, uint bound).
- **Returns:** `uint` in `[0, param_1-1]` or `0` when bound is 0.
- **Globals/memory read/written indirectly:** via `FUN_3bf9_0099` (R250 state/index) and guard.
- **Callers (calls.tsv, CONFIRMED):** **104 call sites** across **58 unique caller functions** (see `RNG_CALL_GRAPH.md`).
- **Callees (calls.tsv, CONFIRMED):** `1000:a2ce` guard at `3bf9:0498`; `3bf9:0099` at `3bf9:04a6`.
- **Conditions:** guard check; zero-bound short-circuit.
- **RNG-sequence effect:** Each non-zero-bound call advances R250 by exactly one step (via 0099). Zero bound does not call 0099 (no R250 advance). **CONFIRMED by code structure**.

### FUN_1000_1f90 (LCG seed store)

- **Address:** `1000:1f90` (static). Runtime expected `0823:1F90` by S1 mapping — **NOT RUNTIME-CONFIRMED**.
- **Purpose (CONFIRMED by decompile):** Stores seed into Borland LCG state (`high=0, low=param_1`).
- **Args:** 1 param (`param_1`, seed low word).
- **Returns:** void.
- **Globals/memory written:** `DAT_5f38_c2e8 = 0`, `DAT_5f38_c2e6 = param_1`.
- **Globals/memory read:** none shown.
- **Callers (calls.tsv, CONFIRMED):** only `3bf9:0004` at `3bf9:0018`.
- **Callees:** none in calls.tsv.
- **Conditions:** none.
- **RNG-sequence effect:** Resets LCG state; affects subsequent `FUN_1000_1fa5` outputs. **CONFIRMED**.

### FUN_1000_1fa5 (Borland LCG step)

- **Address:** `1000:1fa5` (static). Runtime expected `0823:1FA5` by S1 mapping — **NOT RUNTIME-CONFIRMED**.
- **Purpose (CONFIRMED by decompile):** Advances Borland LCG state (`state = state * 0x15a4e35 + 1`, 32-bit) and returns upper bits masked `& 0x7fff`.
- **Args:** none.
- **Returns:** `uint` (`DAT_5f38_c2e8 & 0x7fff` after step).
- **Globals/memory read:** LCG state (`DAT_5f38_c2e6/c2e8`, implicitly via `FUN_1000_1f14` ABI/register convention as decompiled).
- **Globals/memory written:** `DAT_5f38_c2e6`, `DAT_5f38_c2e8`.
- **Callers (calls.tsv, CONFIRMED):** `3bf9:0004` (`3bf9:0028`, `3bf9:0040`), `3bf9:0165` (`3bf9:017b`), `5571:0067` (`5571:0085`) — 4 call sites total.
- **Callees (calls.tsv, CONFIRMED):** `1000:1f14` at `1000:1fb5` (LCG multiply helper; see decompile).
- **Conditions:** none shown.
- **RNG-sequence effect:** Advances LCG state on every call; return value depends on LCG state. **CONFIRMED**.

## Additional RNG-adjacent functions (observed, not in requested core-5 but relevant)

| Function | Evidence | Note | Status |
|---|---|---|---|
| `FUN_1000_1f14` (`1000:1f14`) | callee of `1000:1fa5`; pseudocode present | 32-bit multiply helper used by LCG step | CONFIRMED static |
| `FUN_3bf9_0165` (`3bf9:0165`) | pseudocode; calls `1000:1fa5` and `1000:a2ce`; **no callers found in calls.tsv** | Uses LCG value (`uVar3 & 0x100`) for a loop/IO-related behavior; gameplay reachability unknown | NOT TESTED / HYPOTHESIS (purpose) |
| `FUN_5571_0067` (`5571:0067`) | pseudocode; calls `1000:1fa5`; **no callers found in calls.tsv** | Uses `rand-like` LCG for timing/speaker-port toggling (`out 0x61`) | NOT TESTED / HYPOTHESIS (purpose) |
| `FUN_1000_a2ce` | guard called by 3bf9_0004/0099/048b/0165 | stack/guard, not RNG | CONFIRMED static |

## Conclusions (catalog)

- **CONFIRMED:** The core random path is R250 (`3bf9_0099`) wrapped by `3bf9_048b` and initialized by `3bf9_0004` using Borland LCG (`1000_1f90/1fa5/1f14`).
- **CONFIRMED:** There are two stateful RNG mechanisms in code: LCG state (`5f38:c2e6/c2e8`) and R250 state/index (`5f38:ea12`, `5f38:ec06`).
- **CONFIRMED:** `3bf9_048b` has 104 static call sites to it (58 unique callers); total rows mentioning it in calls.tsv are 106 including its 2 outgoing edges.
- **CONFIRMED:** LCG `1000_1fa5` is also called directly by `3bf9_0165` and `5571_0067` (not through `3bf9_048b`).
- **NOT TESTED:** Reachability of `3bf9_0165` and `5571_0067` in normal gameplay; runtime hit behavior for 0099/048b/1f90/1fa5.
- **NOT TESTED:** Whether any other RNG implementation exists outside these symbols.

## Priority runtime targets for future S2 (static plan only; NOT EXECUTED)

| Priority | Target (static -> expected runtime) | Why valuable | Evidence to capture on hit | Status |
|---:|---|---|---|---|
| P0 | `3bf9:0004` -> `341C:0004` (init) and `33a1:01de` return/post-init `2BC4:01E3` | Session anchors; prove same load/DS/mapping as S1 before attributing any consumption. | CS:IP, DS/SS:SP/BP, bytes at entry, regs, stack return, DOS date/time (read-only). | CONFIRMED anchors (S1); re-verify per S2 run. |
| P0 | `3bf9:048b` -> expected `341C:048B` | Single wrapper covers all 104 static R250 consumption call sites (58 callers). Gives total R250-request count/sequence. | Hit count/order, CS:IP, caller return (stack), AX/param n if recoverable, R250 index/state before/after window. | NOT RUNTIME-TRACED. |
| P0 | `3bf9:0099` -> expected `341C:0099` | Confirms actual R250 state advance (one step per hit) independent of wrapper semantics. | Hit count, R250 index delta (+1 mod 250), state word change, regs. | NOT RUNTIME-TRACED. |
| P1 | `1000:1fa5` -> expected `0823:1FA5` | Captures LCG advances including init and any direct consumers (`3bf9:0165`, `5571:0067`). Detects hidden LCG use outside wrapper. | Hit count, caller/return, LCG low/high before/after. | NOT RUNTIME-TRACED. |
| P1 | `1000:1f90` -> expected `0823:1F90` | Detects unexpected reseeding (should normally occur only during init path). | Hit count, caller, seed arg if recoverable, LCG state before/after. | NOT RUNTIME-TRACED. |
| P2 | Caller-attributed wrapper hits: `323a:04de` (wind/wall setup), `362c:0241` (Moron), `44b2:0163` (Spoiler), `4b6b:0007` (Tosser), `262c:013e` (Earth Disrupter), `2a4a:0b1f` (physics step) | Maps RNG consumption to gameplay subsystems/scenarios with highest confidence existing static evidence. | Break at caller site or capture wrapper return address; correlate with scenario phase; snapshot R250/LCG. | HYPOTHESIS/CONFIRMED static roles; runtime NOT TESTED. |
| P3 | `3bf9:0165`, `5571:0067` entries | Resolve whether direct-LCG functions are reachable in normal gameplay. | Any hit (yes/no), caller context, regs/state. | NOT TESTED (no callers in calls.tsv). |

**Justification summary:** P0 establishes trustworthy session + total R250 consumption. P1 separates LCG from R250. P2 attributes consumption to specific gameplay-relevant callers. P3 resolves orphan direct-LCG consumers.
