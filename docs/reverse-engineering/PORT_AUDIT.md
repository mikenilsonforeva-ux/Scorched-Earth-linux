# PORT_AUDIT.md — Scorched Earth 1.5 original vs. Native Linux port

Date: 2026-12-14
Repository: `ScorchedEarth-linux`
Branch / HEAD: `integration/agents-dec-2026` / `4c0fb42`
Purpose: evidence ledger for the current Linux port. This audit does **not** change source code, physics, weapons, RNG, tests or configuration, and does not commit or push anything.

---

## 0. How to read this audit

Evidence tags used below:

| Tag | Meaning |
|---|---|
| **[O]** | **Original DOS executable evidence.** Facts attributed to static analysis of `SCORCH.EXE` as recorded in `docs/reverse-engineering/source-reports/` and the exported tables. This audit did not re-run Ghidra or execute `SCORCH.EXE`. |
| **[F]** | **FPU decompilation evidence.** Facts from the separate `SCORCH_fpu.exe` project, mainly `.research-private/agent-20261209-063957/exports_fpu/decomp/` and the FPU TSV exports. Ghidra decompilation is an interpretation, not original source code. |
| **[L]** | **Current Linux implementation.** Facts directly read from the working tree, including uncommitted modifications. |
| **[H]** | **Unverified hypothesis / approximation.** Plausible conversion or interpretation without a DOS reference measurement. |

Confidence vocabulary follows `CLAUDE_TASK_SPEC.md`: `CONFIRMED`, `HIGH CONFIDENCE`, `HYPOTHESIS`, `UNKNOWN`.

Addresses are `segment:offset` identifiers from the research material; `FUN_*`, `DAT_*` and `DGROUP:*` names are Ghidra labels, not original symbol names.

---

## 1. Original analysis vs. FPU analysis — do not merge mechanically

**[O] / [F] `docs/reverse-engineering/source-reports/summary-original.txt` and `summary-fpu.txt`:**

| Property | Original `SCORCH.EXE` | FPU variant `SCORCH_fpu.exe` |
|---|---:|---:|
| Language | `x86:LE:16:Real Mode` | `x86:LE:16:Real Mode` |
| Image base file offset | `6a00` | `6a00` |
| Functions | 1218 | 1178 |
| Blocks | 2 | 2 |
| Symbols | 3502 | 3687 |
| References | 39435 | 41918 |
| Calls | 4822 | 4941 |
| Strings (>=6) | 839 | 839 |
| Interrupts | 1192 | 85 |

These are **different analysis results**. Agreement between them is corroboration; disagreement is recorded, not resolved by choosing one. `docs/reverse-engineering/README.md` explicitly warns that names `FUN_...` are Ghidra identifiers and that the two summaries must not be mechanically combined.

Some thematic reports synthesize both sources. For example `PHYSICS_PROJECTILES.md` says it was recovered from the relocation-corrected load image **and** the decompiled FPU project. In the mapping table below, original-report claims and FPU decompilation claims are therefore listed separately.

---

## 2. Test state — current discrepancy is real and unresolved

### 2.1 Recorded numbers

- **[H / older documentation]** `docs/reverse-engineering/MECHANICS_STATUS.md` (line 19) and `docs/reverse-engineering/IMPLEMENTATION_ROADMAP.md` (line 15) state **509 checks, 0 failures**. `PROJECT_AUDIT.md` (line 93) correctly describes that number as a documented runtime claim, not something that file verified.
- **[L / measured today]** `ctest --test-dir build --output-on-failure` on 2026-12-14 produced:

  ```text
  563 checks, 19 failures

  0% tests passed, 1 tests failed out of 1
  The following tests FAILED:
        1 - core (Failed)
  ```

  The existing `build/core_test` binary was used; no rebuild, test edit or source edit was performed for this audit.

### 2.2 Observed failure distribution

| Area | `tests/core_test.cpp` lines | Failures |
|---|---|---:|
| Ballistics expectations | 81, 84, 87, 90 | 4 |
| Weapon effect expectations | 138 (6), 139 (3), 140 (2), 147, 149 | 13 |
| Shield damage expectation | 179 | 1 |
| AI strength ordering | 251 | 1 |
| **Total** | | **19** |

