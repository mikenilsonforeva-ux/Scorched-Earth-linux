# Scorched Earth 1.5 - Weapons & Equipment (verified)

Source of truth: static record table **DGROUP:0x11f6**, stride 0x34, 48 records, extracted from the relocation-corrected load image. Names filled at runtime by `FUN_26b3_03d5` from the far-pointer table at `DGROUP:0x1f90`; arms gating in `FUN_26b3_00a4`; power copied to runtime `+0x18` by `FUN_33a1_1061`. Cost/bundle/arms validated against SCORCH.DOC.

## Record layout (confirmed)

| off | size | meaning |
|----|----|----|
| +0x00 | dword | name far pointer (offset,segment) - set by 26b3:03d5 |
| +0x04 | word | cost in $ per bundle |
| +0x06 | word | bundle size (units per purchase) |
| +0x08 | word | required arms level |
| +0x0a | dword | primary behaviour handler far pointer (offset,seg) |
| +0x0e | sword | power: blast radius / dig depth / dirt / stages |
| +0x10 | dword | secondary callback (MIRV/Death's Head = 4bac:0000) |
| +0x14 | dword | tertiary callback (MIRV/Death's Head = 35d5:041b) |
| +0x18 | word | runtime copy of +0x0e (set by 33a1:1061) |
| +0x20 | word | availability flag (set by 26b3:00a4) |

## Weapons & equipment

| # | Name | Cost | Bundle | Arms | Power | Handler | Family |
|---|------|------|--------|------|-------|---------|--------|
| 0 | Baby Missile | $400 | 10 | 0 | 10 | 4d1e:0021 | explosive |
| 1 | Missile | $1875 | 5 | 0 | 20 | 4d1e:0021 | explosive |
| 2 | Baby Nuke | $10000 | 3 | 0 | 40 | 4d1e:0021 | explosive |
| 3 | Nuke | $12000 | 1 | 1 | 75 | 4d1e:0021 | explosive |
| 4 | LeapFrog | $10000 | 2 | 3 | 3 | 3382:0006 | leapfrog |
| 5 | Funky Bomb | $7000 | 2 | 4 | 80 | 2dce:0000 | funky |
| 6 | MIRV | $10000 | 3 | 2 | 0 | 35d5:0239 | mirv/deathshead |
| 7 | Death's Head | $20000 | 1 | 4 | 1 | 35d5:0239 | mirv/deathshead |
| 8 | Napalm | $10000 | 10 | 2 | 15 | 36e6:01a0 | napalm |
| 9 | Hot Napalm | $20000 | 2 | 4 | 20 | 36e6:01a0 | napalm |
| 10 | Tracer | $10 | 20 | 0 | 0 | 4d1e:0002 | tracer |
| 11 | Smoke Tracer | $500 | 10 | 0 | 1 | 4d1e:0002 | tracer |
| 12 | Baby Roller | $5000 | 10 | 2 | 10 | 3fbd:0003 | roller |
| 13 | Roller | $6000 | 5 | 2 | 20 | 3fbd:0003 | roller |
| 14 | Heavy Roller | $6750 | 2 | 3 | 45 | 3fbd:0003 | roller |
| 15 | Riot Charge | $2000 | 10 | 2 | 0 | 3f76:000d | riot |
| 16 | Riot Blast | $5000 | 5 | 3 | 1 | 3f76:000d | riot |
| 17 | Riot Bomb | $5000 | 5 | 3 | 30 | 3f76:03bd | riot |
| 18 | Heavy Riot Bomb | $4750 | 2 | 3 | 45 | 3f76:03bd | riot |
| 19 | Baby Digger | $3000 | 10 | 0 | -10 | 251b:000a | digger/sandhog |
| 20 | Digger | $2500 | 5 | 0 | -20 | 251b:000a | digger/sandhog |
| 21 | Heavy Digger | $6750 | 2 | 1 | -35 | 251b:000a | digger/sandhog |
| 22 | Baby Sandhog | $10000 | 10 | 0 | 10 | 251b:000a | digger/sandhog |
| 23 | Sandhog | $16750 | 5 | 0 | 20 | 251b:000a | digger/sandhog |
| 24 | Heavy Sandhog | $25000 | 2 | 1 | 35 | 251b:000a | digger/sandhog |
| 25 | Dirt Clod | $5000 | 10 | 0 | 20 | 25a0:0009 | dirt |
| 26 | Dirt Ball | $5000 | 5 | 0 | 35 | 25a0:0009 | dirt |
| 27 | Ton of Dirt | $6750 | 2 | 1 | 70 | 25a0:0009 | dirt |
| 28 | Liquid Dirt | $5000 | 5 | 2 | -20 | 36e6:01a0 | napalm |
| 29 | Dirt Charge | $5000 | 10 | 1 | 0 | 25a0:0081 | dirt |
| 30 | Earth Disrupter | $5000 | 10 | 0 | 0 | 262c:013e | terrain_fx |
| 31 | Plasma Blast | $9000 | 5 | 3 | 0 | 3770:0009 | plasma |
| 32 | Laser | $5000 | 5 | 2 | 0 | 3319:0004 | laser |
| 33 | Heat Guidance | $10000 | 6 | 2 | 0 | — | equipment |
| 34 | Bal Guidance | $10000 | 2 | 2 | 0 | — | equipment |
| 35 | Horz Guidance | $15000 | 5 | 1 | 0 | — | equipment |
| 36 | Vert Guidance | $20000 | 5 | 1 | 0 | — | equipment |
| 37 | Lazy Boy | $20000 | 2 | 3 | 0 | — | equipment |
| 38 | Parachute | $10000 | 8 | 2 | 0 | — | equipment |
| 39 | Battery | $5000 | 10 | 2 | 0 | — | equipment |
| 40 | Mag Deflector | $10000 | 2 | 2 | 0 | — | equipment |
| 41 | Shield | $20000 | 3 | 3 | 0 | — | equipment |
| 42 | Force Shield | $25000 | 3 | 3 | 0 | — | equipment |
| 43 | Heavy Shield | $30000 | 2 | 4 | 0 | — | equipment |
| 44 | Super Mag | $40000 | 2 | 4 | 0 | — | equipment |
| 45 | Auto Defense | $1500 | 1 | 3 | 0 | — | equipment |
| 46 | Fuel Tank | $10000 | 10 | 3 | 0 | — | equipment |
| 47 | Contact Trigger | $1000 | 25 | 3 | 0 | — | equipment |

## Behaviour handler semantics

- **4d1e:0021** (explosive) - standard single explosion; +0x0e = blast radius. Calls FUN_4d1e_015a (crater/damage).
  _evidence: decomp 4d1e_0021_
- **3382:0006** (leapfrog) - multi-stage hop: reads tank +0x54 stage counter, +0x56 range double, +0x5e angle double; uses sin/cos; +0x0e = stages.
  _evidence: decomp 3382_0006_
- **2dce:0000** (funky) - funky bomb: dispatches to FUN_2dce_01b4 for randomised multi-directional bomblets.
  _evidence: decomp 2dce_0000_
- **35d5:0239** (mirv/deathshead) - multi-warhead split: round() sets warhead count, stores target coords in e56c/e56e, plays siren, recurse.
  _evidence: decomp 35d5_0239_
- **36e6:01a0** (napalm) - napalm flame spread: loops +0x18 fire particles, FUN_36e6 routines; +0x0e = intensity.
  _evidence: decomp 36e6_01a0_
- **4d1e:0002** (tracer) - visual/sound stub (no blast): calls FUN_5571_0007(200,30); projectile trail drawn elsewhere.
  _evidence: decomp 4d1e_0002_
- **3fbd:0003** (roller) - roller: scans terrain (ef38/ef3c) and rolls downhill, leaving craters; +0x0e = roller size.
  _evidence: decomp 3fbd_0003_
- **3f76:000d** (riot) - riot charge/blast: spawns N=round() bomblets across a spread range taken from 0x60fc[+0x0e].
  _evidence: decomp 3f76_000d_
- **3f76:03bd** (riot) - riot bomb/heavy: spawns +0x18 bomblets in a fan (x in 0..0x168).
  _evidence: decomp 3f76_03bd_
- **251b:000a** (digger/sandhog) - underground digger/sandhog: terrain-type gate (0x50..0x68), +0x0e = depth, FUN_251b_05f8 carves tunnel.
  _evidence: decomp 251b_000a_
- **25a0:0009** (dirt) - dirt clod/ball/ton: spawns +0x18 dirt particles via FUN_4c70_0590 + FUN_31e6_0220.
  _evidence: decomp 25a0_0009_
- **25a0:0081** (dirt) - dirt charge: concentrated dirt burst via FUN_4c70_09ca.
  _evidence: decomp 25a0_0081_
- **262c:013e** (terrain_fx) - earth disrupter: 100-iteration palette/screen distortion; shares 262c effects module with Teleport Shield.
  _evidence: decomp 262c_013e_
- **3770:0009** (plasma) - plasma blast: multi-explosion bolt (up to 10 bursts), uses 4dab/4ea1/5589 effect helpers.
  _evidence: decomp 3770_0009_
- **3319:0004** (laser) - laser impact handler is a stub; actual beam damage is applied by the energy-weapon functions in segment 1dbc.
  _evidence: decomp 3319_0004 + 1dbc:*_

## Notes / discrepancies vs manual

- Smoke Tracer: binary arms level 0 (manual prints 1).
- Liquid Dirt / Dirt Charge: bundle sizes differ from the manual (binary 5 & 10; manual 10 & 5). The manual tables appear to swap these two bundle values; the binary is authoritative for the port.
- Laser's record handler (`3319:0004`) is a no-op; actual beam damage comes from the energy-weapon code in segment `1dbc`.
