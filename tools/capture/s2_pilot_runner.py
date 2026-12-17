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

# Strict command allowlist. Any command not explicitly allowed is rejected.
ALLOWED_EXEC_PREFIXES = ("BP ",)
ALLOWED_EXEC_EXACT = {"EV", "BPLIST"}
MEMREAD_MAX = 256  # conservative read-only cap



class PilotError(RuntimeError):
    pass


class GateFailure(PilotError):
    pass


class SafetyViolation(PilotError):
    pass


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
        return self._pop("quit", {"ok": True, "exit_code": 0, "mcp_eof": True})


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


def check_exec_command(command: str) -> str:
    """Strict allowlist for debugger EXEC commands (read-only/control-query subset).

    Anything not explicitly allowed is rejected. This blocks register/memory writes,
    program assembly/editing, and unknown commands.
    """
    if not isinstance(command, str) or not command.strip():
        raise SafetyViolation("empty exec command")
    raw = command.strip()
    upper = raw.upper()
    # Reject obvious separators / multi-command payloads.
    if any(tok in raw for tok in (";", "&", "|", "`", "$(", "\n", "\r")):
        raise SafetyViolation(f"command chaining/metacharacters forbidden: {command!r}")
    if upper in ALLOWED_EXEC_EXACT:
        return raw
    if upper.startswith("BP "):
        # BP <seg>:<off> only
        m = re.fullmatch(r"BP\s+([0-9A-F]{1,4}):([0-9A-F]{1,4})", upper)
        if not m:
            raise SafetyViolation(f"only BP <seg>:<off> is allowed: {command!r}")
        seg = int(m.group(1), 16); off = int(m.group(2), 16)
        if not (0 <= seg <= 0xFFFF and 0 <= off <= 0xFFFF):
            raise SafetyViolation("BP address out of range")
        return f"BP {seg:04X}:{off:04X}"
    # explicit common write/modify commands (defense in depth)
    forbidden = ("SR", "SM", "WR", "SET", "POKE", "FILL", "REG", "A ", "E ", "R ", "M ", "D ", "MW", "FM")
    for pat in forbidden:
        if upper == pat.strip() or upper.startswith(pat):
            raise SafetyViolation(f"write/unsafe command forbidden: {command!r}")
    raise SafetyViolation(f"command not allowed by strict allowlist: {command!r}")


def check_memread_args(seg: int, off: int, length: int) -> tuple[int, int, int]:
    for name, v in (("seg", seg), ("off", off), ("length", length)):
        if not isinstance(v, int) or isinstance(v, bool):
            raise SafetyViolation(f"memread {name} must be int")
    if not (0 <= seg <= 0xFFFF and 0 <= off <= 0xFFFF):
        raise SafetyViolation("memread seg/off out of u16 range")
    if length < 1 or length > MEMREAD_MAX:
        raise SafetyViolation(f"memread length out of allowed range 1..{MEMREAD_MAX}")
    if off + length > 0x10000:
        raise SafetyViolation("memread crosses segment boundary")
    return seg, off, length

