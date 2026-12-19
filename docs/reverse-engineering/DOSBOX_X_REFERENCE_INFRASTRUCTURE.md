# DOSBOX_X_REFERENCE_INFRASTRUCTURE.md — DOSBox-X reference harness readiness

Date: 2026-12-14
Scope: preparation and T0 verification. No gameplay source, tests, weapons, physics, RNG, game configuration, original EXE, original Ghidra project, or existing DOSBox-X configuration was changed. T0 raw DOS memory observations were made; no gameplay value was tuned from them.

Evidence tags: **[O]** original DOS-analysis report/export, **[F]** FPU-analysis report/export/decompilation, **[L]** local harness state read from disk, **[H]** unverified assumption.

---

## 1. Verified environment (corrected)

The harness is in the **original-analysis project**, not in this Linux repository. DOSBox-X was previously built from source under `~/ReverseEngineeringLab/tools/dosbox-x`; it is not in `PATH`, but it exists and runs.

| Path | Finding |
|---|---|
| `/home/pva/ReverseEngineeringLab/tools/dosbox-x/src/dosbox-x` | **[L]** Built DOSBox-X executable. `file` reports ELF 64-bit LSB PIE, dynamically linked, with debug info. `--version` prints `DOSBox-X version 2026.12.01 SDL2`. It must be invoked by absolute path or via a local alias; absence from `PATH` does **not** mean it is missing. |
| `/home/pva/ReverseEngineeringLab/projects/ScorchedEarth/tests/reference/dosbox-x-t0.conf` | **[L]** DOSBox-X 2026.12.01 config. `[dosbox] mcp_server = 58991`; `[log] debuggerrun = debugger`; `[cpu] core=normal, fpu=true, cycles=fixed 30000`; `[render] frameskip=0, vsync=off`; `[autoexec] mount c /tmp/scorch` then `c:`. The autoexec does **not** launch `SCORCH.EXE`. |
| `.../dosbox-x-t0.conf.before-mcp` | **[L]** `diff -u` confirms the only change is the added line `mcp_server = 58991`. No further config change is proposed here. |
| `/home/pva/ReverseEngineeringLab/tools/dosbox-x/src/debug/debug.cpp` | **[L]** `mcp_server` starts the debugger control client at `DEBUG_Init()`. Source help: “TCP port of the external debugger MCP server on 127.0.0.1. Set to 0 to disable debugger MCP control.” |
| `/home/pva/ReverseEngineeringLab/tools/dosbox-x/src/debug/debug_mcp.cpp` | **[L]** DOSBox-X connects to `127.0.0.1:<mcp_server_port>`; protocol is `REQ <id> <PING|BREAK|EXEC> ...` with `BEGIN <id> OK|ERR` / `END <id>` framing. `BREAK` is a protocol command, not a debugger `EXEC` command. |
| `.../tests/reference/scripts/dosbox_control.py` | **[L]** Interactive Python 3 **TCP server** (not client). It binds/listens on `127.0.0.1:58991`, accepts one connection, then sends `PING` and `EXEC <debugger command>` requests. Advertised examples: `exec HELP`, `exec CPU`, `exec EV AX BX`, `exec MEMREAD 0000:0000 10`. It does not expose protocol-level `BREAK`, does not log to a file, and accepts only one connection. |
| `.../tests/reference/T0/` | **[L]** Empty. No T0 scenario script, input macro, or expected results. |
| `/tmp/scorch` | **[L]** Present for T0 and containing `SCORCH.EXE` (415456 bytes). SHA-256 matches the original extracted EXE exactly, so no original file was modified. |
| `/home/pva/ReverseEngineeringLab/projects/ScorchedEarth/original/extracted/Scorched Earth/SCORCH.EXE` | **[L]** Original DOS executable exists (415456 bytes) and can be copied to `/tmp/scorch` without modifying the original. `SCORCH.BAK` in the same directory is the stock configuration template; `SCORCH.CFG` is not present in the extracted folder. |
| `/home/pva/ReverseEngineeringLab/projects/ScorchedEarth/agent/build/SCORCH_fpu.exe` | **[L]** FPU-variant executable exists (415456 bytes). Keep original and FPU analyses separate. |

