# Scorched Earth 1.5 - Projectiles, physics & equipment (verified)

Recovered from the relocation-corrected load image and the decompiled FPU project. Addresses are `seg:off`.

## Object model

Two independent record arrays:

| array | base | stride | count | role |
|-------|------|--------|-------|------|
| players / tanks | DGROUP:0xd568 | 0xca | DAT_5f38_50d4 | HP, shield, inventory, aim |
| projectiles / warheads | DGROUP:0xceb8 | 0x6c | DAT_5f38_1c7c (max 0x1c78 &le; 100) | x/y, vx/vy, weapon id, guidance |

### Projectile fields

| off | type | meaning |
|-----|------|---------|
| +0x00 | int | x pixel |
| +0x02 | int | y pixel |
| +0x04 | double | vx |
| +0x0c | double | vy |
| +0x14 | double | px accumulator |
| +0x1c | double | py accumulator |
| +0x24 | word | guidance mode = equipment record index (0 = none) |
| +0x26 | word | weapon record index |
| +0x2a/+0x2c | far ptr | owner player record |
| +0x2e | word | shots fired / param |
| +0x30 | word | fall counter |
| +0x32 | double | angle/energy |
| +0x3a | word | flags (bit0 = MIRV split pending) |
| +0x3c | word | alive |
| +0x3e/+0x40 | far ptr | copied from owner +0xae/+0xb0 |
| +0x44/+0x46 | int | target x / y |
| +0x4a | word | airborne flag (1 = frozen / 0xffff = flying) |
| +0x4c/+0x4e | far ptr | per-shot callback (guidance/collision) |
| +0x54 | word | stage (LeapFrog) |
| +0x56 | double | range (LeapFrog) |
| +0x5e | double | angle (LeapFrog) |
| +0x66/+0x68 | word | guidance direction x / y |
| +0x6a | word | guidance stage |

## Physics (`FUN_2a4a_0b1f`)
Per projectile, each frame:

```
if speed^2 = vx^2+vy^2 > 1e6:  vx,vy /= sqrt(speed^2)/1000
px += vx * dt ;  py -= vy * dt          # dt = ceac
if not frozen(+0x4a==1):
    vx *= 5178 ; vy *= 5178               # per-turn multiplier
    vy -= ce9c                            # gravity
    vx += cea4                            # wind
```

## Gravity / wind / time-step (`FUN_2a4a_01c4`)

Baseline values (no fire-delay scaling):

| symbol | value | meaning |
|--------|-------|---------|
| ce9c | 50 * 0.2 = **10.0** | gravity acceleration / frame |
| cea4 | wind(0x515a) / **40** | wind acceleration / frame |
| ceac | **0.02** | time step (position = v * 0.02) |
| 0x5178 | 1.0 | per-turn velocity multiplier |
| 0x1d2c | 1e6 | max speed^2 clamp |
| 0x1d30 | 1000.0 | clamp scale |

A time factor `local_a = (timer * 0x5140) / (0x1c78 * 100.0)` divides gravity and scales wind/time-step so the game plays at the same speed regardless of frame rate / fire delay.

## Shot lifecycle

1. **Spawn** `FUN_2a4a_0763(owner, weaponIdx, param, guidanceItem, flags, x, y, vx, vy)`: find a free projectile slot, store position, velocity, owner, weapon id (+0x26), guidance item (+0x24), target (+0x44/+0x46 from owner +0x3a/+0x3c), install the Lazy Boy slow-descent callback for +0x24==Lazy Boy. Returns slot index.
2. **Step** `FUN_2a4a_0b1f`: run per-shot callback (guidance), clamp speed, integrate, apply gravity/wind, draw trail.
3. **Guidance** `FUN_2a4a_1349`: while airborne, Heat Guidance homes on nearest enemy (`FUN_2e50_0001`), Horz/Vert Guidance correct one axis toward the saved target.
4. **Impact** `FUN_2a4a_2228(x,y)`: erase trail, then invoke the weapon's behaviour handler from the static table at `DGROUP:0x1200[e344*0x1a]` with `(seg, x, y)`. MIRV-flagged shots split via `FUN_35d5_0239`.
5. **Debris / crater** `FUN_2a4a_02f2`: standard explosions carve a crater (`FUN_2a4a_002d`) and spawn debris via `FUN_2a4a_0763` using `sin/cos(angle)` with `1d08 = pi/180`; riot/plasma/laser take special paths; LeapFrog spawns its next hop.

## Equipment runtime indices (`FUN_26b3_00a4`)

| DGROUP var | item | weapon-table idx |
|-----------|------|------------------|
| 5f38:d546 | Smoke Tracer | 11 |
| 5f38:d54a | Heat Guidance | 33 |
| 5f38:d54c | Bal Guidance | 34 |
| 5f38:d54e | Horz Guidance | 35 |
| 5f38:d550 | Vert Guidance | 36 |
| 5f38:d552 | Lazy Boy | 37 |
| 5f38:d554 | Parachute | 38 |
| 5f38:d556 | Battery | 39 |
| 5f38:d558 | Mag Deflector | 40 |
| 5f38:d55a | Shield | 41 |
| 5f38:d55c | Force Shield | 42 |
| 5f38:d55e | Heavy Shield | 43 |
| 5f38:d560 | Super Mag | 44 |
| 5f38:d562 | Auto Defense | 45 |
| 5f38:d564 | Fuel Tank | 46 |
| 5f38:d566 | Contact Trigger | 47 |

`d548` is a sentinel (= `e4f0-1`) meaning "no guidance item".
