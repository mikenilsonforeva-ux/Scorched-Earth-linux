# RNG Call Graph (original DOS SCORCH.EXE) — static evidence

Date: 2026-12-16
Status: **STATIC ANALYSIS ONLY. No S2 runtime measurements executed.**

## Scope and method

- Source of truth for edges: `/home/pva/ReverseEngineeringLab/projects/ScorchedEarth/agent/exports/calls.tsv` (original export).
- Function metadata: `/home/pva/ReverseEngineeringLab/projects/ScorchedEarth/agent/exports/functions.tsv`.
- Behavior evidence: original pseudocode files under `/home/pva/ReverseEngineeringLab/projects/ScorchedEarth/pseudocode/` and source reports in `docs/reverse-engineering/source-reports/`.
- No runtime tracing, no debugger, no memory/register writes.

## Graph (confirmed edges)

```text
[game/init?] 33a1:001d FUN_33a1_001d
  └─(33a1:01de, UNCONDITIONAL_CALL)──> 3bf9:0004 FUN_3bf9_0004  [R250 init]  (S1 runtime CONFIRMED at 341C:0004)
        ├─(3bf9:0010)-> 1000:a2ce FUN_1000_a2ce  [guard]
        ├─(3bf9:0018)-> 1000:1f90 FUN_1000_1f90  [LCG seed store]
        ├─(3bf9:0028)-> 1000:1fa5 FUN_1000_1fa5  [LCG step]
        └─(3bf9:0040)-> 1000:1fa5 FUN_1000_1fa5  [LCG step]

58 caller functions (104 call sites, all UNCONDITIONAL_CALL)
  └─(*:site)-> 3bf9:048b FUN_3bf9_048b  [R250 bounded wrapper: rand(n)]
        ├─(3bf9:0498)-> 1000:a2ce FUN_1000_a2ce  [guard]
        └─(3bf9:04a6)-> 3bf9:0099 FUN_3bf9_0099  [R250 step]
              └─(3bf9:00a2)-> 1000:a2ce FUN_1000_a2ce  [guard]

3bf9:0165 FUN_3bf9_0165  [NO callers in calls.tsv] (NOT TESTED reachability)
  ├─(3bf9:0174)-> 1000:a2ce FUN_1000_a2ce
  └─(3bf9:017b)-> 1000:1fa5 FUN_1000_1fa5  [LCG step]

5571:0067 FUN_5571_0067  [NO callers in calls.tsv] (NOT TESTED reachability)
  └─(5571:0085)-> 1000:1fa5 FUN_1000_1fa5  [LCG step]

1000:1fa5 FUN_1000_1fa5
  └─(1000:1fb5)-> 1000:1f14 FUN_1000_1f14  [32-bit multiply helper]
```

## Call-site reconciliation

- `grep` rows containing `3bf9:048b` in `calls.tsv`: **106**.
- Direction split: **104** calls *to* `3bf9:048b` + **2** calls *from* `3bf9:048b` = 106. **CONFIRMED**.
- Unique caller functions to `3bf9:048b`: **58**. **CONFIRMED**.
- All 104 incoming call sites are `UNCONDITIONAL_CALL`. **CONFIRMED** (no conditional ref type in export).
  *Note:* this does not mean runtime-reachable in every game; the call instruction may be inside a conditional branch in code. Reachability is **NOT TESTED**.

## Subsystem map (callers of FUN_3bf9_048b)

Confidence: **CONFIRMED** = call edge exists in calls.tsv and subsystem role is supported by report/code evidence; **HYPOTHESIS** = edge exists but role inferred from decompile/name proximity; **NOT TESTED** = edge exists but no pseudocode/role evidence.