**Conclusion:** the emulator and control endpoint are present and usable. The stock config/controller still cannot launch the game or send protocol `BREAK`, but a private BREAK-capable driver outside Git can. T0 game launch, break at the menu/idle path, and first game-segment `MEMREAD` were executed on 2026-12-14 (§3.4). Deterministic P0 scenarios still need instrumentation.

---

## 2. Commands used to verify (read-only)

```bash
DOSBOX_X=/home/pva/ReverseEngineeringLab/tools/dosbox-x/src/dosbox-x
ORIG=/home/pva/ReverseEngineeringLab/projects/ScorchedEarth

"$DOSBOX_X" --version
"$DOSBOX_X" --help

diff -u "$ORIG/tests/reference/dosbox-x-t0.conf.before-mcp" \
        "$ORIG/tests/reference/dosbox-x-t0.conf"

grep -nE 'mcp_server|debuggerrun|mount c|^c:' \
     "$ORIG/tests/reference/dosbox-x-t0.conf"

ls -l "$ORIG/original/extracted/Scorched Earth/SCORCH.EXE" \
      "$ORIG/original/extracted/Scorched Earth/SCORCH.BAK" \
      "$ORIG/agent/build/SCORCH_fpu.exe"

ls -la /tmp/scorch
```

Relevant source checks:

```bash
grep -R "mcp_server" \
  /home/pva/ReverseEngineeringLab/tools/dosbox-x/src/debug \
  /home/pva/ReverseEngineeringLab/tools/dosbox-x/src/dosbox.cpp

grep -nE 'MEMREAD|MEMDUMP|break-start' \
  /home/pva/ReverseEngineeringLab/tools/dosbox-x/src/debug/debug.cpp \
  /home/pva/ReverseEngineeringLab/tools/dosbox-x/src/gui/sdlmain.cpp
```

---

## 3. Minimum real boot + MEMREAD smoke test

These are the minimum commands, with no config or source changes. The emulator/MCP smoke test was previously reported as passing; the T0 game-launch execution is recorded in §3.4.

Important runtime facts:

- `debuggerrun = debugger` selects the debugger run mode; it does **not** start the debugger at boot. Use the command-line option `-break-start` to stop into the debugger at startup.
- On Linux the debugger requires stdin/stdout/stderr to be TTYs; run both programs from real terminals.
- Start `dosbox_control.py` **first**. It listens on `127.0.0.1:58991`; DOSBox-X connects to it.
- `MEMREAD` requires the debugger to be stopped, real mode, `seg:off` and length in **hex**, length 1..256 bytes, and physical address below `A0000h`.

### 3.1 Stage the original EXE outside Git

```bash
ORIG=/home/pva/ReverseEngineeringLab/projects/ScorchedEarth
STAGE=/tmp/scorch

mkdir -p "$STAGE"
cp "$ORIG/original/extracted/Scorched Earth/SCORCH.EXE" "$STAGE/SCORCH.EXE"
```

Optional only if a game configuration is needed; not required for the emulator/MCP smoke test:

```bash
cp "$ORIG/original/extracted/Scorched Earth/SCORCH.BAK" "$STAGE/SCORCH.CFG"
```

Do not edit the original files in the extracted directory.

### 3.2 Start the MCP endpoint, then DOSBox-X

Terminal 1:

```bash
python3 /home/pva/ReverseEngineeringLab/projects/ScorchedEarth/tests/reference/scripts/dosbox_control.py
```

Expected first lines include:

```text
DOSBox-X MCP control server
Listening on 127.0.0.1:58991
Start DOSBox-X after this server is ready.
```

Terminal 2:

```bash
/home/pva/ReverseEngineeringLab/tools/dosbox-x/src/dosbox-x \
  -conf /home/pva/ReverseEngineeringLab/projects/ScorchedEarth/tests/reference/dosbox-x-t0.conf \
  -break-start
```