@dataclass
class PilotState:
    load_seg: int | None = None
    anchors_confirmed: bool = False
    total_hits: int = 0
    hits_per_bp: dict[str, int] = field(default_factory=dict)
    stopped_reason: str | None = None
    errors: list[str] = field(default_factory=list)
    run_start_mono: float | None = None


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
        # Offline/mock-only: refuse anything except the explicit mock client type.
        if not isinstance(client, MockMCPClient):
            raise SafetyViolation("only MockMCPClient is allowed in this offline/mock-only task")
        self.client = client
        self.attribution_map = attribution_map or CallerAttributionMap.load()
        self.logger = logger
        self.now_fn = now_fn
        self.state = PilotState()
        self.points = make_default_points(config.expected_load_seg)
        self.config.validate()
        if config.mode not in MODE_TO_BP_IDS:
            raise ValueError("bad mode")

    @property
    def active_bp_ids(self) -> list[str]:
        return list(MODE_TO_BP_IDS[self.config.mode])

    def connect_live_forbidden(self, *args: Any, **kwargs: Any) -> None:
        raise SafetyViolation("live MCP/DOSBox-X connection is disabled in this offline-only task")

    def verify_exe_sha256(self) -> str:
        actual = _sha256_file(self.config.exe_path)
        if actual.lower() != self.config.expected_exe_sha256.lower():
            raise GateFailure(f"EXE SHA256 mismatch: expected {self.config.expected_exe_sha256} got {actual}")
        return actual

    def compute_load_seg(self, regs: dict[str, int]) -> tuple[int, int]:
        if self.config.expected_mz_ss is None:
            mz_ss = _mz_ss(self.config.exe_path)
        else:
            mz_ss = self.config.expected_mz_ss
        load_seg = (regs["SS"] - mz_ss) & 0xFFFF
        return load_seg, mz_ss

    def verify_load_seg(self, regs: dict[str, int]) -> int:
        load_seg, _mz_ss = self.compute_load_seg(regs)
        if self.config.require_load_seg_match and load_seg != self.config.expected_load_seg:
            raise GateFailure(f"load_seg mismatch: expected 0x{self.config.expected_load_seg:04X} got 0x{load_seg:04X}")
        self.state.load_seg = load_seg
        return load_seg

    def expected_data_seg(self, load_seg: int) -> int:
        return _rt_seg(DATA_SEG_STATIC, load_seg)

    def select_breakpoints(self) -> list[BreakpointSpec]:
        return [self.points[bp_id] for bp_id in self.active_bp_ids]

    def _response_ok(self, resp: Any) -> bool:
        """Extract explicit ok flag from MockResponse-like object or dict.

        Contract: response must carry explicit ok (bool). Missing/invalid ok is an error.
        This prevents treating malformed/negative responses as success.
        """
        if isinstance(resp, dict):
            if "ok" not in resp:
                raise PilotError(f"response missing required 'ok' field: {resp!r}")
            ok = resp["ok"]
        else:
            if not hasattr(resp, "ok"):
                raise PilotError(f"response missing required 'ok' attribute: {resp!r}")
            ok = getattr(resp, "ok")
        if not isinstance(ok, bool):
            raise PilotError(f"response 'ok' must be bool: {resp!r}")
        return ok

    def arm_breakpoints(self) -> list[dict[str, Any]]:
        """Plan/issue BP commands (mock/offline). Never used against live DOSBox-X here."""
        self.config.validate()
        if not self.config.mock_mode:
            raise SafetyViolation("arming breakpoints is allowed only in mock_mode in this task")
        armed = []
        for spec in self.select_breakpoints():
            cmd = check_exec_command(f"BP {spec.expected_runtime_seg:04X}:{spec.expected_runtime_off:04X}")
            resp = self.client.exec(cmd)
            try:
                ok = self._response_ok(resp)
            except PilotError as e:
                msg = f"BP arm invalid response for {spec.bp_id}: {e}"
                self.state.stopped_reason = "bp_arm_failure"
                self.state.errors.append(msg)
                raise PilotError(msg) from e
            entry = {"bp_id": spec.bp_id, "cmd": cmd, "ok": ok}
            armed.append(entry)
            if ok is not True:
                msg = f"BP arm failed for {spec.bp_id}: {cmd}; response={resp!r}"
                self.state.stopped_reason = "bp_arm_failure"
                self.state.errors.append(msg)
                raise PilotError(msg)
        return armed

    def _gate_checks(self, spec: BreakpointSpec, regs: dict[str, int], code_bytes: bytes, load_seg: int) -> dict[str, Any]:
        # Gates are mandatory and cannot be disabled by config.
        ds_expected = self.expected_data_seg(load_seg)
        checks = {
            "csip_match": regs["CS"] == spec.expected_runtime_seg and regs["IP"] == spec.expected_runtime_off,
            "bytes_match": code_bytes == spec.expected_bytes,
            "ds_match": regs["DS"] == ds_expected,
            "load_seg_match": load_seg == self.config.expected_load_seg,
        }
        return checks

    def _gate_mandatory_ok(self, checks: dict[str, Any]) -> bool:
        need = ["csip_match", "bytes_match", "ds_match", "load_seg_match"]
        return all(checks.get(k) is True for k in need)

    def read_stack_return(self, regs: dict[str, int]) -> dict[str, Any]:
        self.config.validate()
        seg, off, ln = check_memread_args(int(regs["SS"]), int(regs["SP"]), 4)
        resp = self.client.memread(seg, off, ln)
        data = _parse_memread_response(resp, expected_len=4)
        ret_ip = int.from_bytes(data[0:2], "little")
        ret_cs = int.from_bytes(data[2:4], "little")
        return {"ret_cs": ret_cs, "ret_ip": ret_ip, "raw_hex": data.hex(), "source": "SS:SP", "len": 4}

    def read_rng_state_metadata(self, load_seg: int) -> dict[str, Any]:
        self.config.validate()
        ds = self.expected_data_seg(load_seg)
        out: dict[str, Any] = {}
        for name, off, ln in [("r250_index", R250_INDEX_OFF, 2), ("lcg_low", LCG_LOW_OFF, 2), ("lcg_high", LCG_HIGH_OFF, 2)]:
            seg2, off2, ln2 = check_memread_args(ds, off, ln)
            resp = self.client.memread(seg2, off2, ln2)
            blob = _parse_memread_response(resp, expected_len=ln2)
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
        if self.logger is None:
            # still validate/build event for tests
            seq = self.state.total_hits
        else:
            seq = self.logger.next_seq()
        event = make_event(
            run_id=self.config.run_id,
            seq=seq,
            bp_id=spec.bp_id,
            expected_static=spec.static_addr,
            expected_runtime_seg=spec.expected_runtime_seg,
            expected_runtime_off=spec.expected_runtime_off,
            hit_regs=regs,
            gate={k: bool(v) for k, v in gate.items() if k in {"csip_match", "bytes_match", "ds_match", "load_seg_match"}},
            caller=caller,
            stack_return=stack_return,
            rng_state=rng_state,
            notes=notes,
        )
        # attach extra diagnostics (validator ignores unknown keys)
        event["gate_detail"] = dict(gate)
        event["expected_runtime_confirmed"] = bool(self._gate_mandatory_ok(gate))
        # Re-validate after attaching diagnostics: standalone logger safety depends on this.
        from s2_event_logger import validate_event
        validate_event(event)
        if self.logger is not None:
            self.logger.log_event(event)
        return event

    def _ensure_run_start(self, start_mono: float | None = None) -> float:
        # Fixed run start: once set, never reset. Explicit start_mono can only set
        # the anchor on first use (for tests); later calls use the stored anchor so
        # wall-clock boundary cannot be bypassed by omitting/changing start_mono.
        if self.state.run_start_mono is None:
            self.state.run_start_mono = self.now_fn() if start_mono is None else start_mono
        return self.state.run_start_mono

    def _check_limits(self, bp_id: str, start_mono: float, *, next_per_bp: int, next_total: int, next_event: int) -> None:
        # Boundaries: 1 means only first hit/event allowed; N means N allowed, N+1 rejected.
        if self.now_fn() - start_mono > self.config.max_wall_seconds:
            raise GateFailure(f"time limit exceeded: {self.config.max_wall_seconds}s")
        if next_total > self.config.max_total_hits:
            raise GateFailure(f"total hit limit exceeded: {self.config.max_total_hits}")
        if next_per_bp > self.config.max_hits_per_bp:
            raise GateFailure(f"per-bp hit limit exceeded for {bp_id}: {self.config.max_hits_per_bp}")
        if next_event > self.config.max_events:
            raise GateFailure(f"event limit exceeded: {self.config.max_events}")
        # keep logger/runner event cap aligned
        if self.logger is not None and next_event > self.logger.max_events:
            raise GateFailure(f"event limit exceeded: {self.logger.max_events}")

    def observe_hit(self, spec: BreakpointSpec, *, regs: dict[str, int], code_bytes: bytes, start_mono: float | None = None) -> dict[str, Any]:
        """Evaluate one observed breakpoint hit (offline/mock). No DOSBox-X I/O inside."""
        if self.state.stopped_reason is not None:
            raise PilotError(f"runner is stopped ({self.state.stopped_reason}); refusing new events")
        start_mono = self._ensure_run_start(start_mono)
        self.config.validate()  # fail closed even if caller mutates config after construction
        regs = _u16_regs(regs)

        # Preflight limits before mutating counters / reading state / emitting events.
        next_total = self.state.total_hits + 1
        next_per_bp = self.state.hits_per_bp.get(spec.bp_id, 0) + 1
        next_event = (self.logger.events_written + 1) if self.logger is not None else next_total
        try:
            self._check_limits(spec.bp_id, start_mono, next_per_bp=next_per_bp, next_total=next_total, next_event=next_event)
        except GateFailure as e:
            self.state.stopped_reason = "limit_exceeded"
            self.state.errors.append(str(e))
            raise

        # Compute load_seg first but treat mismatch as a gate failure event (no stack/RNG/caller reads).
        load_seg, _mz_ss = self.compute_load_seg(regs)
        checks = self._gate_checks(spec, regs, code_bytes, load_seg)
        if not checks["load_seg_match"]:
            notes = f"GATE FAILURE: load_seg_match; load_seg=0x{load_seg:04X} expected=0x{self.config.expected_load_seg:04X}; {spec.note}"
            event = self._emit_event(spec=spec, regs=regs, gate=checks, stack_return=None, caller={"match_status":"not_applicable","reason":"gate_failed_before_stack_read"}, rng_state=None, notes=notes)
            # Commit counters only after event was emitted/recorded.
            self.state.total_hits = next_total
            self.state.hits_per_bp[spec.bp_id] = next_per_bp
            self.state.stopped_reason = "gate_failure"
            self.state.errors.append(notes)
            raise GateFailure(notes)

        self.state.load_seg = load_seg

        if not self._gate_mandatory_ok(checks):
            failed = [k for k, v in checks.items() if not v]
            notes = f"GATE FAILURE: {','.join(failed)}; {spec.note}"
            # Do NOT read stack/RNG or attribute caller after a failed gate.
            event = self._emit_event(spec=spec, regs=regs, gate=checks, stack_return=None, caller={"match_status":"not_applicable","reason":"gate_failed_before_stack_read"}, rng_state=None, notes=notes)
            self.state.total_hits = next_total
            self.state.hits_per_bp[spec.bp_id] = next_per_bp
            self.state.stopped_reason = "gate_failure"
            self.state.errors.append(notes)
            raise GateFailure(notes)

        # All gates passed: commit counters before reads/logging of success event.
        self.state.total_hits = next_total
        self.state.hits_per_bp[spec.bp_id] = next_per_bp

        stack_return = self.read_stack_return(regs)
        rng_state = self.read_rng_state_metadata(load_seg)
        caller = self._caller_for_hit(spec, regs, stack_return, load_seg)

        notes = spec.note
        # anchor bookkeeping
        if spec.bp_id == "rng_init":
            # extra init return expectation from S1
            if not (stack_return["ret_cs"] == self.points["post_init_return"].expected_runtime_seg and stack_return["ret_ip"] == self.points["post_init_return"].expected_runtime_off):
                checks["return_match"] = False
                notes = "GATE FAILURE: return_match; init stack return mismatch"
                event = self._emit_event(spec=spec, regs=regs, gate=checks, stack_return=stack_return, caller=caller, rng_state=rng_state, notes=notes)
                self.state.stopped_reason = "gate_failure"
                self.state.errors.append(notes)
                raise GateFailure(notes)
            checks["return_match"] = True
            self.state.anchors_confirmed = True
        elif spec.bp_id == "post_init_return":
            checks["return_match"] = True

        event = self._emit_event(spec=spec, regs=regs, gate=checks, stack_return=stack_return, caller=caller, rng_state=rng_state, notes=notes)
        return event

    def process_mock_hit(self, hit: dict[str, Any], start_mono: float | None = None) -> dict[str, Any]:
        """Offline scripted hit processing. `hit` contains regs and memread payloads."""
        bp_id = hit["bp_id"]
        spec = self.points[bp_id]
        regs = hit["regs"]
        code_hex = hit["code_hex"]
        return self.observe_hit(spec, regs=regs, code_bytes=bytes.fromhex(code_hex), start_mono=start_mono)

    def run_mock_script(self, hits: list[dict[str, Any]]) -> dict[str, Any]:
        """Run a fully offline mock script. No MCP, no DOSBox-X, no sockets."""
        start = self._ensure_run_start()
        arm_plan: list[dict[str, Any]] = []
        results: list[dict[str, Any]] = []
        quit_info = None
        run_error: Exception | None = None
        try:
            self.verify_exe_sha256()
            # arm plan only in mock mode
            arm_plan = self.arm_breakpoints()
            for hit in hits:
                bp_id = hit.get("bp_id", "?")
                spec = self.points.get(bp_id)
                if spec is None:
                    raise PilotError(f"unknown bp_id in mock hit: {bp_id}")
                # preflight only (no counter mutation) so failed hit does not consume limits
                next_total = self.state.total_hits + 1
                next_per_bp = self.state.hits_per_bp.get(bp_id, 0) + 1
                next_event = (self.logger.events_written + 1) if self.logger is not None else next_total
                try:
                    self._check_limits(bp_id, start, next_per_bp=next_per_bp, next_total=next_total, next_event=next_event)
                except GateFailure as e:
                    self.state.stopped_reason = "limit_exceeded"
                    self.state.errors.append(str(e))
                    raise
                results.append(self.process_mock_hit(hit, start_mono=start))
        except Exception as e:
            run_error = e
            if self.state.stopped_reason is None:
                self.state.stopped_reason = "error"
            err = str(e)
            if err not in self.state.errors:
                self.state.errors.append(err)
        finally:
            try:
                quit_info = self.graceful_quit_mock()
            except Exception as e:
                msg = f"quit_failed:{e}"
                if msg not in self.state.errors:
                    # graceful_quit_mock already records a detailed QUIT error; keep only if missing.
                    if not any(err.startswith("QUIT ") or err.startswith("quit_failed:") for err in self.state.errors):
                        self.state.errors.append(msg)
                if self.state.stopped_reason is None:
                    self.state.stopped_reason = "quit_failed"

        status = "ok" if (run_error is None and self.state.stopped_reason is None) else "error"
        result = {
            "status": status,
            "mode": self.config.mode,
            "active_bp_ids": self.active_bp_ids,
            "armed": arm_plan,
            "events": results,
            "stopped_reason": self.state.stopped_reason,
            "total_hits": self.state.total_hits,
            "errors": list(self.state.errors),
            "quit": quit_info,
        }
        if run_error is not None:
            raise run_error
        if status != "ok":
            # Quit failure or other stop condition: explicit failure, not masked as ok.
            raise PilotError(f"run failed: {self.state.stopped_reason}; errors={self.state.errors}")
        return result

    def graceful_quit_mock(self) -> dict[str, Any]:
        """Mock-only shutdown protocol record."""
        if not self.config.mock_mode:
            raise SafetyViolation("quit is only simulated in mock mode in this task")
        self.config.validate()
        try:
            resp = self.client.quit()
        except Exception as e:
            msg = f"QUIT transport/call failed (quit_failed): {e}"
            if self.state.stopped_reason is None:
                self.state.stopped_reason = "quit_failed"
            self.state.errors.append(msg)
            raise PilotError(msg) from e
        try:
            ok = self._response_ok(resp)
        except PilotError as e:
            msg = f"QUIT invalid response: {e}"
            if self.state.stopped_reason is None:
                self.state.stopped_reason = "quit_failed"
            self.state.errors.append(msg)
            raise PilotError(msg) from e

        exit_code = None
        if isinstance(resp, dict):
            if "exit_code" not in resp:
                msg = f"QUIT missing required 'exit_code' field: {resp!r}"
                if self.state.stopped_reason is None:
                    self.state.stopped_reason = "quit_failed"
                self.state.errors.append(msg)
                raise PilotError(msg)
            exit_code = resp["exit_code"]
        else:
            if not hasattr(resp, "exit_code"):
                msg = f"QUIT missing required 'exit_code' attribute: {resp!r}"
                if self.state.stopped_reason is None:
                    self.state.stopped_reason = "quit_failed"
                self.state.errors.append(msg)
                raise PilotError(msg)
            exit_code = getattr(resp, "exit_code")

        if not isinstance(exit_code, int) or isinstance(exit_code, bool):
            msg = f"QUIT exit_code must be int: {resp!r}"
            if self.state.stopped_reason is None:
                self.state.stopped_reason = "quit_failed"
            self.state.errors.append(msg)
            raise PilotError(msg)
        if ok is not True:
            msg = f"QUIT reported failure: {resp!r}"
            if self.state.stopped_reason is None:
                self.state.stopped_reason = "quit_failed"
            self.state.errors.append(msg)
            raise PilotError(msg)
        if exit_code != 0:
            msg = f"QUIT non-zero exit_code: {exit_code}; response={resp!r}"
            if self.state.stopped_reason is None:
                self.state.stopped_reason = "quit_failed"
            self.state.errors.append(msg)
            raise PilotError(msg)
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