| Subsystem | Caller (entry / name) | Sites | Evidence | Confidence | Notes |
|---|---|---:|---|---|---|
| AI | `2276:01e7 FUN_2276_01e7` | 1 | `AI.md` (Moron angle uses left/right enemy count), pseudocode uses `rand(2)` tie-break | CONFIRMED | Side-choice tie-break; also used by Moron path per AI.md. |
| AI | `362c:0241 FUN_362c_0241` | 2 | `AI.md` Moron power `(rand()%HP+1)*10`; pseudocode shows `rand(HP)` and `rand(0xB5)` | CONFIRMED | Moron power + angle selection. |
| AI | `44b2:0163 FUN_44b2_0163` | 1 | `AI.md` Spoiler picks one at random (`FUN_3bf9_048b`); pseudocode `rand(local_6)` | CONFIRMED | Spoiler target selection. |
| AI | `4b6b:0007 FUN_4b6b_0007` | 1 | `AI.md` Tosser sets angle `rand()%70+10`; pseudocode `rand(0x46)` | CONFIRMED | Tosser fallback aim. |
| AI | `2144:0361 FUN_2144_0361` | 2 | pseudocode: `rand(100)==2` gate, `rand(10)` table index; calls 2144_04bd | HYPOTHESIS | AI/turn behavior gate; exact trigger NOT TESTED. |
| AI | `2144:04bd FUN_2144_04bd` | 1 | pseudocode: `rand(100) < DAT_5f38_511a` under 5118/511a/50f0 gates | HYPOTHESIS | Conditional gameplay/message/voice branch; gating NOT TESTED. |
| AI | `2276:014e FUN_2276_014e` | 1 | pseudocode tie-break `rand(2)` on side counts | HYPOTHESIS | Similar to 2276_01e7; role likely side selection. |
| AI | `3014:0cee FUN_3014_0cee` | 1 | pseudocode: `rand(7)` selects mode/index; large function | HYPOTHESIS | AI/targeting state machine (needs deeper RE). |
| AI | `3014:10bd FUN_3014_10bd` | 1 | pseudocode: `rand(7)` similar pattern | HYPOTHESIS | Related to 3014_0cee. |
| AI | `362c:02d1 FUN_362c_02d1` | 2 | pseudocode: `rand(local_6)`, `rand(5)` | HYPOTHESIS | Near Moron functions; weapon/target choice likely. |
| Physics/projectile | `2a4a:0b1f FUN_2a4a_0b1f` | 1 | `PHYSICS_PROJECTILES.md` identifies physics step; calls.tsv site `2a4a:12a9` | HYPOTHESIS | Call exists in physics step; exact purpose (jitter/missile behavior) NOT TESTED (no pseudocode file found). |
| Physics/projectile | `2a4a:273e FUN_2a4a_273e` | 2 | pseudocode: `rand(width+1)`, `rand(height+1)` over playfield bounds | HYPOTHESIS | Random point selection; gameplay effect NOT TESTED. |
| Weapon/terrain FX | `262c:013e FUN_262c_013e` | 2 | `WEAPONS.md` Earth Disrupter terrain_fx; pseudocode 100-iter loop `rand(100)`, `rand(0x65)` | CONFIRMED | Earth Disrupter visual/terrain distortion randomness. |
| Weapon/terrain FX | `251b:0120 FUN_251b_0120` | 1 | pseudocode filename/string context Baby Sandhog; `rand(2)` pixel | HYPOTHESIS | Sandhog/dirt effect. |
| Weapon/terrain FX | `251b:03f1 FUN_251b_03f1` | 1 | pseudocode `rand(local_a)` index | HYPOTHESIS | Sandhog state selection. |
| Weapon/terrain FX | `251b:0665 FUN_251b_0665` | 2 | pseudocode `rand(3)`, `rand(DAT_5f38_cde6)` | HYPOTHESIS | Sandhog particle update/spawn. |
| Weapon/terrain FX | `262c:0238 FUN_262c_0238` | 1 | pseudocode `rand(100) < DAT_5f38_5158` | HYPOTHESIS | Probabilistic gate (effect/event), NOT TESTED. |
| Weapon/terrain FX | `271b:0427 FUN_271b_0427` | 1 | pseudocode `rand(4)==2` draws pixel | HYPOTHESIS | Terrain/particle visual effect. |
| Weapon/terrain FX | `271b:0543 FUN_271b_0543` | 2 | pseudocode `FUN_3bf9_048b()` (arg unclear in decompile) + setup | HYPOTHESIS | Effect setup; argument/meaning NOT TESTED. |
| Weapon/terrain FX | `271b:0005 FUN_271b_0005` | 1 | calls.tsv only; no pseudocode file | NOT TESTED | Edge exists; purpose unknown. |
| Explosion/visual FX | `2d4f:014e/0283/02b2/0309/043e/071d` (6 funcs) | 14 | pseudocode shows rand for radii/offsets/timing and sound delays | HYPOTHESIS | Visual/sound effect family; exact gameplay trigger NOT TESTED. |
| Terrain/setup | `323a:04de FUN_323a_04de` | 4 | `AI.md` notes wall mode/wind per round; pseudocode: rand(6) wall, rand(wind/2), rand(100), rand(100) | CONFIRMED | Round setup: wall mode + wind randomization. |
| Terrain/setup | `323a:07c4 FUN_323a_07c4` | 3 | pseudocode: rand(2), rand(100), rand(100) | HYPOTHESIS | Round/setup random params. |
| Terrain/setup | `323a:00f9/049c/0a68/0c20` | 7 | call edges + pseudocode present | HYPOTHESIS | Setup/terrain helpers. |
| Terrain deformation | `352c:0003/0047/00c9` | 8 | pseudocode: rand for positions/branching (`rand(local_6)`, `rand(0x13)`, `rand(0x19)`, etc.) | HYPOTHESIS | Dirt/landslide/terrain placement effects. |
| Gameplay/misc | `2144:00c9 FUN_2144_00c9` | 1 | pseudocode: generic table pick `param[rand(n)]` | HYPOTHESIS | Utility selector; callers determine subsystem. |
| Gameplay/misc | `2dce:008b FUN_2dce_008b` | 1 | pseudocode: `rand(3000)` for sound/frequency | HYPOTHESIS | Audio/effect variation. |
| Gameplay/misc | `3581:000f`, `36e4:0004`, `36e6:013e`, `3869:0081`, `3869:03c1`, `3bf3:000b`, `3c44:05d6`, `3cc4:0128`, `42c2:0c43`, `42c2:0e7e`, `42c2:1733`, `42c2:1789`, `4451:000f`, `4451:016f`, `44ed:0dd5`, `480f:0148`, `480f:0219`, `480f:0390`, `4a4c:0f3f` | 34 | call edges + pseudocode files exist (most not deeply inspected) | HYPOTHESIS | Need per-function RE before subsystem claim. |
| UI/menu | `415d:0046 caseD_0` | 1 | pseudocode name/case label; call edge exists | HYPOTHESIS | Menu/UI path; reachability NOT TESTED. |
| Unknown | `42c2:00ff FUN_42c2_00ff` | 1 | calls.tsv only; no pseudocode file | NOT TESTED | Edge exists; purpose unknown. |