`-break-start` stops into the debugger before the guest autoexec runs. This is sufficient to verify boot, MCP connection, debugger command execution, and raw memory reads; it is not yet a game-state measurement.

### 3.3 At the `MCP>` prompt

```text
ping
exec HELP
exec CPU
exec EV DS
exec MEMREAD 0000:0000 10
quit
```

Expected smoke-test signals:

- `ping` returns `PONG`.
- `exec HELP` lists debugger commands including `MEMREAD`, `MEMDUMP`, `BP`, `SR`, and `SM`.
- `exec CPU` returns CPU information.
- `exec EV DS` returns the runtime data segment value.
- `exec MEMREAD 0000:0000 10` returns a line like `DEBUG: MEMREAD 0000:0000 LEN=0010 HEX=...`.

If `MEMREAD` reports “requires the debugger to be stopped”, `-break-start` was omitted or the debugger was resumed. If the client reports no connection, the Python server was not started first or port `58991` is occupied.

### 3.4 T0 game launch and first memory read (executed 2026-12-14)

This was a real run, not a synthetic result. Source checks first established:

- `RUN` is a real debugger command (`debug.cpp:2908`); it sets `debugging=false` and returns to the normal loop.
- `BREAK` is a protocol request, not a debugger `EXEC` command (`debug_mcp.cpp:571`); the stock `dosbox_control.py` cannot send it.
- `DOS` in the debugger is only diagnostics (`MCBS`, `DEVS`, `KERN`, `XMS`, `EMS`, `FNKEY`) at `debug.cpp:3202`; it cannot launch `SCORCH.EXE`.
- `shell.cpp:1715` installs the config autoexec first, then `shell.cpp:1722` installs `-c` commands. Therefore `-c 'C:\SCORCH.EXE'` safely runs after `mount c /tmp/scorch` and `c:` without editing the config.

Because the stock controller lacks `BREAK`, a private driver was used outside Git:

```bash
python3 /tmp/opencode/t0/t0_run.py
```

It starts the already built emulator with the existing config plus the launch option:

```bash
/home/pva/ReverseEngineeringLab/tools/dosbox-x/src/dosbox-x \
  -conf /home/pva/ReverseEngineeringLab/projects/ScorchedEarth/tests/reference/dosbox-x-t0.conf \
  -break-start \
  -c 'C:\SCORCH.EXE'
```

The exact protocol sequence sent by the driver was:

```text
REQ 1 PING
REQ 2 EXEC CPU
REQ 3 EXEC RUN
REQ 4 BREAK
REQ 5 EXEC EV CS DS SS IP
REQ 6 EXEC MEMREAD 575b:0000 10
REQ 7 EXEC MEMREAD 575b:50f6 2
REQ 8 EXEC MEMREAD 575b:683c 4
REQ 9 EXEC MEMREAD 575b:1c78 2
```

`DS=575b` in the memory reads came from response 5; it must not be hard-coded in future runs.

Observed responses:

```text
PONG
CPU: cr0:00000010 ... cpl=0 eflags:00000002 [vm=0 iopl=0 nt=0]
RUN: BEGIN 3 OK / OK / END 3
BREAK: BEGIN 4 OK / END 4
EV of 'CS DS SS IP' is:
823 575b 66dd 2020
DEBUG: MEMREAD 575B:0000 LEN=0010 HEX=000000004E554C4C20434845434B0000
DEBUG: MEMREAD 575B:50F6 LEN=0002 HEX=0000
DEBUG: MEMREAD 575B:683C LEN=0004 HEX=0000C842
DEBUG: MEMREAD 575B:1C78 LEN=0002 HEX=0000
```

Interpretation:

