# Scorched Earth 1.5 - Fire control & equipment (verified)

The complete path from pressing FIRE to a warhead hitting the ground.

## Shot pipeline (`FUN_38b5_1102`)

```
1. ammo:        if weapon_id != 0: inventory[weapon_id] -= 1
2. contact:     if player.trigger_armed(+0x2a): consume Contact Trigger; mode=1
                else mode=0
3. guidance:    item = player.selected_guidance(+0x9a)
                FUN_3a16_1530 consumes 1 of item and returns it
                FUN_38b5_0fe1 applies it:
                    Heat Guidance -> clear target
                    Bal Guidance  -> solve power (FUN_2e50_05e9), animate bar,
                                     then treat as unguided
4. angle:       angle = +0x92   (if facing != right: angle = 180 - +0x92)
5. launch:      FUN_2a4a_02f2(muzzleX,muzzleY,power,angle)
                    vx = power*cos(angle); vy = power*sin(angle)
                    sin/cos via FUN_1000_1204/13d1, 0x1d08 = pi/180
6. spawn:       FUN_2a4a_0763(owner, weapon, shots, guidance, flags, x, y, vx, vy)
7. spend slot:  inventory[player.weapon_slot(+0x16)] -= 1
```

## Player aim/fire fields (`DGROUP:0xd568`, stride `0xca`)

| off | type | meaning |
|-----|------|---------|
| +0x0e/+0x10 | word x2 | tank base position (x,y) |
| +0x12/+0x14 | word x2 | muzzle / launch position used by the fire wrapper |
| +0x16 | word | selected weapon slot (index into inventory +0xb2) |
| +0x22 | word | AI personality index (0 = human) |
| +0x2a | word | contact-trigger armed flag |
| +0x92 | word | aim angle 0..180 |
| +0x94 | word | facing (1 = right; else angle mirrored as 180-angle) |
| +0x96 | word | shield HP |
| +0x9a | word | currently selected guidance/equipment record index (d548 = none) |
| +0x9e | word | power (init 200, 0..1000) |
| +0xaa | word | movement fuel pool (spent by moving; Fuel Tanks add 10 each) |
| +0xb2 | far ptr | inventory count array (int per weapon/equipment record) |
| +0xc6 | far ptr | shield configuration |

## Equipment behaviour

| item | idx | kind | fire-time fn | behaviour |
|------|-----|------|--------------|-----------|
| Baby Missile | 0 | weapon | `38b5:1102` | default unguided ballistic; weapon idx 0 is not decremented |
| Smoke Tracer | 11 | weapon | `2a4a:763` | spawn gives it a short owner-coloured trail; impact handler is a stub (no explosion). At spawn, +0x4a=0 (no gravity freeze flag) and trail uses owner colour. |
| Heat Guidance | 33 | guidance | `38b5:fe1` | consumed one per shot (FUN_3a16_1530). At fire time the pre-set target is cleared (38b5:0fe1). In flight FUN_2a4a_1349 calls FUN_2e50_0001 'Identify Tank' to home on the nearest enemy; +0x6a stage 2. |
| Bal Guidance | 34 | guidance | `38b5:fe1` | consumed one per shot. At fire time 38b5:0fe1 sets aim angle from +0x92, then solves the exact power for the locked target coords (+0x3a/+0x3c) with FUN_2e50_05e9 and animates the power bar (FUN_3a16_0abe in <=15 steps) until +0x9e matches; then the shot is a normal ballistic shot (e4ee reset to d548, no in-flight steering). |
| Horz Guidance | 35 | guidance | `2a4a:1349` | consumed one per shot. In flight FUN_2a4a_1349 corrects the horizontal component toward the saved target x after crossing target y (+0x6a stage 1). |
| Vert Guidance | 36 | guidance | `2a4a:1349` | consumed one per shot. In flight corrects the vertical component toward the saved target y after crossing target x. |
| Lazy Boy | 37 | guidance | `2a4a:763` | consumed one per shot. Spawn installs a per-frame callback at 2e50:00cf (projectile +0x4c/+0x4e) that slows descent / steers the live projectile. |
| Parachute | 38 | defence | `2975:8` | death-save item. When a tank is falling (FUN_2975_0008), one Parachute is consumed; if none remain the tank dies. Deploy calls FUN_4912_0007. |
| Battery | 39 | defence | `3a16:fe8` | +10 HP each when picked up / used (DAT_5f38_5188==1 path). |
| Mag Deflector | 40 | defence | `415d` | magnetic shield that curves nearby projectiles away. |
| Shield | 41 | defence | `4191:34` | absorbs damage up to its HP at player+0x96; see DAMAGE_SHIELDS.md. |
| Force Shield | 42 | defence | `4191:34` | stronger shield tier; same damage-absorption pipeline. |
| Heavy Shield | 43 | defence | `4191:34` | strongest standard shield tier. |
| Super Mag | 44 | defence | `415d` | enhanced Mag Deflector. |
| Auto Defense | 45 | defence | `33a1:f25` | automatically fires the tank's strongest weapon at incoming threats; FUN_33a1_0f25 triggers it for human tanks that own it. |
| Fuel Tank | 46 | mobility | `3a16:6e9` | each adds +10 movement fuel. FUN_3a16_06e9 computes the fuel budget = inventory[FuelTank]*10 + player+0xaa; FUN_3a16_0718 spends fuel and auto-consumes Fuel Tanks (each +10) when the pool goes negative. |
| Contact Trigger | 47 | utility | `38b5:1102` | arms the shot to detonate on first contact. Consumed at fire time (38b5:1102 decrements it and sets DAT_5f38_1c76=1, the 'contact' guidance mode); when the stock hits 0 the player+0x2a arm flag is cleared. |

## Ballistic guidance (Bal Guidance) - detail

`FUN_38b5_0fe1`: when the selected item is `d54c` (Bal Guidance) it
stores the aim angle into `player+0x32`, calls
`FUN_2e50_05e9(player, target_x=+0x3a, target_y=+0x3c, 0)` to compute the
required power, then loops `FUN_3a16_0abe` in steps of at most 15 (with
`FUN_1000_9af6(0xf)` animation delays) until `player+0x9e == computed`.
The guidance id is then reset to `d548` (none) so the round flies as a
plain ballistic shot. **Bal Guidance is therefore a fire-time aiming aid,
not an in-flight steering mode.**

## Fuel Tank - detail

- `FUN_3a16_06e9(p)` = `inventory[Fuel Tank]*10 + p+0xaa` (fuel budget).
- `FUN_3a16_0718(p, cost)` = `p+0xaa -= cost`; while `p+0xaa < 0` and tanks
  remain: `p+0xaa += 10`, `inventory[Fuel Tank] -= 1`; clamp `p+0xaa` to 0.
- So each Fuel Tank is worth **10 movement points** and is consumed
  automatically when the current pool is exhausted.
