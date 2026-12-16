# Runtime RNG Mapping Report (Stage C)

**Scope:** runtime mapping/verification only. **No S1 measurements performed.**
**Method:** read-only DOSBox-X MCP harness (`tools/capture/`, reconstruction). No memory/register writes, no seed/DOS-time changes, no config/EXE/Ghidra/port changes.

## Inputs (verified)
- EXE: `/home/pva/ReverseEngineeringLab/tools/dosbox-x/src/dosbox-x` launched original `C:\SCORCH.EXE` from `/tmp/scorch/SCORCH.EXE` (SHA-256 `05e4a11643ec7055b1c811531a73c5b4f5c67c463612f3e4910e557301c3179f`)
- Config (unchanged): `/home/pva/ReverseEngineeringLab/projects/ScorchedEarth/tests/reference/dosbox-x-t0.conf` SHA-256 `2db500a645cd085ea6df0a84cf1233fe32995a79b5eebafa95c9bae2fa950064`
- DOSBox-X: `/home/pva/ReverseEngineeringLab/tools/dosbox-x/src/dosbox-x`

## Static facts (source/pseudocode/calls.tsv/MZ only; not runtime proof by themselves)
- RNG init: `FUN_3bf9_0004` at static `3BF9:0004` (`pseudocode/3bf9_0004_FUN_3bf9_0004.c`).
- Caller: `FUN_33a1_001d` calls `FUN_1000_2150(0,0); FUN_3bf9_0004(uVar5)`; call site static `33A1:01DE` (`calls.tsv` row `33a1:01de -> 3bf9:0004`).
- Post-init return (next instruction after far call): static `33A1:01E3`.
- R250 state: static `5F38:EA12` len 500 bytes. Index: `5F38:EC06` len 2. Borland LCG low/high: `5F38:C2E6` / `5F38:C2E8` (2 bytes each).
- MZ: sig=MZ CS:IP=0000:0000 SS:SP=5EBA:0080 header_paras=1696 reloc_count=6136.
- `-0x07DD` was NOT used as an established mapping.

## Runtime-confirmed facts
- Phase A (fresh boot, break after 8s, read-only MEMREAD): runtime SS=66DD, DS=575B, CS:IP=4D0A:062A at sample break.
- Load segment computed as `runtime_SS - MZ_SS = 66DD - 5EBA = 0823`.
- Mapping formula (confirmed by byte matches): `runtime_seg = load_seg + (static_seg - 0x1000); runtime_off = static_off` (load_seg=0823).
- Entry bytes match (relocated 1000:0000 at 0823:0000): True
- RNG init bytes match (relocated 3BF9:0004 at 341C:0004): True
- Caller bytes match (relocated 33A1:01CE window around call site at 2BC4:01CE): True

## Breakpoint evidence (Phase B, fresh break-start session)
### program_entry
- expected CS:IP: 0823:0000
- observed CS:IP: 0812:0110  DS=0812 ES=0812 SS=0812 SP=0400 BP=091C SI=0100 DI=FFFE AX=0800 BX=0040 CX=00FF DX=0812
- bytes_match: False
- memory bytes: b44ccd21010000000000000000000000
- expected relocated bytes: ba5b572e89166d02b430cd218b2e0200

### rng_init_entry
- expected CS:IP: 341C:0004
- observed CS:IP: 341C:0004  DS=575B ES=66DD SS=66DD SP=27D2 BP=27E6 SI=0001 DI=CA5E AX=7B4F BX=002B CX=0000 DX=6B22
- bytes_match: True
- hit: True
- stack return (SS:SP): 2BC4:01E3 (expected 2BC4:01E3) return_match=True
- stack bytes: e301c42b4f7b5eca
- memory bytes: c8040000565739269a5177059acea22308ff76069a901f230859c70606ec000033f6eb0e9aa51f23088bde03db898712
- expected relocated bytes: c8040000565739269a5177059acea22308ff76069a901f230859c70606ec000033f6eb0e9aa51f23088bde03db898712

### post_rng_init_return
- expected CS:IP: 2BC4:01E3
- observed CS:IP: 2BC4:01E3  DS=575B ES=66DD SS=66DD SP=27D6 BP=27E6 SI=0001 DI=CA5E AX=0001 BX=0150 CX=4A34 DX=B08E
- bytes_match: True
- hit: True
- memory bytes: 5968c42b6804009a0f16230883c4049a
- expected relocated bytes: 5968c42b6804009a0f16230883c4049a