Examples of observed output: `range 615.792419` versus the test's analytic comment expecting roughly 544 px (line 81); multiple explosive weapons reported `dTerrain 0` and `damage 0.0`; `nuke damage: none=0.0 shield=0.0 heavy=0.0`; AI wins were Moron 0, Shooter 6, Tosser 0, Spoiler 4, Cyborg 0 out of 10.

**[H] Hypothesis only:** the failures are consistent with test expectations written against the older port constants and the new working-tree physics conversion (for example, test line 80 assumes speed 330 px/s and gravity 200 px/s², while current code uses `SPEED_PER_POWER = 1.2` and scaled gravity). This has **not** been established by a deliberate reference comparison, so this audit does not propose changing either side.

---

## 3. Subsystem mapping

| Subsystem | Original evidence | FPU decompilation evidence | Current Linux implementation | Status | Missing / risks / questions |
|---|---|---|---|---|---|
| **RNG / seeding** | **[O]** `INFRASTRUCTURE.md`: R250 recurrence at `3bf9:0099`, wrapper `3bf9:048b(n) = rand % n`, seeding `3bf9:0004`; Borland LCG `1000:1f90`, `1000:1fa5`, multiplier `0x015A4E35`; seed from `time(NULL)` at `1000:2150`. Report says recurrence and seeding read directly from machine instructions. | **[F]** `3bf9_0004_FUN_3bf9_0004.c` lines 15-35: 250 words, second 250-value pass, `i*11+3` tap priming, index 0. `3bf9_0099_*` / `3bf9_048b_*` are present in the same export set. | **[L]** `src/core/common.h:19-58`: `N=250`, `LAG=103`, `reseed()`, `step()`, `range()`, `uni()`. `Game` owns `Rng rng` (`src/core/game.h:150`) and tests construct games with fixed seeds. | **CONFIRMED** structural match to the documented algorithm. **UNKNOWN** bit-exact equivalence at every call site. | No fixed-seed output vectors from DOS exist here. Original seeds from time; port uses explicit/fixed seeds. Need reference vectors and call-site counts before claiming compatibility. |
| **Projectile state model** | **[O]** `PHYSICS_PROJECTILES.md`: player records at `DGROUP:0xd568`, stride `0xca`; projectile array at `DGROUP:0xceb8`, stride `0x6c`, max about 100; double `vx/vy`, coordinate accumulators, guidance/target/callback fields. | **[F]** `2a4a_0b1f_FUN_2a4a_0b1f.c` lines 30-83 reads the `0x6c`-stride records and writes accumulators at `+0x14/+0x1c`, velocity at `+0x4/+0xc`. | **[L]** `src/core/game.h:92-114` `Proj` uses floats, no separate coordinate accumulators; `Game::spawnProj()` at `src/core/physics.cpp:210-249`. | **HIGH CONFIDENCE** that equivalent roles exist; **UNKNOWN** numeric/format equivalence. | No direct port of double accumulators or per-shot callbacks. Precision and wall-collision edge cases remain unverified. |
| **Ballistics: acceleration, integration order, constants** | **[O]** `PHYSICS_PROJECTILES.md`, `FUN_2a4a_01c4` and `FUN_2a4a_0b1f`: speed² clamp `1e6` then scale by `1000`; `px += vx*dt`, `py -= vy*dt` with `dt=0.02`; then per-frame multiplier, gravity (`0xce9c`, baseline 10.0), wind (`0xcea4 = wind/40`). Time factor `local_a` can divide gravity and scale wind/time-step. | **[F]** `2a4a_01c4_FUN_2a4a_01c4.c` lines 31-45 derives `ce9c`, `cea4`, `ceac`; FPU `data_defined.tsv` has `1cf2=50.0`, `1cf6=40.0`, `1cfa=0.02`, `512a=0.2`, `5178=1.0`. `2a4a_0b1f_*` lines 46-83 show clamp, accumulator update, multiplier, gravity and wind. | **[L]** `src/core/game.h:27-40`: `WORLD_SCALE=2`, `ORIGINAL_FPS=30`, `SPEED_PER_POWER=1.2`, `GRAVITY_PER_SETTING=1800`, `WIND_PER_UNIT=0.9`, `DT=1/120`; `src/core/game.cpp:106-107,260,860-861`; `src/core/physics.cpp:5-16` moves position, applies viscosity, then wind/gravity; `timeScale=1.0` at `game.h:171`. | **HIGH CONFIDENCE** operation order; **HYPOTHESIS** unit conversion; **CONFIRMED GAP** no speed clamp comparable to `1e6/1000` was found in `ballStep()` or elsewhere in `src/core`. | `30 Hz`, `2x` world scale and the wind divisor conversion are not DOS-measured values. Need reference trajectories (no-wind, wind, viscosity) before changing or certifying constants. |
| **Air viscosity** | **[O]** Not described in the six thematic source reports. | **[F]** `22a5_0005_FUN_22a5_0005.c:241`: `DAT_5f38_5178 = 1.0 - DAT_5f38_5180/10000.0`; `2a4a_0b1f_*` lines 73-82 apply that multiplier before gravity/wind. | **[L]** `src/core/physics.cpp:10-14` uses `1 - (viscosity/10000) * (ORIGINAL_FPS * dt)` at the 120 Hz port step. | **HIGH CONFIDENCE** per-original-frame rule; **HYPOTHESIS** port conversion. | Linearising a per-frame multiplicative factor to `120 Hz` is an approximation; exact composition would differ. No DOS viscosity trajectory measurements. |
| **Explosion falloff** | **[O]** `DAMAGE_SHIELDS.md`, `FUN_4d1e_015a(x,y,R,flag)`: for each active player, if `d < R`, `dmg = round((R-d)*100/R)`, then `FUN_4912_04b2`. Ground zero is 100 HP; rim is 0. | **[F]** `4d1e_015a_FUN_4d1e_015a.c:91-123` loops players, computes distance, tests `d < param_3`, evaluates `((R-d)*DAT_5f38_683c)/R`, rounds via `FUN_1000_14df`, calls `FUN_4912_04b2`. `data_defined.tsv` has `683c = 0x42c80000` = 100.0. | **[L]** `src/core/physics.cpp:180-192`: `if (d >= r) continue; dmg = std::round((r-d)*100/r)*dmgMul;`. This replaced the older, different formula noted in `MECHANICS_STATUS.md`. | **CONFIRMED** formula shape in port. **UNKNOWN** radius/unit fidelity and `dmgMul` semantics. | Gameplay warheads pass `dmgMul=1`, but wreck/ambient explosions pass other values (`game.cpp:184`, `physics.cpp:167`); no original equivalent of that multiplier is established. Need dmg-vs-distance measurements. |
| **Shields** | **[O]** `DAMAGE_SHIELDS.md`, `FUN_4191_0034(player,dmg)`: shield HP at `+0x96`; if damage is smaller, shield absorbs all; otherwise remainder passes and shield is zeroed. | **[F]** `4191_0034_FUN_4191_0034.c:18-58` subtracts from `+0x96`, computes remainder, zeroes `+0x96` on destruction and returns the remainder. | **[L]** `src/core/physics.cpp:136-157` absorbs into `shieldEnergy`, zeroes `shieldType` on depletion, passes remainder to HP. | **HIGH CONFIDENCE** structural match. | Port has `ownShotIgnoresShield`, `flame` and scoring side effects not mapped to the original branch conditions. Need case-by-case comparison. |
| **Batteries / death save** | **[O]** `DAMAGE_SHIELDS.md`, `FUN_3a16_0fe8`: when the batteries option is on, battery items can restore +10 HP before death. | **[F]** `3a16_0fe8_FUN_3a16_0fe8.c:72-86`: loop consumes one Battery and adds 10 to low-order HP while the option flag is 1. | **[L]** `src/core/game.cpp:207-211` implements a player-invoked `useBattery()` (+10 HP, one battery). `src/core/physics.cpp:136-157` (`damageTank()`) contains no automatic battery death-save loop. AI uses batteries before firing at `game.cpp:395-396`. | **CONFIRMED GAP** for the automatic original path in the inspected damage function. | Need to determine whether the port's explicit-use model is intended or should gain an original-compatible mode; do not change without reference measurements. |
| **Weapon/equipment catalogue** | **[O]** `WEAPONS.md`: 48 records at `DGROUP:0x11f6`, stride `0x34`; cost, bundle, arms level, power and handler pointers. Explicit binary-vs-manual differences: Smoke Tracer arms 0 in binary vs 1 in manual; Liquid Dirt bundle 5 and Dirt Charge 10 in binary (manual swaps them). | **[F]** Handler decompilations exist for the listed families, e.g. `4d1e_0021_*`, `3382_0006_*`, `35d5_0239_*`, `36e6_01a0_*`, `3fbd_0003_*`, `3f76_*`, `251b_000a_*`, `3770_0009_*`, `3319_0004_*`. `4d1e_0021_*` line 26 calls `FUN_4d1e_015a`. | **[L]** `src/core/weapons.cpp:5-70`: 48 `ItemDef`s and `shieldStrength()`. Comment says `p1/p2` are the port's own tuning. Smoke Tracer arms is 1; Liquid Dirt bundle is 10; Dirt Charge bundle is 5. | **CONFIRMED** catalogue and binary/manual differences. **HYPOTHESIS** behavioural fidelity. | `shieldStrength()` values (40/100/150/300/400) are explicitly approximations in code. Several original `power` fields were mapped into different port `radius`/`p1`/`p2` conventions; no per-weapon reference measurements. |
| **Fire sequence / guidance** | **[O]** `FIRE_CONTROL.md`, `FUN_38b5_1102` and `FUN_38b5_0fe1`: consume ammo, optional Contact Trigger, consume guidance, mirror angle by facing, `vx = power*cos(angle)`, `vy = power*sin(angle)`, spawn via `FUN_2a4a_0763`. Bal Guidance solves power at fire time and is **not** in-flight steering. | **[F]** `38b5_1102_FUN_38b5_1102.c:18-65` shows ammo/guidance consumption, angle mirroring and call to `FUN_2a4a_02f2`; `2a4a_02f2_*` lines 42,83-99 converts angle to radians and calls sin/cos before spawn. | **[L]** `src/core/physics.cpp:251-282` `Game::fire()`, `210-249` `spawnProj()`, `357-390` `guide()`, `392-523` `stepProj()`. Bal Guidance scans power with `predict()` at `physics.cpp:228-237`. | **HIGH CONFIDENCE** structural correspondence; **UNKNOWN** numeric equivalence. | Port uses C++ branches rather than the original handler table and its own ballistic search rather than `FUN_2e50_05e9`. Need traced shots from DOS. |
| **AI personas** | **[O]** `AI.md`: seven persona structs at `DGROUP:0x272..0x2d2`, setup/aim/fire addresses; delegation via pointer array at `DGROUP:0x2e2`; report labels strategy-to-name mapping only a high-confidence hypothesis. | **[F]** FPU function exports include the persona/helper functions cited in `AI.md`; the audit did not re-derive every decompiled branch. | **[L]** `src/core/ai.cpp:17-46` solves angle/power by `predict()`; `61-96` target/weapon choice; `101-169` `aiDecide()` branches by `AiType`. | **HIGH CONFIDENCE** persona list and presence of AI. **HYPOTHESIS** behavioural equivalence. | Absent: original persona far-pointer delegation, exact LOS helpers, Moron formula, arena-specific branches and original scoring. Current test expects Spoiler+Cyborg to beat Moron+Shooter and fails; no DOS AI traces available. |
| **World geometry / scale** | **[O]** `AGENT_HANDOFF.md` records the unresolved original 320x200 vs Linux 640x360 coordinate problem; the original field size is also repeated in current port comments. | **[F]** No FPU evidence was used for the port's scale choice. | **[L]** `src/core/common.h:10-12` `FIELD_W=640`, `FIELD_H=360`; `src/core/config.h:59-63` `kWorldScale=2.0`, `scaleFactor=2*(1.0/1.3/1.7)`. | **HYPOTHESIS**. | This is a rendering/world conversion decision, not an original-restored constant. It affects radii, launch speed, gravity and AI range checks. Needs an explicit coordinate mapping and reference trajectories. |

