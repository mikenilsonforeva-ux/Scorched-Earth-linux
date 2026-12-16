# DOSBox-X MCP capture harness (reconstruction)

**Status:** reconstruction. This directory was restored from surviving Stage A/B
notes, local `agent/exports/*` / pseudocode, and DOSBox-X source behavior.
It is **not** claimed to be byte-for-byte identical to the vanished
`/tmp/opencode/capture_harness.py` or any other lost `/tmp` files.

## Purpose

Read-only capture tooling for DOSBox-X debugger MCP sessions against the
original `SCORCH.EXE`. The harness is for observation only: no guest memory
writes, no register writes, no seed/DOS-time changes, no config/EXE/port edits.

## Files

- `capture_harness.py` — read-only MCP client/server harness.
- `capture_test.py` — offline protocol/guard/chunk/hash/reconnect/timeout tests.
- `capture_test_spawn.py` — live DOSBox-X spawn validation (original EXE only).
- `rng_call_sites.txt` — static RNG call-site/state notes (reconstruction).
- `EXPERIMENT_PLAN.md` — S1 preparation plan; no S1 measurements until gates pass.

## Read-only MCP surface

Allowed:
- `PING`
- `BREAK`
- `EXEC RUN` / `EXEC RUNWATCH` / `EXEC VRT` (resume only; framed response comes before execution)
- `EXEC EV ...`
- `EXEC MEMREAD <seg>:<off> <len>` (1..256 bytes, real mode, no A0000+ / wrap)
- `EXEC BPLIST`
- `EXEC BP ...` (debugger breakpoint command; no memory/register mutation)
- `EXEC QUIT` (shutdown-only special case)

Rejected by harness guard (examples): `SM`, `SR`, `MEMDUMPBIN`, `MEMWRITE`, `W`, `E`, unknown/empty.

## Protocol facts (source-confirmed)

- DOSBox-X connects out to the configured MCP TCP endpoint; harness listens.
- Request line: `REQ <id> <PING|BREAK|EXEC ...>`
- Response framing: `BEGIN <id> OK|ERR`, zero or more payload lines, `END <id>`.
- `BREAK` calls `DEBUG_EnableDebugger()`.
- `RUN`/`RUNWATCH`/`VRT` send `OK` before resuming.
- `MEMREAD` format: `DEBUG: MEMREAD SSSS:OOOO LEN=NNNN HEX=...` (max 256 bytes).
- `DEBUG_ShowMsg()` uses a 512-byte buffer, so harness uses 200-byte chunks.

Sources:
- `/home/pva/ReverseEngineeringLab/tools/dosbox-x/src/debug/debug_mcp.cpp`
- `/home/pva/ReverseEngineeringLab/tools/dosbox-x/src/debug/debug.cpp`

## QUIT / graceful shutdown (critical)

Source-confirmed path:
- `debug_mcp.cpp` handles `EXEC QUIT` via `DEBUG_ExecuteCommand("QUIT")`.
- `debug.cpp` maps `QUIT` to `DoKillSwitch()`.
- `sdlmain.cpp` `KillSwitch()` calls `CheckQuit()` and then `throw 1`.
- Default config: `quit warning=auto`, `allow quit after warning=true`.
- With a program running (`SCORCH.EXE`), `CheckQuit()` shows a `yesno`
  `Quit DOSBox-X warning` dialog (`systemmessagebox` -> tinyfiledialogs/zenity on Linux).

Consequence:
- `debug_mcp.cpp` sends framed response only after command returns.
- `QUIT` throws before `EndCapture()/SendResponse()`, so **no framed QUIT
  response is expected**. Missing framed response is not proof of graceful shutdown.

Graceful shutdown evidence required by harness/test:
1. Sent `REQ <id> EXEC QUIT` is logged.
2. Standard quit-warning confirmation is observed/confirmed (visible zenity
   "Quit DOSBox-X warning", default Yes/Return). No config changes, no game keys.
3. MCP connection EOF is observed (throw path closes session).
4. `process.poll() == 0`.

SIGTERM/SIGKILL are **not** used by the harness and are never counted as graceful
shutdown. If QUIT cannot be confirmed, live test must FAIL and keep diagnostics.

## How to run

Offline:
```bash
python3 -m py_compile tools/capture/capture_harness.py tools/capture/capture_test.py tools/capture/capture_test_spawn.py
python3 tools/capture/capture_test.py
```

Live (original EXE, unchanged config, outputs under /tmp/opencode/capture):
```bash
python3 tools/capture/capture_test_spawn.py --out /tmp/opencode/capture/validation-spawn-rebuilt
```

The live test launches:
`/home/pva/ReverseEngineeringLab/tools/dosbox-x/src/dosbox-x -conf /home/pva/ReverseEngineeringLab/projects/ScorchedEarth/tests/reference/dosbox-x-t0.conf -break-start -c 'C:\SCORCH.EXE'`

## Safety / limits

- Original EXE only: `/tmp/scorch/SCORCH.EXE` must match original SHA-256.
- No FPU EXE.
- No writes to game memory/registers.
- No seed/DOS-time manipulation.
- No changes to EXE, Ghidra project, DOSBox-X config, or Linux port.
- Outputs only under `/tmp/opencode/capture/`.