- `CS=0823 DS=575B SS=66DD IP=2020`. Runtime DS differs from the Ghidra-normalized `5f38`; use runtime DS. A later read-only attach showed `EV CS DS ES SS SI BP SP IP = 823 575b 66dd 66dd d568 276c 276a 2020`. `ES=66DD` is the stack segment; it must not be substituted for game DGROUP. `DS:D568` returned `03000800FEFFFBFF`, while `ES:D568` returned zeros, confirming that DGROUP offsets belong under `DS`.
- `DS:683C = 00 00 C8 42` little-endian = `100.0f`, matching the static 100.0 damage constant. `ES:683C` returned `7F007F00`; this further confirms `DS=575B`, not `ES=66DD`, is the game data segment.
- `DS:50F6 = 0000`. Static main-loop evidence treats `0` as the menu/idle branch and `2` as an active round. Additional reads gave `DS:50F4=0001`, `DS:51A0=0001`, `DS:51A2=0001`, and `DS:50D4=0002` players, all consistent with the initial menu state. The break is therefore in the menu/idle path, not a live round.
- The stopped instruction at `0823:2020` writes a far pointer into a stack buffer at `ES:SI`; it was not mapped to a static Ghidra symbol. It should be described only as a menu/idle-path capture, not as a proven function match.
- `DS:0000` decodes as `00 00 00 00 "NULL CHECK" 00 00`, a plausible game-segment string.
- `DS:1C78 = 0000` is the static initial value for that word.

The stock controller was also exercised against the already stopped instance. It cannot issue protocol `BREAK`, but once the game is stopped it can read DGROUP memory:

```bash
printf 'ping\nexec EV CS DS SS IP\nexec MEMREAD 575b:683c 4\nexec MEMREAD 575b:50f6 2\nquit\n' | \
  python3 /home/pva/ReverseEngineeringLab/projects/ScorchedEarth/tests/reference/scripts/dosbox_control.py
```

Observed through that unmodified controller:

```text
PONG
EV of 'CS DS SS IP' is:
823 575b 66dd 2020
DEBUG: MEMREAD 575B:683C LEN=0004 HEX=0000C842
DEBUG: MEMREAD 575B:50F6 LEN=0002 HEX=0000
```

Logs: `/tmp/opencode/t0/session.log`, `/tmp/opencode/t0/attach.log`, `/tmp/opencode/t0/stock_controller.log`, and `/tmp/opencode/t0/stock_controller_extra.log`. The DOSBox-X process was left running, stopped in the debugger. No gameplay value was adjusted to fit these observations.

---

## 4. Address and extraction verification

All offsets below are **DGROUP offsets**. Ghidra labels use segment `5f38`, but a real DOS EXE may be relocated: read DS with `exec EV DS` and use `<DS>:offset` if DS is not `5f38`. Code breakpoints similarly need runtime CS. Do not assume static addresses map directly to runtime linear memory.

`MEMREAD` limitations from source apply to every row: debugger stopped, real mode only, conventional RAM below `A0000h`, hex arguments, and at most 256 bytes per call.

Encoding rules: words and dwords are little-endian; `DAT_*` doubles decode with `struct.unpack('<d', bytes)`; floats (`1cf2`, `1cf6`, `683c`) decode with `<f`. A far pointer is 4 bytes: low word = offset, high word = segment.