---

## 4. Original evidence by source file

This section identifies what each published source report actually supports.

- **[O] `INFRASTRUCTURE.md`** — R250 recurrence, index/base addresses, Borland LCG and seeding loop; explicitly says recurrence and seeding were read from machine instructions. Stack-overflow guard `1000:a2ce` is infrastructure to ignore in the port.
- **[O] `PHYSICS_PROJECTILES.md`** — projectile/player record layouts, `FUN_2a4a_01c4`, `FUN_2a4a_0b1f`, `FUN_2a4a_0763`, `FUN_2a4a_1349`, `FUN_2a4a_2228`, equipment indices; note its own provenance statement mixing load-image work with the FPU project.
- **[O] `DAMAGE_SHIELDS.md`** — `FUN_4d1e_015a` falloff, `FUN_4191_0034` shield absorption, `FUN_3a16_0fe8` HP/batteries/death.
- **[O] `FIRE_CONTROL.md`** — `FUN_38b5_1102` pipeline, equipment behaviour, and the important Bal Guidance clarification.
- **[O] `WEAPONS.md`** — 48-record static weapon table, handler families, and binary/manual discrepancies.
- **[O] `AI.md`** — persona table/addresses and delegation graph; semantic persona strategies explicitly retain a high-confidence-hypothesis caveat.