## Runtime address map (confirmed for this run)
- formula: runtime_seg = load_seg + (static_seg - 0x1000); runtime_off = static_off
- load_seg: 2083
- load_seg_hex: 0823
- runtime_rng_init_entry: {'seg': '341C', 'off': '0004', 'static': '3BF9:0004'}
- runtime_caller_site: {'seg': '2BC4', 'off': '01DE', 'static': '33A1:01DE'}
- runtime_post_init_return: {'seg': '2BC4', 'off': '01E3', 'static': '33A1:01E3'}
- runtime_r250_state: {'seg': '575B', 'off': 'EA12', 'len': 500, 'static': '5F38:EA12'}
- runtime_r250_index: {'seg': '575B', 'off': 'EC06', 'len': 2, 'static': '5F38:EC06'}
- runtime_lcg_low: {'seg': '575B', 'off': 'C2E6', 'len': 2, 'static': '5F38:C2E6'}
- runtime_lcg_high: {'seg': '575B', 'off': 'C2E8', 'len': 2, 'static': '5F38:C2E8'}

## Memory evidence (read-only)
- DS matches data segment at init hit: True
- DS matches data segment after init: True
- Pre-init (at RNG init entry breakpoint, before running init):
  - r250_state: seg=575B off=EA12 len=500 sha256=e6304a473c65ecd0ccffbd2f5925a8f51c44b11f59b66cfcc055e4bb911b8fa0 sample=0000000000000000000000000000000000000000000000000000000000000000...
  - r250_index: seg=575B off=EC06 len=2 sha256=96a296d224f285c67bee93c30f8a309157f0daa35dc5b87e410b78630a09cfc7 sample=0000
  - lcg_low: seg=575B off=C2E6 len=2 sha256=47dc540c94ceb704a23875c11273e16bb0b8a87aed84de911f2133568115f254 sample=0100
  - lcg_high: seg=575B off=C2E8 len=2 sha256=96a296d224f285c67bee93c30f8a309157f0daa35dc5b87e410b78630a09cfc7 sample=0000
- Post-init (at return-site breakpoint after init):
  - r250_state: seg=575B off=EA12 len=500 sha256=23d09ffc06090197b4c918f7cb56be1a7cf0473abd315266183727f94944ec2c sample=71ce9620bd913f90d9cae155890f6a8a9e5106469cfa9c7cd2dd89664450c172...
  - r250_index: seg=575B off=EC06 len=2 sha256=96a296d224f285c67bee93c30f8a309157f0daa35dc5b87e410b78630a09cfc7 sample=0000
  - lcg_low: seg=575B off=C2E6 len=2 sha256=6f86ac1fd772849670a3779a98363ecf512dea4cf0b9d7ff15c81eeb51287821 sample=2b36
  - lcg_high: seg=575B off=C2E8 len=2 sha256=ef9e35c9349e5a94e2ea8e6fef5b497282411b958582869ec44b51d50a72dfa6 sample=8eb0

## Acceptance
- 1_actual_runtime_breakpoint_hit_at_rng_init_entry: True
- 2_exact_runtime_cs_ip_and_ds_confirmed: True
- 3_runtime_r250_state_index_lcg_addresses_confirmed: True
- 4_correct_post_initialization_stop_demonstrated: True
- all_passed: True

## Hypotheses / unresolved / caveats
- Program-entry BP diagnostic event (`0823:0000`) was not observed as a hit in the sampled poll (`CS:IP=0812:0110` observed); this does **not** invalidate the RNG init/post-init breakpoint evidence but means entry-break behavior was not used as proof.
- Mapping is confirmed by MZ+SS load-seg calculation and multiple relocated-byte matches plus breakpoint/stack/DS evidence; no `-0x07DD` assumption used.
- This confirms RNG initialization entry/return mapping and data-symbol runtime addresses for the observed run; it does not prove gameplay RNG consumption timing or all runtime load variants.
- **No S1 measurements performed.** S1 remains blocked until/unless separately requested after this mapping evidence is accepted; all four Stage C gates are demonstrated here.

## Reproducibility / artifacts
- Repro script: `/tmp/opencode/capture/runtime-rng-mapping/run_stage_c.py`
- Command/response log: `/tmp/opencode/capture/runtime-rng-mapping/command_log.jsonl`
- Raw session logs: `/tmp/opencode/capture/runtime-rng-mapping/phaseA_loadseg.jsonl`, `phaseB_bp_entry.jsonl` (+ pty logs)