| Target | Address / layout | Evidence | Extraction |
|---|---|---|---|
| **Projectile array** | `5f38:ceb8` = 4-byte far pointer to array; `5f38:1c7c` = word count. Record stride `0x6c`. Fields: `+0x00` x word, `+0x02` y word, `+0x04` vx double, `+0x0c` vy double, `+0x14` px accumulator double, `+0x1c` py accumulator double, `+0x3c` alive dword, `+0x4a` airborne word. | **[O]** `PHYSICS_PROJECTILES.md`; **[F]** `2a4a:000d` sets the pointer, `2a4a:0b1f` reads/writes records. | Read `MEMREAD <DS>:ceb8 4`, decode far pointer `P`, then `MEMREAD Pseg:Poff+i*0x6c <len>` for slot `i`. Sample `+0x14/+0x1c` for continuous trajectory and `+0/+2` for rendered integer position. Do **not** read records at `ceb8`; that address holds the pointer. |
| **Gravity / wind / timestep** | Derived doubles: `5f38:ce9c` gravity, `5f38:cea4` wind accel, `5f38:ceac` dt. Inputs: `5f38:1cf2` float 50.0, `5f38:1cf6` float 40.0, `5f38:1cfa` double 0.02, `5f38:512a` double gravity setting (0.2 default), `5f38:515a` word wind, `5f38:5140` word fire delay (100 default), `5f38:1c78` word, `5f38:50f0` word flag. | **[O]** `PHYSICS_PROJECTILES.md`; **[F]** `2a4a:01c4` and FPU `data_defined.tsv` (`1cf2=0x42480000`, `1cf6=0x42200000`, `1cfa≈0.02`, `ce9c/cea4/ceac` runtime globals). | Dump inputs and derived globals at the same moment. Baseline formula from [F]: `ce9c = 1cf2*512a`, `cea4 = 515a/1cf6`, `ceac = 1cfa`; with fire-delay factor `a>0`, gravity/wind are divided by `a` and `ceac = 1/(1cf2*a)`. Measure; do not hard-code 0.02/10.0. |
| **Viscosity** | `5f38:5180` word setting; `5f38:5178` double multiplier. **[F]** `1 - 5180/10000.0`. | **[F]** `22a5:0005`; FPU `data_defined.tsv` has `5178=1.0`, `5180=0`. Original public export has `5180` but no `5178` symbol. | Read both after config load. If the multiplier remains 1.0 there is no viscosity effect; record both setting and derived multiplier. |
| **Explosion damage** | `FUN_4d1e_015a(x,y,R,flag)`. `5f38:683c` float 100.0; `5f38:50d4` word player count. Player base `5f38:d568`, stride `0xca`: `+0x18` alive (player 0 `d580`), `+0x96` shield HP (`d5fe`), `+0xa2` 32-bit HP (`d60a`), `+0xb2` inventory far pointer (`d61a`), `+0xc6` shield-config far pointer (`d62e`). | **[O]** `DAMAGE_SHIELDS.md`; **[F]** `4d1e:015a`, FPU `data_defined.tsv` (`683c=0x42c80000`, `50d4=2`, `d580`). | At a `4d1e:015a` breakpoint capture `x,y,R,flag` from registers/stack (layout must be confirmed empirically). Dump `50d4`, `683c`, and every active player’s `+0x96/+0xa2` before and after. Compute `d` externally from blast point and player `+0x0e/+0x10`; compare measured HP delta with `round((R-d)*100/R)`. |
| **Shield absorption** | `FUN_4191_0034(player,damage)`. Shield HP at `player+0x96`; HP at `player+0xa2`; return value is the unabsorbed remainder (16-bit C int return; confirm DX:AX in debugger). Battery count is at `*(far ptr player+0xb2) + DAT_5f38_d556*2`; batteries option at `5f38:5188`. | **[O]** `DAMAGE_SHIELDS.md`; **[F]** `4191:0034`, `3a16:0fe8`; original/FPU `data_defined.tsv` for `d556`, `5188`. | Dump shield HP, HP, battery count and option before/after a controlled hit. Capture return value at function return. Do not assume shield strengths; the port’s values are approximations. |
| **RNG state/output** | R250 state: `5f38:ea12` = 250 words (500 bytes). Index: `5f38:ec06` word (0..249), tap `i+103 mod 250`. Raw step: `FUN_3bf9_0099`; wrapper: `FUN_3bf9_048b(n) = step() % n`; seed: `FUN_3bf9_0004`, seeded from Borland LCG state `5f38:c2e6` (low) / `5f38:c2e8` (high). | **[O]** `INFRASTRUCTURE.md`; **[F]** `3bf9:0004/0099/048b`, `1000:1f90/1fa5`, original/FPU `data_defined.tsv`. | Dump the 500-byte state with automatic chunking outside Git. `MEMREAD` accepts at most 256 bytes, but MCP response capture is truncated by `DEBUG_ShowMsg()`'s 512-byte buffer; the private harness uses 200-byte chunks (`200 + 200 + 100`) and writes one binary file plus metadata. Then read `MEMREAD <DS>:ec06 2` and `MEMREAD <DS>:c2e6 4`. For vectors, break at `3bf9:0099` and capture the 16-bit return per step; at `3bf9:048b` capture `n` and returned remainder. Fixed-seed runs require overriding the seed argument at `3bf9:0004`; the stock game seeds from `time(NULL)`. |

