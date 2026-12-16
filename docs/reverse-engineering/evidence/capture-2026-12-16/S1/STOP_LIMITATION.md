# Stage C / S1 — STOP: required infrastructure absent

Date: 2026-12-15

I stopped before running the two cold experiments because the exact infrastructure
specified for this stage is not present in the current filesystem.

## Checked paths (absent)

- `/tmp/opencode/capture_harness.py`
- `/tmp/opencode/capture/EXPERIMENT_PLAN.md`
- `/tmp/opencode/capture/rng_call_sites.txt`
- `/tmp/opencode/capture/validation-spawn/`
- `/tmp/opencode/t0/t0_run.py`
- `/tmp/opencode/t0/t0_attach.py`
- `/tmp/scorch/`

Verification used `find / -xdev -type f` for the three named Stage-B files and
direct `ls -la` checks for the directories. No such files exist now.

## What is present

- Original EXE:
  `/home/pva/ReverseEngineeringLab/projects/ScorchedEarth/original/extracted/Scorched Earth/SCORCH.EXE`
  SHA-256: `05e4a11643ec7055b1c811531a73c5b4f5c67c463612f3e4910e557301c3179f`
  Size: 415456 bytes.
  A second copy in `/home/pva/Загрузки/scorched_earth/Scorched Earth/SCORCH.EXE`
  has the identical SHA-256.
- DOSBox-X binary:
  `/home/pva/ReverseEngineeringLab/tools/dosbox-x/src/dosbox-x`
  Version: `DOSBox-X version 2026.12.01 SDL2`.
- Referenced config exists only in the original-analysis project:
  `/home/pva/ReverseEngineeringLab/projects/ScorchedEarth/tests/reference/dosbox-x-t0.conf`
  It contains `mcp_server = 58991`, `debuggerrun = debugger`,
  `mount c /tmp/scorch`, and `c:`. I did not modify it.
- Static RNG initialization artifact:
  `/home/pva/ReverseEngineeringLab/projects/ScorchedEarth/pseudocode/3bf9_0004_FUN_3bf9_0004.c`
  Static address label: `3bf9:0004`.

## Why I stopped

The task requires using the already prepared harness/plan/call-site inventory and
requires the breakpoint and runtime address to be confirmed from a real hit.
Those Stage-A/B artifacts are gone, and `/tmp/scorch` is gone. Recreating an
unconfirmed driver from documentation would not satisfy “ready infrastructure”
and would risk substituting assumptions for missing evidence.

In particular, I do not have a validated runtime hit for `FUN_3bf9_0004(seed)`.
The only available facts are static labels (`3bf9:0004`, DGROUP offsets
`ea12`/`ec06`/`c2e6`) and a historical T0 observation (`CS=0823`, `DS=575B`,
`SS=66DD`, `IP=2020`) whose `IP=2020` is explicitly not mapped to a static
function. That is insufficient to call a runtime breakpoint confirmed.

## Evidence needed to resume

1. Restore `/tmp/opencode/capture_harness.py`,
   `/tmp/opencode/capture/EXPERIMENT_PLAN.md`,
   `/tmp/opencode/capture/rng_call_sites.txt`, and preferably the validated
   `/tmp/opencode/t0/t0_run.py` / `t0_attach.py`.
2. Restore `/tmp/scorch/SCORCH.EXE` by copying the verified original EXE; the
   config autoexec mounts this exact path.
3. Confirm the runtime code segment and the exact entry offset of
   `FUN_3bf9_0004` from a real breakpoint hit (not from a static segment label
   or the unconfirmed `-0x07DD` offset).
4. Confirm the runtime DS value, and therefore the effective addresses
   `<DS>:ea12`, `<DS>:ec06`, and `<DS>:c2e6`, from the same stopped context.
5. Confirm the Borland RNG state address/format from a real read at the stopped
   context before treating the 4 bytes at `<DS>:c2e6` as authoritative.
6. Confirm DOS time capture method and record DOS time at the same breakpoint
   in both runs.

No gameplay memory was written. No project file, Ghidra project, DOSBox-X
config, or Linux port was changed. No commit/push was performed.

## Answer to the requested final question

**Not determined in this session.** Because the required harness and call-site
artifacts are absent and no confirmed runtime hit exists, there is no valid
evidence set from two cold starts. I therefore do not claim either
reproducibility or non-reproducibility.

What would confirm reproducibility: two independent cold-start dumps with
matching SHA-256 EXE, matching confirmed seed, all 250 R250 words, 2-byte index,
confirmed Borland RNG bytes, DOS time, and control registers/addresses at the
confirmed initialization breakpoint.
