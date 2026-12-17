#!/usr/bin/env python3
"""S2 P0 pilot runner (OFFLINE/MOCK ONLY in this task).

Architecture for a future read-only DOSBox-X MCP pilot that combines:
- capture_harness-like read-only MCP primitives (injected client)
- caller attribution (s2_caller_attribution)
- JSONL event logging (s2_event_logger)

HARD SAFETY:
- No real DOSBox-X/MCP connection is performed by this module.
- No memory/register write commands are issued.
- On any mandatory gate mismatch: stop, log error event, do not auto-fix.
- EXPECTED runtime addresses are not treated as confirmed until hit+bytes+gates pass.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
import time
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Protocol

from s2_caller_attribution import CallerAttributionMap, attribute_return, runtime_to_static
from s2_event_logger import S2EventLogger, make_event

DEFAULT_EXE_SHA256 = "05e4a11643ec7055b1c811531a73c5b4f5c67c463612f3e4910e557301c3179f"
DEFAULT_LOAD_SEG = 0x0823
DATA_SEG_STATIC = 0x5F38
R250_STATE_OFF = 0xEA12
R250_STATE_LEN = 500
R250_INDEX_OFF = 0xEC06
LCG_LOW_OFF = 0xC2E6
LCG_HIGH_OFF = 0xC2E8

MEMREAD_MAX = 256  # same cap as capture_harness.MEMREAD_MAX
REG_NAMES = frozenset({"CS", "IP", "DS", "ES", "SS", "SP", "BP", "SI", "DI", "AX", "BX", "CX", "DX"})

# Strict allowlist (NOT a blacklist): anything not matching one of these full-line
# patterns is rejected, so unknown, mixed-case, padded or chained write commands
# (SM/SR/E/A/FILL/POKE/..., "BP 1:2; SR ...") can never reach the client.
_BP_RE = re.compile(r"^BP [0-9A-F]{4}:[0-9A-F]{4}$")
_MEMREAD_RE = re.compile(r"^MEMREAD ([0-9A-F]{4}):([0-9A-F]{4}) ([0-9A-F]{1,3})$")
_EV_RE = re.compile(r"^EV [A-Z]{2}( [A-Z]{2})*$")
_FIXED_CMDS = frozenset({"BPLIST", "RUN", "QUIT"})


def check_exec_command(command: Any) -> str:
    """Return the normalised command if it is on the read-only allowlist, else raise SafetyViolation."""
    if not isinstance(command, str):
        raise SafetyViolation(f"command must be str: {command!r}")
    if len(command) > 80 or not command.isascii() or not command.isprintable():
        raise SafetyViolation(f"command contains forbidden characters/length: {command!r}")
    norm = command.strip().upper()
    if "  " in norm or ";" in norm:
        raise SafetyViolation(f"command not allowed: {command!r}")
    if norm in _FIXED_CMDS or _BP_RE.match(norm):
        return norm
    m = _MEMREAD_RE.match(norm)
    if m:
        length = int(m.group(3), 16)
        if not 1 <= length <= MEMREAD_MAX:
            raise SafetyViolation(f"MEMREAD length outside 1..{MEMREAD_MAX}: {command!r}")
        return norm
    if _EV_RE.match(norm) and all(n in REG_NAMES for n in norm.split()[1:]):
        return norm
    raise SafetyViolation(f"command not allowed (not on read-only allowlist): {command!r}")


def check_memread_args(seg: Any, off: Any, length: Any) -> None:
    """Same bounds as capture_harness.MCPServer.memread (read-only, real mode, no wrap, < A0000h)."""
    for name, v in (("seg", seg), ("off", off), ("length", length)):
        if not isinstance(v, int) or isinstance(v, bool):
            raise SafetyViolation(f"MEMREAD {name} must be int")
    if not (0 <= seg <= 0xFFFF and 0 <= off <= 0xFFFF):
        raise SafetyViolation("MEMREAD seg/off must be 16-bit")
    if not 1 <= length <= MEMREAD_MAX:
        raise SafetyViolation(f"MEMREAD length {length} outside 1..{MEMREAD_MAX}")
    if off + length > 0x10000:
        raise SafetyViolation("MEMREAD must not cross a 64 KiB segment boundary")
    if seg * 16 + off + length > 0xA0000:
        raise SafetyViolation("MEMREAD must stay below A0000h")


class PilotError(RuntimeError):
    pass


class GateFailure(PilotError):
    pass


class SafetyViolation(PilotError):
    pass


class MCPError(PilotError):
    """Any failure reported by / raised from the (mock) MCP client."""


class MCPClientProtocol(Protocol):
    """Minimal read-only MCP client surface used by the runner.

    Real implementation would be an adapter over capture_harness.MCPServer.
    This task provides only MockMCPClient.
    """

    def ping(self) -> Any: ...
    def break_(self) -> Any: ...
    def run(self) -> Any: ...
    def ev(self, names: list[str]) -> Any: ...
    def memread(self, seg: int, off: int, length: int) -> Any: ...
    def exec(self, command: str) -> Any: ...
    def quit(self) -> Any: ...


@dataclass(frozen=True)
class BreakpointSpec:
    bp_id: str
    static_seg: int
    static_off: int
    expected_runtime_seg: int
    expected_runtime_off: int
    expected_bytes_hex: str
    expected_ds: int
    mode: str
    note: str

    @property
    def static_addr(self) -> str:
        return f"{self.static_seg:04x}:{self.static_off:04x}"

    @property
    def runtime_addr(self) -> str:
        return f"{self.expected_runtime_seg:04x}:{self.expected_runtime_off:04x}"

    @property
    def expected_bytes(self) -> bytes:
        return bytes.fromhex(self.expected_bytes_hex)


def _rt_seg(static_seg: int, load_seg: int) -> int:
    return (load_seg + (static_seg - 0x1000)) & 0xFFFF


def make_default_points(load_seg: int = DEFAULT_LOAD_SEG) -> dict[str, BreakpointSpec]:
    ds = _rt_seg(DATA_SEG_STATIC, load_seg)
    # bytes were statically relocated for load_seg=0x0823 from original EXE SHA256 05e4...
    # They remain EXPECTED until a real BP hit + byte check passes.
    return {
        "rng_init": BreakpointSpec(
            bp_id="rng_init",
            static_seg=0x3BF9, static_off=0x0004,
            expected_runtime_seg=_rt_seg(0x3BF9, load_seg), expected_runtime_off=0x0004,
            expected_bytes_hex="c8040000565739269a5177059acea22308ff76069a901f230859c70606ec000033f6eb0e9aa51f23088bde03db898712",
            expected_ds=ds,
            mode="anchors",
            note="S1-confirmed anchor; still re-gated per run",
        ),
        "post_init_return": BreakpointSpec(
            bp_id="post_init_return",
            static_seg=0x33A1, static_off=0x01E3,
            expected_runtime_seg=_rt_seg(0x33A1, load_seg), expected_runtime_off=0x01E3,
            expected_bytes_hex="5968c42b6804009a0f16230883c4049a",
            expected_ds=ds,
            mode="anchors",
            note="S1-confirmed post-init return anchor",
        ),
        "rng_wrapper": BreakpointSpec(
            bp_id="rng_wrapper",
            static_seg=0x3BF9, static_off=0x048B,
            expected_runtime_seg=_rt_seg(0x3BF9, load_seg), expected_runtime_off=0x048B,
            expected_bytes_hex="558bec568b760639269a5177059acea223080bf675048bc6eb0a0ee8f0fb33d2",
            expected_ds=ds,
            mode="wrapper",
            note="EXPECTED ONLY - not runtime-confirmed; first hit must gate bytes/CS:IP/DS/load_seg",
        ),
        "rng_step": BreakpointSpec(
            bp_id="rng_step",
            static_seg=0x3BF9, static_off=0x0099,
            expected_runtime_seg=_rt_seg(0x3BF9, load_seg), expected_runtime_off=0x0099,
            expected_bytes_hex="558bec39269a5177059acea22308813e06ec93007c08a106ec056dffeb06a106",
            expected_ds=ds,
            mode="r250_step",
            note="EXPECTED ONLY - not runtime-confirmed; first hit must gate bytes/CS:IP/DS/load_seg",
        ),
    }


MODE_TO_BP_IDS = {
    "anchors": ["rng_init", "post_init_return"],
    "wrapper": ["rng_wrapper"],
    "r250_step": ["rng_step"],
}


@dataclass
class PilotConfig:
    exe_path: Path
    out_dir: Path
    run_id: str = "s2_pilot_mock"
    mode: str = "anchors"  # anchors|wrapper|r250_step
    expected_exe_sha256: str = DEFAULT_EXE_SHA256
    expected_load_seg: int = DEFAULT_LOAD_SEG
    expected_mz_ss: int | None = 0x5EBA  # from MZ header (read-only) for this EXE; load_seg gate uses this
    max_events: int = 200
    max_hits_per_bp: int = 50
    max_wall_seconds: float = 30.0
    max_total_hits: int = 200
    require_bytes_match: bool = True
    require_ds_match: bool = True
    require_csip_match: bool = True
    require_load_seg_match: bool = True
    allow_real_connection: bool = False  # MUST remain False in this task
    mock_mode: bool = True

    def __post_init__(self) -> None:
        # Fail closed at construction time, not only when a runner is built.
        self.validate()

    def validate(self) -> None:
        if self.mode not in MODE_TO_BP_IDS:
            raise ValueError(f"unsupported mode: {self.mode}")
        if self.allow_real_connection:
            raise SafetyViolation("real MCP/DOSBox-X connection is forbidden in this task")
        if not self.mock_mode:
            raise SafetyViolation("only mock_mode=True is allowed in this task")
        if self.max_events < 1 or self.max_hits_per_bp < 1 or self.max_total_hits < 1:
            raise ValueError("limits must be >= 1")
        if self.max_wall_seconds <= 0:
            raise ValueError("max_wall_seconds must be > 0")
        if not re.fullmatch(r"[0-9a-fA-F]{64}", self.expected_exe_sha256 or ""):
            raise ValueError("expected_exe_sha256 must be 64 hex chars")
        for flag in ("require_bytes_match", "require_ds_match", "require_csip_match", "require_load_seg_match"):
            if getattr(self, flag) is not True:
                raise SafetyViolation(f"{flag} must stay True: gates cannot be disabled in this task")
        for name in ("expected_load_seg", "expected_mz_ss"):
            v = getattr(self, name)
            if v is not None and not (isinstance(v, int) and 0 <= v <= 0xFFFF):
                raise ValueError(f"{name} must be u16")


@dataclass
class MockResponse:
    ok: bool
    lines: list[str] = field(default_factory=list)
    joined: str = ""
    command: str = ""
    payload: str = ""


class MockMCPClient:
    """Scripted offline mock. No sockets, no DOSBox-X.

    A queued response that is an Exception instance is RAISED (simulates an MCP/transport error).
    """

    def __init__(self, responses: dict[str, list[Any]] | None = None):
        self.responses = responses or {}
        self.calls: list[dict[str, Any]] = []
        self.blocked: list[str] = []
        self.connected = False
        self.quit_called = False

    def _next(self, name: str, default: Any = None) -> Any:
        q = self.responses.get(name)
        if q:
            item = q.pop(0)
        elif default is not None:
            item = default
        else:
            raise PilotError(f"mock has no response for {name}")
        if isinstance(item, BaseException):
            raise item
        return item

    def _pop(self, name: str, default: Any = None) -> Any:
        self.calls.append({"method": name})
        return self._next(name, default)

    def ping(self) -> Any:
        return self._pop("ping", MockResponse(ok=True, lines=["PONG"]))

    def break_(self) -> Any:
        return self._pop("break", MockResponse(ok=True, lines=["BREAK"]))

    def run(self) -> Any:
        return self._pop("run", MockResponse(ok=True, lines=["RUN"]))

    def ev(self, names: list[str]) -> Any:
        self.calls.append({"method": "ev", "names": list(names)})
        return self._next("ev")

    def memread(self, seg: int, off: int, length: int) -> Any:
        self.calls.append({"method": "memread", "seg": seg, "off": off, "length": length})
        return self._next("memread")

    def exec(self, command: str) -> Any:
        # Same strict allowlist as the runner: a write-like command never reaches the "server".
        try:
            check_exec_command(command)
        except SafetyViolation:
            self.blocked.append(command)
            raise
        self.calls.append({"method": "exec", "command": command})
        q = self.responses.get("exec")
        if q:
            item = q.pop(0)
            if isinstance(item, BaseException):
                raise item
            return item
        return MockResponse(ok=True, lines=[f"OK {command}"])

    def quit(self) -> Any:
        self.calls.append({"method": "quit"})
        self.quit_called = True
        return self._next("quit", {"ok": True, "exit_code": 0, "mcp_eof": True})


def _sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def _mz_ss(path: Path) -> int:
    b = path.read_bytes()
    if len(b) < 0x40 or b[:2] != b"MZ":
        raise PilotError("not an MZ EXE")
    return int.from_bytes(b[14:16], "little")


def _parse_ev_response(resp: Any) -> dict[str, int]:
    # accept dict directly (mock convenience) or capture_harness-like response
    if isinstance(resp, dict):
        if "regs" in resp and isinstance(resp["regs"], dict):
            return {k.upper(): int(v) for k, v in resp["regs"].items()}
        return {k.upper(): int(v) for k, v in resp.items()}
    lines = getattr(resp, "lines", None) or []
    names: list[str] | None = None
    vals: list[int] | None = None
    for line in lines:
        if line.startswith("EV of '") and "' is:" in line:
            inside = line[len("EV of '"): line.rfind("' is:")]
            names = inside.split()
        elif names is not None and line.strip():
            vals = [int(x, 16) for x in line.strip().split()]
            break
    if not names or vals is None or len(names) != len(vals):
        raise PilotError(f"cannot parse EV response: {resp!r}")
    return dict(zip(names, vals))


def _parse_memread_response(resp: Any, expected_len: int | None = None) -> bytes:
    if isinstance(resp, (bytes, bytearray)):
        data = bytes(resp)
    elif isinstance(resp, dict) and "hex" in resp:
        data = bytes.fromhex(resp["hex"])
    else:
        lines = getattr(resp, "lines", None) or []
        data = b""
        for line in lines:
            if line.startswith("DEBUG: MEMREAD") and "HEX=" in line:
                data = bytes.fromhex(line.split("HEX=")[1].strip())
                break
        else:
            raise PilotError(f"cannot parse MEMREAD response: {resp!r}")
    if expected_len is not None and len(data) != expected_len:
        raise PilotError(f"MEMREAD length mismatch: got {len(data)} expected {expected_len}")
    return data


def _u16_regs(regs: dict[str, int]) -> dict[str, int]:
    out = {}
    for k in ("CS", "IP", "DS", "ES", "SS", "SP", "BP", "SI", "DI", "AX", "BX", "CX", "DX"):
        if k not in regs:
            raise PilotError(f"missing reg {k}")
        v = int(regs[k])
        if not (0 <= v <= 0xFFFF):
            raise PilotError(f"reg {k} out of range: {v}")
        out[k] = v
    return out


@dataclass
class PilotState:
    load_seg: int | None = None
    anchors_confirmed: bool = False
    total_hits: int = 0
    hits_per_bp: dict[str, int] = field(default_factory=dict)
    stopped_reason: str | None = None
    errors: list[str] = field(default_factory=list)


class S2PilotRunner:
    def __init__(
        self,
        config: PilotConfig,
        client: MCPClientProtocol,
        attribution_map: CallerAttributionMap | None = None,
        logger: S2EventLogger | None = None,
        now_fn=time.monotonic,
    ):
        self.config = config
        self.config.validate()
        # mock_mode is only a flag, so the client type is checked too: nothing but the scripted mock is accepted.
        if not isinstance(client, MockMCPClient):
            raise SafetyViolation(f"only MockMCPClient is accepted in this task, got {type(client).__name__}")
        self.client = client
        self._t0: float | None = None
        self.attribution_map = attribution_map or CallerAttributionMap.load()
        self.logger = logger
        self.now_fn = now_fn
        self.state = PilotState()
        self.points = make_default_points(config.expected_load_seg)
        if config.mode not in MODE_TO_BP_IDS:
            raise ValueError("bad mode")
        # Never append to / overwrite existing evidence.
        if logger is not None:
            existing = Path(logger.out_path)
            if existing.exists() and existing.stat().st_size > 0:
                raise SafetyViolation(f"refusing to write into existing evidence file: {existing}")

    @property
    def active_bp_ids(self) -> list[str]:
        return list(MODE_TO_BP_IDS[self.config.mode])

    # ---- guarded client access: every client call goes through these wrappers -------------
    def _forbid_write_exec(self, command: str) -> str:
        return check_exec_command(command)

    def _client_call(self, what: str, fn, *args: Any) -> Any:
        """Run a client call; any client error becomes MCPError and is recorded (SafetyViolation passes through)."""
        self.config.validate()  # config may have been mutated after construction: re-check before every client call
        try:
            return fn(*args)
        except SafetyViolation:
            raise
        except Exception as e:  # noqa: BLE001 - transport/protocol errors of any kind
            msg = f"MCP error during {what}: {e}"
            self.state.stopped_reason = "mcp_error"
            self.state.errors.append(msg)
            raise MCPError(msg) from e

    def _exec(self, command: str) -> Any:
        norm = check_exec_command(command)
        resp = self._client_call(f"exec {norm}", self.client.exec, norm)
        if getattr(resp, "ok", True) is False:
            msg = f"MCP error response for {norm}: {getattr(resp, 'lines', resp)!r}"
            self.state.stopped_reason = "mcp_error"
            self.state.errors.append(msg)
            raise MCPError(msg)
        return resp

    def _memread(self, seg: int, off: int, length: int) -> bytes:
        check_memread_args(seg, off, length)
        resp = self._client_call(f"memread {seg:04X}:{off:04X}", self.client.memread, seg, off, length)
        try:
            return _parse_memread_response(resp, expected_len=length)
        except PilotError as e:
            self.state.stopped_reason = "mcp_error"
            self.state.errors.append(str(e))
            raise MCPError(str(e)) from e

    def _read_regs(self) -> dict[str, int]:
        resp = self._client_call("ev regs", self.client.ev, sorted(REG_NAMES))
        try:
            return _u16_regs(_parse_ev_response(resp))
        except PilotError as e:
            self.state.stopped_reason = "mcp_error"
            self.state.errors.append(str(e))
            raise MCPError(str(e)) from e

    def connect_live_forbidden(self, *args: Any, **kwargs: Any) -> None:
        raise SafetyViolation("live MCP/DOSBox-X connection is disabled in this offline-only task")

    def verify_exe_sha256(self) -> str:
        try:
            actual = _sha256_file(self.config.exe_path)
        except OSError as e:
            raise GateFailure(f"cannot read EXE for SHA-256 gate: {e}") from e
        if actual.lower() != self.config.expected_exe_sha256.lower():
            raise GateFailure(f"EXE SHA256 mismatch: expected {self.config.expected_exe_sha256} got {actual}")
        return actual

    def compute_load_seg(self, regs: dict[str, int]) -> int:
        """load_seg = SS - MZ_SS (no gating here; the gate is evaluated with the other checks)."""
        mz_ss = self.config.expected_mz_ss if self.config.expected_mz_ss is not None else _mz_ss(self.config.exe_path)
        return (regs["SS"] - mz_ss) & 0xFFFF

    def verify_load_seg(self, regs: dict[str, int]) -> int:
        load_seg = self.compute_load_seg(regs)
        if self.config.require_load_seg_match and load_seg != self.config.expected_load_seg:
            raise GateFailure(f"load_seg mismatch: expected 0x{self.config.expected_load_seg:04X} got 0x{load_seg:04X}")
        self.state.load_seg = load_seg
        return load_seg

    def expected_data_seg(self, load_seg: int) -> int:
        return _rt_seg(DATA_SEG_STATIC, load_seg)

    def select_breakpoints(self) -> list[BreakpointSpec]:
        return [self.points[bp_id] for bp_id in self.active_bp_ids]

    def arm_breakpoints(self) -> list[dict[str, Any]]:
        """Issue BP commands through the allowlisted client path (mock only in this task)."""
        if not self.config.mock_mode:
            raise SafetyViolation("arming breakpoints is allowed only in mock_mode in this task")
        armed = []
        for spec in self.select_breakpoints():
            cmd = f"BP {spec.expected_runtime_seg:04X}:{spec.expected_runtime_off:04X}"
            resp = self._exec(cmd)
            armed.append({"bp_id": spec.bp_id, "cmd": cmd, "ok": getattr(resp, "ok", True)})
        return armed

    def _gate_checks(self, spec: BreakpointSpec, regs: dict[str, int], code_bytes: bytes, load_seg: int) -> dict[str, Any]:
        ds_expected = self.expected_data_seg(load_seg)
        return {
            "csip_match": regs["CS"] == spec.expected_runtime_seg and regs["IP"] == spec.expected_runtime_off,
            "bytes_match": code_bytes == spec.expected_bytes,
            "ds_match": regs["DS"] == ds_expected,
            "load_seg_match": load_seg == self.config.expected_load_seg,
        }

    # All four gates are ALWAYS mandatory (PilotConfig.validate() rejects any require_* flag other than True).
    MANDATORY_GATES = ("csip_match", "bytes_match", "ds_match", "load_seg_match")

    def _gate_mandatory_ok(self, checks: dict[str, Any]) -> bool:
        return all(checks.get(k) is True for k in self.MANDATORY_GATES)

    def read_stack_return(self, regs: dict[str, int]) -> dict[str, Any]:
        data = self._memread(regs["SS"], regs["SP"], 4)
        ret_ip = int.from_bytes(data[0:2], "little")
        ret_cs = int.from_bytes(data[2:4], "little")
        return {"ret_cs": ret_cs, "ret_ip": ret_ip, "raw_hex": data.hex(), "source": "SS:SP", "len": 4}

    def read_rng_state_metadata(self, load_seg: int) -> dict[str, Any]:
        ds = self.expected_data_seg(load_seg)
        out: dict[str, Any] = {}
        for name, off, ln in [("r250_index", R250_INDEX_OFF, 2), ("lcg_low", LCG_LOW_OFF, 2), ("lcg_high", LCG_HIGH_OFF, 2)]:
            blob = self._memread(ds, off, ln)
            out[name] = {
                "seg": ds,
                "off": off,
                "len": ln,
                "sha256": hashlib.sha256(blob).hexdigest(),
                "le": int.from_bytes(blob, "little"),
            }
        return out

    def _caller_for_hit(self, spec: BreakpointSpec, regs: dict[str, int], stack_return: dict[str, Any], load_seg: int) -> dict[str, Any]:
        # Anchors are not caller-attributed RNG consumption events.
        if spec.bp_id in {"rng_init", "post_init_return"}:
            return {
                "match_status": "not_applicable",
                "reason": "anchor_not_rng_wrapper_call",
                "raw_return_static": None,
            }
        raw = {"ret_cs": stack_return["ret_cs"], "ret_ip": stack_return["ret_ip"]}
        attr = attribute_return(runtime_cs=raw["ret_cs"], runtime_ip=raw["ret_ip"], load_seg=load_seg, attribution_map=self.attribution_map)
        caller: dict[str, Any] = {
            "match_status": attr["status"],
            "reason": attr["reason"],
            "raw_return_runtime": attr["raw_return_runtime"],
            "raw_return_static": attr["raw_return_static"],
        }
        if attr["status"] == "exact" and attr["matches"]:
            m = attr["matches"][0]
            caller["matched_callsite_static"] = m.get("callsite_static")
            caller["caller_function"] = m.get("caller_name") or m.get("caller_entry")
            caller["caller_entry"] = m.get("caller_entry")
        elif attr["status"] in {"ambiguous", "unknown"}:
            # preserve candidates for diagnostics but do not assign a single caller
            caller["matches"] = attr.get("matches", [])
        return caller

    def _emit_event(self, *, spec: BreakpointSpec, regs: dict[str, int], gate: dict[str, Any], stack_return: dict[str, Any] | None, caller: dict[str, Any], rng_state: dict[str, Any] | None, notes: str) -> dict[str, Any]:
        # seq is only consumed after the event validated, so a rejected event leaves no gap in the sequence
        seq = self.state.total_hits if self.logger is None else self.logger.seq + 1
        event = make_event(
            run_id=self.config.run_id,
            seq=seq,
            bp_id=spec.bp_id,
            expected_static=spec.static_addr,
            expected_runtime_seg=spec.expected_runtime_seg,
            expected_runtime_off=spec.expected_runtime_off,
            hit_regs=regs,
            gate={k: v for k, v in gate.items() if isinstance(v, bool)},  # every boolean gate result, incl. load_seg_match/return_match
            caller=caller,
            stack_return=stack_return,
            rng_state=rng_state,
            notes=notes,
        )
        # attach extra diagnostics (validator ignores unknown keys)
        event["gate_detail"] = gate
        # Scope: THIS hit passed all four mandatory gates (CS:IP, relocated bytes, DS, load_seg) in THIS run.
        # It is not evidence for any other run, and 341C:048B / 341C:0099 stay EXPECTED until such a hit exists.
        event["expected_runtime_confirmed"] = bool(self._gate_mandatory_ok(gate))
        event["confirmation_scope"] = "this_hit_this_run_only"
        if self.logger is not None:
            self.logger.next_seq()
            self.logger.log_event(event)
        return event

    def _window_start(self, start_mono: float | None) -> float:
        """Wall-clock window start: explicit value, else the runner's first observation (NOT reset per hit)."""
        if start_mono is not None:
            return start_mono
        if self._t0 is None:
            self._t0 = self.now_fn()
        return self._t0

    def _check_limits(self, bp_id: str, start_mono: float) -> None:
        def stop(reason: str, msg: str) -> None:
            self.state.stopped_reason = reason
            self.state.errors.append(msg)
            raise GateFailure(msg)
        if self.now_fn() - start_mono > self.config.max_wall_seconds:
            stop("time_limit", f"time limit exceeded: {self.config.max_wall_seconds}s")
        if self.state.total_hits > self.config.max_total_hits:
            stop("total_hit_limit", f"total hit limit exceeded: {self.config.max_total_hits}")
        if self.state.hits_per_bp.get(bp_id, 0) > self.config.max_hits_per_bp:
            stop("per_bp_hit_limit", f"per-bp hit limit exceeded for {bp_id}: {self.config.max_hits_per_bp}")
        if self.logger is not None and self.logger.events_written >= self.config.max_events:
            stop("event_limit", f"event limit exceeded: {self.config.max_events}")

    def _fail_gate(self, spec, regs, checks, caller, stack_return, rng_state, notes) -> None:
        try:
            self._emit_event(spec=spec, regs=regs, gate=checks, stack_return=stack_return, caller=caller, rng_state=rng_state, notes=notes)
        except (RuntimeError, ValueError) as le:  # logging the failure must never mask the gate failure itself
            self.state.errors.append(f"could not log gate-failure event: {le}")
        self.state.stopped_reason = "gate_failure"
        self.state.errors.append(notes)
        raise GateFailure(notes)

    def observe_hit(self, spec: BreakpointSpec, *, regs: dict[str, int], code_bytes: bytes, start_mono: float | None = None) -> dict[str, Any]:
        """Evaluate one observed breakpoint hit. Gates are evaluated BEFORE any attribution is trusted."""
        start_mono = self._window_start(start_mono)
        if spec.bp_id not in self.active_bp_ids:
            raise GateFailure(f"hit at bp {spec.bp_id} which is not armed in mode {self.config.mode}")
        regs = _u16_regs(regs)
        self.state.total_hits += 1
        self.state.hits_per_bp[spec.bp_id] = self.state.hits_per_bp.get(spec.bp_id, 0) + 1
        self._check_limits(spec.bp_id, start_mono)

        load_seg = self.compute_load_seg(regs)
        checks = self._gate_checks(spec, regs, bytes(code_bytes), load_seg)
        if not self._gate_mandatory_ok(checks):
            failed = [k for k, v in checks.items() if not v]
            notes = f"GATE FAILURE: {','.join(failed)}; {spec.note}"
            # Gate failed: no guest reads at possibly-wrong segments and NO caller attribution.
            caller = {"match_status": "not_applicable", "reason": "gate_failed_not_attributed", "raw_return_static": None}
            self._fail_gate(spec, regs, checks, caller, None, None, notes)
        self.state.load_seg = load_seg

        stack_return = self.read_stack_return(regs)
        rng_state = self.read_rng_state_metadata(load_seg)
        caller = self._caller_for_hit(spec, regs, stack_return, load_seg)
        notes = spec.note

        if spec.bp_id == "rng_init":
            ret = self.points["post_init_return"]
            if not (stack_return["ret_cs"] == ret.expected_runtime_seg and stack_return["ret_ip"] == ret.expected_runtime_off):
                checks["return_match"] = False
                self._fail_gate(spec, regs, checks, caller, stack_return, rng_state, "GATE FAILURE: return_match; init stack return mismatch")
            checks["return_match"] = True
            self.state.anchors_confirmed = True
        # post_init_return: there is no stack/return value to verify at this address, so NO return_match
        # entry is written (it used to be set to True without any check). Its confirmation rests on the four gates.

        return self._emit_event(spec=spec, regs=regs, gate=checks, stack_return=stack_return, caller=caller, rng_state=rng_state, notes=notes)

    def process_mock_hit(self, hit: dict[str, Any], start_mono: float | None = None) -> dict[str, Any]:
        """Offline scripted hit processing. `hit` contains regs and the code bytes at CS:IP."""
        bp_id = hit.get("bp_id")
        if bp_id not in self.points:
            raise PilotError(f"unknown bp_id in scripted hit: {bp_id!r}")
        try:
            code = bytes.fromhex(hit["code_hex"])
        except (KeyError, ValueError, TypeError) as e:
            raise PilotError(f"bad code_hex in scripted hit: {e}") from e
        return self.observe_hit(self.points[bp_id], regs=hit["regs"], code_bytes=code, start_mono=start_mono)

    def run_mock_script(self, hits: list[dict[str, Any]]) -> dict[str, Any]:
        """Run a fully offline scripted hit list. No MCP, no DOSBox-X, no sockets.

        The mock QUIT is always issued in `finally`; the original error (if any) is re-raised afterwards.
        """
        start = self._window_start(None)
        results: list[dict[str, Any]] = []
        arm_plan: list[dict[str, Any]] = []
        quit_result: dict[str, Any] | None = None
        try:
            self.verify_exe_sha256()
            arm_plan = self.arm_breakpoints()
            for hit in hits:
                results.append(self.process_mock_hit(hit, start_mono=start))
        except PilotError:
            self.state.stopped_reason = self.state.stopped_reason or "error"
            raise
        finally:
            try:
                quit_result = self.graceful_quit_mock()
            except Exception as qe:  # noqa: BLE001 - never mask the original error
                quit_result = {"status": "quit_failed", "error": f"{type(qe).__name__}: {qe}"}
                self.state.errors.append(f"quit failed: {qe}")
        return {
            "status": "ok",
            "mode": self.config.mode,
            "active_bp_ids": self.active_bp_ids,
            "armed": arm_plan,
            "events": results,
            "stopped_reason": self.state.stopped_reason,
            "total_hits": self.state.total_hits,
            "quit": quit_result,
            "live_runtime_executed": False,
        }

    def run_polling_session(self, max_polls: int) -> dict[str, Any]:
        """Offline mock session over the client surface: arm -> (RUN, BREAK, EV regs, MEMREAD code) ... -> QUIT.

        Follows the Stage C polling pattern (RUN returns at once; BREAK + EV tell where the guest stopped;
        if not at an armed address, resume). Graceful QUIT is ALWAYS attempted in `finally`, also after
        a gate failure, limit, or MCP error. Only the mock client is allowed in this task.
        """
        if not self.config.mock_mode:
            raise SafetyViolation("polling session is mock-only in this task")
        if not isinstance(max_polls, int) or max_polls < 1:
            raise ValueError("max_polls must be >= 1")
        start = self._window_start(None)
        events: list[dict[str, Any]] = []
        error: str | None = None
        quit_result: dict[str, Any] | None = None
        try:
            self.verify_exe_sha256()
            self._client_call("ping", self.client.ping)
            armed = self.arm_breakpoints()
            by_addr = {(sp.expected_runtime_seg, sp.expected_runtime_off): sp for sp in self.select_breakpoints()}
            for _ in range(max_polls):
                if self.now_fn() - start > self.config.max_wall_seconds:
                    self.state.stopped_reason = "time_limit"
                    raise GateFailure(f"time limit exceeded: {self.config.max_wall_seconds}s")
                self._client_call("run", self.client.run)
                self._client_call("break", self.client.break_)
                regs = self._read_regs()
                spec = by_addr.get((regs["CS"], regs["IP"]))
                if spec is None:
                    continue  # stopped somewhere else: not a hit, resume (no gate failure)
                code = self._memread(regs["CS"], regs["IP"], len(spec.expected_bytes))
                events.append(self.observe_hit(spec, regs=regs, code_bytes=code, start_mono=start))
            else:
                self.state.stopped_reason = self.state.stopped_reason or "max_polls"
        except PilotError as e:
            error = f"{type(e).__name__}: {e}"
            self.state.stopped_reason = self.state.stopped_reason or "error"
        finally:
            try:
                quit_result = self.graceful_quit_mock()
            except Exception as qe:  # noqa: BLE001 - report, never mask the original error
                quit_result = {"status": "quit_failed", "error": f"{type(qe).__name__}: {qe}"}
                self.state.errors.append(f"quit failed: {qe}")
        return {
            "status": "ok" if error is None else "error",
            "error": error,
            "mode": self.config.mode,
            "events": events,
            "stopped_reason": self.state.stopped_reason,
            "total_hits": self.state.total_hits,
            "quit": quit_result,
            "live_runtime_executed": False,
        }

    def graceful_quit_mock(self) -> dict[str, Any]:
        """Mock-only shutdown protocol record."""
        if not self.config.mock_mode:
            raise SafetyViolation("quit is only simulated in mock mode in this task")
        resp = self._client_call("quit", self.client.quit)
        return {"status": "quit", "response": resp}