---

## 5. Scenario readiness

| Scenario | Runnable now | Command / instrument needed |
|---|---|---|
| T0 emulator/MCP boot + raw `MEMREAD` | **Yes (previously passed)** | §3: absolute DOSBox-X path, `-break-start`, control server started first, `MEMREAD 0000:0000 10`. |
| Game-state dump after `SCORCH.EXE` is loaded | **Yes with private BREAK-capable driver** | §3.4: launch with `-c 'C:\SCORCH.EXE'`, `EXEC RUN`, protocol `BREAK`, then `EV CS DS SS IP` and `MEMREAD <DS>:...`. Executed 2026-12-14. |
| Read-only capture harness | **Yes, validated 2026-12-14** | `/tmp/opencode/capture_harness.py`: logged requests/responses/errors, 200-byte `MEMREAD` chunking, binary dumps, register capture, reconnect, clean shutdown. See §8. |
| RNG state dump (non-deterministic seed) | **Yes, read-only** | After game load/break, use the harness chunking in §4. Record `time(NULL)` externally; the dump is raw evidence, not a reproducible vector. |
| Fixed-seed RNG vectors | No | Debugger breakpoint at `3bf9:0004` to set seed; return-capture at `3bf9:0099`/`048b`; CSV writer outside Git. Not implemented. |
| No-wind / no-viscosity trajectory | No | Scenario `SCORCH.CFG` with fixed settings, input macro for angle/power, per-step sampling of far-pointer projectile `+0x14/+0x1c`; no macros exist. |
| Wind and viscosity trajectories | No | Same plus `MAX_WIND`/`AIR_VISCOSITY` scenarios and dumps of `515a`, `5180`, `5178`, `cea4`, `ceac`. |
| Explosion damage curve | No | Controlled blast distance/position, breakpoint at `4d1e:015a`, before/after HP dumps; no placement instrumentation. |
| Shield/battery cases | No | Controlled shields/batteries, dumps of `d5fe`, `d60a`, `d61a` far-pointer inventory, `5188`; no scenario scripts. |
| FPU-variant comparison | No | Separate staging of `SCORCH_fpu.exe` and same harness; no harness currently selects variants. |

---

## 6. Missing instrumentation / blockers

1. **PATH is not a blocker:** the built emulator is `/home/pva/ReverseEngineeringLab/tools/dosbox-x/src/dosbox-x` (version 2026.12.01). Invoke it by absolute path; do not rebuild it.
2. **Staging is present:** `/tmp/scorch` contains `SCORCH.EXE`; its SHA-256 matches the original extracted EXE exactly.
3. **Debugger is not started by config:** `debuggerrun = debugger` only selects run mode. T0 used `-break-start`; future runs must do the same unless another entry path is chosen.
4. **Stock controller limitations:** `dosbox_control.py` is a one-shot TCP server, not a client. It supports `PING`/`EXEC` but not protocol `BREAK`; it prints responses but does not save them. The executed T0 used the private `/tmp/opencode/t0/t0_run.py` driver instead.
5. **No game load in autoexec:** the config mounts `C:` and changes to `C:` but does not execute `SCORCH.EXE`. T0 used the command-line `-c 'C:\SCORCH.EXE'`; no config edit was needed.
6. **No scenario driver:** the read-only capture harness exists, but no input macros, measured breakpoints, seed override, CSV writer, or expected-results files exist yet.
7. **`MEMREAD` constraints:** stopped debugger, real mode, hex args, 1..256 bytes per call, conventional RAM below `A0000h`. MCP capture is additionally limited by `DEBUG_ShowMsg()`'s 512-byte buffer, so the harness splits the 500-byte R250 state into 200-byte chunks.
8. **Segment relocation now measured once:** runtime `DS=575B`, `CS=0823`, `SS=66DD`, `IP=2020` at the T0 break. `5f38` is a Ghidra-normalized label; future runs must still read DS/CS rather than hard-code these values.
9. **Call parameter capture unverified:** `4d1e:015a` and `4191:0034` parameter/return register conventions need empirical confirmation before automated capture.
10. **No private results schema:** `REFERENCE_TEST_GAPS.md` asks for `.research-private/` artifacts. T0 evidence currently lives in raw logs under `/tmp/opencode/t0/`; no stable CSV/schema exists yet.

