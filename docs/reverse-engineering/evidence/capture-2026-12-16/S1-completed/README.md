# S1 completed evidence (cold-start RNG initialization)

This directory contains the published artifacts from two independent cold-start measurements of original DOS `SCORCH.EXE` RNG initialization (S1). Status: **PASS** (both runs passed runtime gates and completed normally).

## What this is
- Source artifacts copied from `/tmp/opencode/capture/s1/` (read-only copy; original measurements not modified).
- `run1/` and `run2/`: per-run memory snapshots (`*.bin`), snapshot metadata (`*_snapshot.json`), command logs (`command_log.jsonl`), run logs (`run*.jsonl`, `*.pty.log`), and `run_result.json`.
- `s1_report.json` / `s1_report.md`: per-run gate/shutdown summary and comparison highlights.
- `comparison.json` / `comparison.md`: run1-vs-run2 comparison (generated from measured data).
- `manifest_sha256.json`: original manifest file as produced with the capture (covers a subset of files; preserved unchanged).
- `manifest_sha256_verified.json`: verification manifest computed over all files in this directory (excluding itself) at publication time.

## Measurement scope (confirmed by artifacts)
- Two independent cold DOSBox-X processes (separate PIDs/logs; run1 quit before run2 start).
- Read-only RNG init snapshots only. No S2/gameplay RNG consumption.
- No memory/register writes. No seed/DOS-time changes. No DOSBox-X config changes.
- Runtime gates re-verified per run: init BP hit at `341C:0004` (bytes match relocated `FUN_3bf9_0004`), DS `575B`, stack return `2BC4:01E3`; post-init BP hit at `2BC4:01E3`.

## Results (from comparison/report)
- pre-init R250 state/index/LCG low/high: identical between runs.
- post-init R250 state: different (248 word diffs); post-init LCG low/high: different.
- post-init R250 index: same (0) in both runs.
- DOS date same, DOS time different (observed read-only).

## Limits / non-claims
- **NOT TESTED:** determinism under fully identical conditions.
- **NOT PROVEN:** DOS time/seed is the cause of post-init differences (only observed correlation in timestamps).
- **NOT MEASURED:** S2 gameplay RNG consumption.
- These results are not a basis to change Linux-port RNG behavior.

## Provenance note
- The previous S1 attempt is preserved separately at `docs/reverse-engineering/evidence/capture-2026-12-16/S1/` with `STOP_LIMITATION.md` (historical, not overwritten).
- `comparison.md` had a formatting bug in the source generator (DOS date/time rows showed register dicts). It was regenerated from `comparison.json` using a fixed generator; `comparison.json` and raw measurements were not changed.
