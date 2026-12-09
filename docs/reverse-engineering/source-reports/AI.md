# Scorched Earth 1.5 - AI subsystem (verified)

The computer opponent is a **per-player persona state machine**. Each AI tank carries a far pointer to a 16-byte persona struct (player `+0x8e/+0x90`); a dispatcher calls the persona's aim routine, which writes the chosen angle (`+0x32`), power (`+0x34`), weapon (`+0x36`) and target (`+0xae/+0xb0`).

## Persona table (DGROUP:0x272..0x2d2)

| # | persona | struct | setup | aim | fire/secondary |
|---|---------|--------|-------|-----|----------------|
| 0 | Moron | 5f38:0272 | 362c:004e | 362c:0241 | 0000:0000 |
| 1 | Shooter | 5f38:0282 | 21b5:05f7 | 420d:007e | 420d:0380 |
| 2 | Poolshark | 5f38:0292 | 21b5:05f7 | 415d:000c | 415d:0241 |
| 3 | Tosser | 5f38:02a2 | 21b5:05f7 | 4b6b:0007 | 4b6b:00fe |
| 4 | Chooser | 5f38:02b2 | 21b5:05f7 | 2132:000f | 2132:00f0 |
| 5 | Spoiler | 5f38:02c2 | 21b5:05f7 | 44b2:0163 | 44b2:02f3 |
| 6 | Cyborg | 5f38:02d2 | 21b5:05f7 | 24c8:03e3 | 24c8:0501 |

The name far pointers are seeded at runtime by `FUN_21b5_0bab` from the AI-name table at `DGROUP:0x2074` (Moron, Shooter, Poolshark, Tosser, Chooser, Spoiler, Cyborg; the table also holds Unknown / Sentient / Sentient? at 0x2090+ for the endgame).

## Player fields used by the AI

| off | meaning |
|-----|---------|
| +0x32 | chosen launch angle |
| +0x34 | chosen power |
| +0x36 | chosen weapon slot |
| +0x3a/+0x3c | last targeted x / y |
| +0x7a+idx*2 | 'already shot at' flag per enemy |
| +0x8e/+0x90 | active persona struct far ptr |
| +0xae/+0xb0 | current target far ptr |

## Persona delegation graph

Personas reuse each other through the far-pointer array at `DGROUP:0x2e2` (stride 4): `[0x2e2]`=Moron, `[0x2e6]`=Shooter, `[0x2ea]`=Poolshark, `[0x2ee]`=Tosser, `[0x2f2]`=Chooser, `[0x2f6]`=Spoiler, `[0x2fa]`=Cyborg.

```
Chooser.aim (2132:000f):
  if player has live target:  active_persona.aim()
  else -> Shooter.aim (420d:007e)
        if LOS ok:  active = Shooter ; return
        else if arena mode 3/4: active = Poolshark -> Poolshark.aim (415d:000c)
        else:                   active = Spoiler   -> Spoiler.aim   (44b2:0163)

Shooter.aim (420d:007e):
  if no candidate target:  active = Tosser -> Tosser.aim (4b6b:0007)
  else pick nearest visible enemy (LOS via 420d:0049)

Cyborg.aim (24c8:03e3):
  Shooter.aim (420d:007e)
  if LOS ok:  active = Shooter
  else:       score targets (24c8:018a) ; compute wind-aware angle
              power via 44b2:000a ; active = Spoiler

Fire dispatch (Chooser.fire 2132:00f0):
  if active_persona.fire (+0x0c) != 0: call it
```

## Persona behaviour

- **Moron** (5f38:0272) - Most erratic. Power = (rand()%HP + 1) * 10 (0x362c:0241); angle = rand()%181 rejected until it points at a side that has enemies (FUN_2276_01e7 counts enemies left/right). Shopping is a budget loop over equipment values (0x362c:004e, table at 0x52ae).
- **Shooter** (5f38:0282) - Builds the list of valid targets (alive, not yet shot, on the map) and picks the nearest one with a line-of-sight probe (FUN_420d_0049); stores the LOS flag in DAT_5f38_ec88. If no candidate exists it switches the active persona to Tosser (0x2a2) and calls 4b6b:0007.
- **Poolshark** (5f38:0292) - Aim 0x415d:000c picks a target like Shooter; when arena mode (DAT_5f38_5154) is 3/4 it selects a random valid target via FUN_3a16_1648 and steers toward the previously targeted coordinates (+0x3a/+0x3c).
- **Tosser** (5f38:02a2) - Aim 0x4b6b:0007: if it has no live target it sets angle = rand()%70+10 (or 180-that for a left target) and computes the required power with the ballistic solver FUN_2e50_05e9 aimed at mid-map, mid-height. 0x4b6b:00fe drops a target that is on the wrong side / dead.
- **Chooser** (5f38:02b2) - Meta-persona (confirmed). 0x2132:000f: if a live target is already locked it re-runs the active persona's aim; otherwise it runs Shooter's aim (0x282). If Shooter found LOS it adopts Shooter and returns; with no LOS it clears the target and, when arena mode is 3/4, adopts Poolshark (0x292) and aims, else adopts Spoiler (0x2c2) and aims. Uses the LOS flag DAT_5f38_ec88.
- **Spoiler** (5f38:02c2) - Aim 0x44b2:0163 walks all live enemies, picks one at random (FUN_3bf9_048b), then sets a fixed high lob: angle 0x41 (65 deg) when the target is to the right, 0x73 (115 deg) when to the left, and computes power in FUN_44b2_000a. 0x44b2:02f3 switches target to the most recent attacker (DAT_5f38_e1e4 / dd54) if its target died.
- **Cyborg** (5f38:02d2) - Strongest (confirmed). Aim 0x24c8:03e3 first runs Shooter's aim; if LOS is valid it adopts Shooter (0x282). Otherwise it scores every enemy (FUN_24c8_018a, inventory/shield weighted) to pick the best target and computes a wind-aware angle: base = |wind|*3/10 + firepower/2 clamped to <= 70; facing-left target angle = 85 - base, facing-right = base + 95; power via FUN_44b2_000a. It then adopts the Spoiler persona (0x2c2) to fire. Weapon choice in all cases is FUN_21b5_0abc.

## Shared helpers

- `FUN_2e50_05e9(player, x, y, mode)` - **ballistic power solver**: returns the launch power to hit (x,y) from the player's position (uses sin/cos + gravity).
- `FUN_2276_01e7(player, &countLeft, &countRight)` - counts live enemies to the left vs right of the player (direction choice).
- `FUN_24c8_018a(player)` - target scoring (inventory/shield weighted) for the Cyborg persona.
- `FUN_420d_007e` - builds the valid-target list and performs a line-of-sight test (`FUN_420d_0049`), storing the result in `DAT_5f38_ec88`.
- `FUN_21b5_05f7` - common auto-buy/equip: tops up shield / parachute / battery items via `FUN_1dbc_0364`.

## Control globals

- `DAT_5f38_5154` - arena wall/edge mode (0..5); set from option `0x5156` or `rand()%6` per round (`FUN_323a_04de`). Drives both physics edge handling and the Chooser/Poolshark branch.
- `DAT_5f38_ec88` - line-of-sight / valid-target flag.
- `DAT_5f38_e1e4/e1e6` - last attacker (Spoiler retargeting).

> Confidence: the table, struct layout, field offsets and function addresses are **confirmed** from code. The mapping of each persona name to a strategy is a **high-confidence hypothesis** derived from the decompiled logic; the binary itself only labels them by name.
