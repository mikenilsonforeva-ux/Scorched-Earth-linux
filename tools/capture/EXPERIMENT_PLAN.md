# EXPERIMENT_PLAN (S1 preparation only, reconstruction)

**Status:** reconstruction from surviving notes and DOSBox-X/source facts.
Not identical to any vanished `/tmp` plan file.

## Scope

Prepare S1 (RNG initialization capture) scenario only. **Do not run S1
measurements** until all runtime confirmations are obtained.

## Fixed inputs

- Original EXE: `/tmp/scorch/SCORCH.EXE` (SHA-256 must match original).
- Config (unchanged): `/home/pva/ReverseEngineeringLab/projects/ScorchedEarth/tests/reference/dosbox-x-t0.conf`
- DOSBox-X: `/home/pva/ReverseEngineeringLab/tools/dosbox-x/src/dosbox-x`
- MCP port: 127.0.0.1:58991
- Outputs: `/tmp/opencode/capture/`

## Static facts (source/pseudocode-confirmed, not runtime-confirmed)

- `FUN_3bf9_0004(seed)` at `3bf9:0004` initializes R250 state.
- Caller: `FUN_33a1_001d` calls `FUN_1000_2150(0,0)` then `FUN_3bf9_0004(uVar5)` (`33a1:01de -> 3bf9:0004`).
- `FUN_1000_1f90(seed)` sets `DAT_5f38_c2e8=0`, `DAT_5f38_c2e6=param_1`.
- `FUN_1000_1fa5()` advances Borland LCG and returns `DAT_5f38_c2e8 & 0x7fff`.
- R250 state: `5f38:ea12`, 500 bytes (`DAT_5f38_ea12`).
- R250 index: `5f38:ec06`, 2 bytes (`DAT_5f38_ec06`).
- Borland LCG state: `5f38:c2e6` low, `5f38:c2e8` high.

These are static addresses/symbols; runtime segment/base mapping must be proven.

## Hard stop condition (must all be true before any S1 measurement)

Do **not** start measurements until all are confirmed:

1. Real runtime breakpoint hit at entry of RNG initialization (`FUN_3bf9_0004`).
2. Exact runtime `CS:IP` for that hit.
3. Runtime `DS` and runtime addresses of RNG state and index.
4. Correct stop point after initialization completes is confirmed.

Until then, S1 is blocked.

## Explicit non-facts / forbidden assumptions

- Do **not** treat `-0x07DD` as an established offset/fact.
- Do **not** treat historical `CS=0823 DS=575B SS=66DD IP=2020` as RNG mapping.
- Do **not** infer runtime addresses from static pseudocode alone.

## S1 scenario (prepared, not executed)

Goal when unblocked: capture RNG init inputs/state around `FUN_3bf9_0004`.

Planned read-only sequence after gates pass:
1. Cold start DOSBox-X + original EXE with unchanged config.
2. `PING`, `BREAK`, `RUN` to known pre-init state only after breakpoint strategy is proven.
3. Set/confirm breakpoint at proven runtime entry of `FUN_3bf9_0004`.
4. On hit: record `CS:IP/DS/SS/SP/BP/SI/ES`, stack/params as needed via `MEMREAD`.
5. Record RNG state/index/LCG addresses (runtime-confirmed) before/after init.
6. Stop at proven post-init point; dump required ranges with <=200-byte `MEMREAD` chunks.
7. Save raw dumps + SHA-256 + JSON metadata + MCP log under `/tmp/opencode/capture/S1/`.
8. Graceful QUIT with standard confirmation; record request/response/EOF/poll/exit.
9. Repeat for second independent cold run only after first run is fully valid.

## Evidence required in report

- Sent commands and framed responses (or explicit absence for QUIT).
- Breakpoint hit evidence (actual stopped CS:IP).
- Register snapshots.
- Dump byte ranges, chunk sizes, SHA-256.
- Process pid/pgid/poll/exit code.
- Config and EXE SHA-256.

## Not allowed

- No memory/register writes (`SM`, `SR`, `MEMDUMP*`, etc.).
- No seed/DOS-time manipulation.
- No config/EXE/Ghidra/Linux-port changes.
- No FPU EXE.
- No SIGTERM/SIGKILL as graceful shutdown.