FPU corroboration was checked for RNG seeding (`3bf9:0004`), gravity/wind/time-step (`2a4a:01c4`), projectile stepping (`2a4a:0b1f`), viscosity setup (`22a5:0005`), explosive damage (`4d1e:015a`), shields (`4191:0034`), HP/batteries (`3a16:0fe8`) and firing (`38b5:1102`). These files are under `.research-private/agent-20261209-063957/exports_fpu/decomp/`; they are private research material and must not be copied into Git.

---

## 5. Current working-tree changes affecting this audit

**[L]** `git status --short` at the start of this audit showed modified tracked files:

- `src/core/common.h`
- `src/core/config.h`
- `src/core/game.cpp`
- `src/core/game.h`
- `src/core/physics.cpp`

`git diff` shows that these modifications introduce the R250/Borland generator, the `kWorldScale` factor, the `PhysParams` original-derived constants, the new physics step order and the new explosion falloff. They are **uncommitted**. No files were edited for this audit.

---

## 6. Explicitly unverified hypotheses and approximations

1. **[H] 30 Hz reference frame rate.** `ORIGINAL_FPS=30` is used to convert original per-frame values into port seconds. The cited original evidence gives `dt=0.02` and per-frame constants, not an authoritative 30 Hz conversion for this port.
2. **[H] 2x world scale.** `WORLD_SCALE=2` and `kWorldScale=2` follow 640/320, but no measurement proves that all radii, velocities and accelerations should scale identically.
3. **[H] Wind conversion.** `WIND_PER_UNIT = GRAVITY_PER_SETTING / 2000` is a local derivation; the `/2000` factor is not present in the cited original or FPU evidence.
4. **[H] Viscosity time scaling.** The port linearises the original per-frame factor to its own 120 Hz step. Exact multiplicative composition is not used and has not been compared with DOS data.
5. **[H] `dmgMul`.** The original falloff formula has no documented `dmgMul`; the port applies it to wreck/ambient explosions. Its original equivalent is unknown.
6. **[H] Shield strengths.** Values 40/100/150/300/400 are explicitly labelled approximations in `src/core/weapons.cpp`/`game.h` context and are not restored from a DOS table.
7. **[H] Weapon `p1/p2`.** `src/core/weapons.cpp:5-6` explicitly says these are the port's own tuning for behaviours the manual describes only in words.
8. **[H] AI strategy equivalence.** `AI.md` itself withholds full confirmation for persona-to-strategy mapping; the C++ implementation is a separate approximation.
9. **[H] Test-failure cause.** The current 563/19 result is measured; attributing it to stale expectations is a hypothesis, not an established diagnosis.
10. **[H] Absence of reference runtime data.** No DOSBox-X trajectory, RNG vector, damage curve, shield/battery trace or AI trace was produced for this audit; therefore no claim of bit-exact fidelity is made.

---

## 7. Not checked in this audit

- Original `SCORCH.EXE` was not disassembled or executed again; only the published reports/exports were read.
- FPU decompilations were read as text; the FPU executable was not run.
- The SDL GUI (`scorched-earth`) was not launched.
- No clean rebuild was performed; the existing build tree was used for `ctest`.
- No DOSBox-X reference measurements were collected.
- No source, physics, weapon, RNG, test or configuration file was modified.

---

## 8. Bottom line

- **[L / CONFIRMED]** The current Linux port contains an R250-style generator, a rewritten physics step, scaled constants and the original-shaped explosion falloff formula as **uncommitted working-tree changes**.
- **[O / F / HIGH CONFIDENCE]** Several operation orders and formulas now resemble the documented original/FPU logic, but the port's unit conversions and data conventions are not proven.
- **[L / CONFIRMED]** The current CTest result is **563 checks, 19 failures**, contradicting older documentation's **509 checks, 0 failures**.
- **[H / UNKNOWN]** Exact fidelity remains unverified because reference vectors and DOS measurements are absent. The next safe step is evidence collection or reconciliation, not further silent changes to mechanics or tests.