def build_arg_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(description="S2 P0 pilot runner (offline/mock only)")
    p.add_argument("--mode", choices=sorted(MODE_TO_BP_IDS), default="anchors")
    p.add_argument("--exe", default="/home/pva/ReverseEngineeringLab/projects/ScorchedEarth/original/extracted/Scorched Earth/SCORCH.EXE")
    p.add_argument("--out", default="/tmp/opencode/s2_pilot_mock")
    p.add_argument("--run-id", default="s2_pilot_mock")
    p.add_argument("--max-events", type=int, default=200)
    p.add_argument("--max-hits-per-bp", type=int, default=50)
    p.add_argument("--max-wall-seconds", type=float, default=30.0)
    p.add_argument("--mock", action="store_true", default=True, help="Required. Live mode is disabled.")
    p.add_argument("--allow-real-connection", action="store_true", help="Forbidden; will fail.")
    return p


def main(argv: list[str] | None = None) -> int:
    args = build_arg_parser().parse_args(argv)
    if args.allow_real_connection or not args.mock:
        raise SafetyViolation("Only offline --mock mode is allowed; real MCP/DOSBox-X connection is forbidden")
    config = PilotConfig(
        exe_path=Path(args.exe),
        out_dir=Path(args.out),
        run_id=args.run_id,
        mode=args.mode,
        max_events=args.max_events,
        max_hits_per_bp=args.max_hits_per_bp,
        max_wall_seconds=args.max_wall_seconds,
        mock_mode=True,
        allow_real_connection=False,
    )
    # Dry/offline only: do not connect, do not read live MCP. Just validate config/map.
    _ = make_default_points(config.expected_load_seg)
    CallerAttributionMap.load()
    print(json.dumps({
        "status": "offline-ok",
        "mode": config.mode,
        "active_bp_ids": MODE_TO_BP_IDS[config.mode],
        "note": "No DOSBox-X/MCP connection performed. Use mock tests/scripts.",
    }))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