---

## 7. Additions made and remaining work

Done outside Git:

- `/tmp/scorch/SCORCH.EXE` staged from the original extracted EXE; SHA-256 verified identical.
- Private BREAK-capable driver `/tmp/opencode/t0/t0_run.py` used for T0 game launch and break.
- Private attach helper `/tmp/opencode/t0/t0_attach.py` used for read-only register/memory checks.
- Logs saved under `/tmp/opencode/t0/`.
- Read-only capture harness `/tmp/opencode/capture_harness.py`, validated by `/tmp/opencode/capture_test_spawn.py`; artifacts under `/tmp/opencode/capture/validation-spawn/`.
- Stage B experiment plan `/tmp/opencode/capture/EXPERIMENT_PLAN.md` and RNG call-site inventory `/tmp/opencode/capture/rng_call_sites.txt`.

Still needed before gameplay reference values can be trusted:

- Add a deterministic seed override and input macros as debugger/scenario artifacts, not as changes to gameplay code.
- Add a stable private results schema under `.research-private/` for `rng_seed_vectors.csv`, trajectory samples, and damage/shield tables. The current T0 logs are raw protocol traces, not that schema.
- Keep `dosbox-x-t0.conf` unchanged. Its only existing infrastructure change (`mcp_server = 58991`) is already correct for the control server; changing the port would require a new config and is not proposed.
- Do not create another DOSBox-X build and do not modify the original EXE or Ghidra project.

No gameplay constants were tuned or changed. The measured T0 memory values recorded in §3.4 are raw observations only, not tuned Linux values.

---

## 8. Stage A/B status — private capture harness and experiment plan

Stage A is complete outside Git. `/tmp/opencode/capture_harness.py` sends only
`PING`, `BREAK`, `RUN`, `EV`, and `MEMREAD`; it records timestamped requests,
responses, events, and errors, captures `CS DS SS ES IP` before every dump,
splits large reads into 200-byte MCP-safe chunks, writes binary dumps separate
from text logs, supports reconnect, and shuts down cleanly. The 200-byte cap is
stricter than `MEMREAD`'s 256-byte limit because `DEBUG_ShowMsg()` uses a
512-byte stack buffer (`debug_gui.cpp:739`), which truncates a 256-byte HEX
response. Validation command:

```bash
python3 /tmp/opencode/capture_test_spawn.py
```

Validation artifacts are in `/tmp/opencode/capture/validation-spawn/`; details
are in `/tmp/opencode/capture/HARNESS_README.md`.

Stage B is a plan, not measurement. `/tmp/opencode/capture/EXPERIMENT_PLAN.md`
records source-confirmed findings that game init calls `FUN_3bf9_0004` once
with `FUN_1000_2150()` (`time(NULL)`), that `FUN_3bf9_048b` has 59 callers and
109 static call instructions in the FPU decompilation index, and that no seed
key exists in `SCORCH.BAK` or the manual. It also documents DOSBox-X
`AUTOTYPE`/`ADDKEY` input mechanisms, the proposed breakpoint map, observation
addresses, scenario matrix, and stop conditions. No seed override, guest-memory
write, breakpoint capture, input macro, scenario config, or CSV results schema
was implemented in this stage.