## Callers not in FUN_3bf9_048b graph but in RNG system

| Caller | Callee | Evidence | Confidence | Note |
|---|---|---|---|---|
| `3bf9:0004` | `1000:1f90`, `1000:1fa5` (x2) | calls.tsv + decompile | CONFIRMED | Init seeds and consumes LCG for R250 table build. |
| `3bf9:0165` | `1000:1fa5` | calls.tsv + decompile; no caller to 3bf9:0165 in calls.tsv | NOT TESTED | Direct LCG consumer; reachability unknown. |
| `5571:0067` | `1000:1fa5` | calls.tsv + decompile; no caller to 5571:0067 in calls.tsv | NOT TESTED | Direct LCG consumer (sound/timing loop); reachability unknown. |

## Key unknowns (blocking precise S2 attribution)

- Which of the 58 wrapper callers execute during a normal round (and under which settings/modes). **NOT TESTED**.
- Exact runtime meaning of RNG calls inside large functions (`2a4a:0b1f`, `3014:*`, `44ed:0dd5`, `352c:00c9`, `3869:*`, `480f:*`, etc.). **HYPOTHESIS/NOT TESTED**.
- Whether `3bf9:0165` and `5571:0067` are reachable in normal gameplay. **NOT TESTED**.
- Whether RNG is consumed by interrupt/timer paths not represented as direct calls in this export. **NOT TESTED**.

## Priority runtime targets for future S2 (not executed)

1. **P0 — Session anchors (CONFIRMED):** re-verify `3bf9:0004` -> `341C:0004` and post-init `2BC4:01E3`, DS=`575B`, mapping/bytes (same gates as S1).
2. **P0 — R250 wrapper:** `3bf9:048b` -> expected `341C:048B` (covers 104 static call sites / 58 callers). Capture hit order/count + caller return context + R250 index/state window.
3. **P0 — R250 step:** `3bf9:0099` -> expected `341C:0099` (proves actual state advance per hit).
4. **P1 — LCG step:** `1000:1fa5` -> expected `0823:1FA5` (captures init + direct LCG consumers).
5. **P1 — LCG reseed:** `1000:1f90` -> expected `0823:1F90` (unexpected reseed detector).
6. **P2 — Caller attribution:** correlate wrapper hits to confirmed/high-value callers (`323a:04de` wind/wall, `362c:0241` Moron, `44b2:0163` Spoiler, `4b6b:0007` Tosser, `262c:013e` Earth Disrupter, `2a4a:0b1f` physics step) by stack/return address and scenario phase.
7. **P3 — Orphan LCG consumers:** `3bf9:0165`, `5571:0067` (no callers in calls.tsv) — confirm reachability or absence.

See `RNG_FUNCTION_CATALOG.md` for evidence/argument detail per function.
