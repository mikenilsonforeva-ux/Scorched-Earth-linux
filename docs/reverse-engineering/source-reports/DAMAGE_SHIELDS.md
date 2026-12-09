# Scorched Earth 1.5 - Combat model (verified)

Pipeline: **explosion -> distance falloff -> shields -> batteries -> HP -> death**.

## Explosion damage falloff

`FUN_4d1e_015a(x, y, R, flag)` (segment 4d1e) is the shared explosion routine used by every explosive weapon.

```
for each active player p:
    if p.alive (+0x18) == 0: continue
    d = distance(blast, p)
    if d < R:
        dmg = round((R - d) * 100.0 / R)   # DGROUP:0x683c = 100.0f
        FUN_4912_04b2(p, dmg)              # -> shields -> HP
```

So a tank at ground-zero takes 100 damage (full HP), linearly falling to 0 at the blast rim.

## Player record (DGROUP:0xd568, stride 0xca)

| off | meaning |
|-----|---------|
| +0x0e | x position (word) |
| +0x10 | y position (word) |
| +0x18 | alive / active flag |
| +0x66 + i*2 | inventory count i (0..9) |
| +0x7a + i*2 | inventory count i (0..9), second bank |
| +0x96 | shield hit-points (0 = no shield) |
| +0x9a | weapon slot count (init DGROUP:0xd548) |
| +0x9e | =200 (init) |
| +0xa2/+0xa4 | current HP, 32-bit little-endian (init 100) |
| +0xa6/+0xa8 | max HP (=100, DGROUP:0x50e4) |
| +0xb2 | far ptr: per-player inventory/battery array |
| +0xc6 | far ptr: shield config (max@+2, RGB@+6/8/10, flags@+0xc) |

Reset/initialise: `FUN_3a16_0245(player)` sets alive=1, HP=max=100, shield=0, clears 10+10 inventory counters.

## Shields (segment 4191)

- `FUN_4191_0034(player, damage)` absorbs damage into shield HP (+0x96). If `damage < shieldHP`: shield -= damage and **0** passes on. Else the remainder `damage - shieldHP` passes to the tank, the shield is destroyed and `+0x96 = 0`.
- `FUN_4191_0004(player)` returns shield capability flags `config(+0xc) & 6` (0 if no shield).
- Shield ring is drawn with player colour from the config struct at `+0xc6` (+6/+8/+10 = R/G/B, +2 = max).

## HP, batteries, death (segment 3a16)

- `FUN_3a16_0fe8(player, dmg)` subtracts `dmg` from 32-bit HP (`+0xa2`/`+0xa4`).
- If the *batteries* option is on (`DAT_5f38_5188 == 1`), each Battery item in `*(player+0xb2)+d556*2` is consumed to restore **+10 HP** before the tank can die.
- When HP reaches 0, `FUN_3a16_0f44` plays the 4-frame tank explosion and destroys any remaining shield.
