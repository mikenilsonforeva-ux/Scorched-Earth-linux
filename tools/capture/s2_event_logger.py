#!/usr/bin/env python3
"""S2 RNG event schema/logger (offline preparation only).

No DOSBox-X, no runtime measurement, no memory/register writes.
This module only defines/validates/serializes event records for a future
read-only S2 pilot.
"""

from __future__ import annotations

import json
from dataclasses import dataclass, field
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

ALLOWED_MATCH_STATUS = {"exact", "ambiguous", "unknown", "not_applicable"}
ALLOWED_BP_IDS = {"rng_init", "post_init_return", "rng_wrapper", "rng_step", "lcg_step", "lcg_reseed", "caller_probe"}
REQUIRED_GATE_KEYS = ("csip_match", "bytes_match", "ds_match", "load_seg_match")


def _now_iso() -> str:
    return datetime.now(timezone.utc).isoformat().replace("+00:00", "Z")


def _is_u16(v: Any) -> bool:
    return isinstance(v, int) and not isinstance(v, bool) and 0 <= v <= 0xFFFF


def _is_u32(v: Any) -> bool:
    return isinstance(v, int) and not isinstance(v, bool) and 0 <= v <= 0xFFFFFFFF


def _require_u16(name: str, v: Any) -> None:
    if not _is_u16(v):
        raise ValueError(f"{name} must be u16 int")


def _require_hex_addr(name: str, v: Any) -> None:
    if not isinstance(v, str) or len(v) != 9 or v[4] != ":":
        raise ValueError(f"{name} must be HHHH:HHHH")
    int(v[:4], 16)
    int(v[5:], 16)


def _validate_regs(regs: dict[str, Any]) -> None:
    required = ["CS", "IP", "DS", "ES", "SS", "SP", "BP", "SI", "DI", "AX", "BX", "CX", "DX"]
    for k in required:
        if k not in regs:
            raise ValueError(f"regs missing {k}")
        _require_u16(f"regs.{k}", regs[k])


def _validate_gate(gate: dict[str, Any]) -> None:
    missing = [k for k in REQUIRED_GATE_KEYS if k not in gate]
    if missing:
        raise ValueError(f"gate missing required keys: {missing}")
    for k in REQUIRED_GATE_KEYS:
        if not isinstance(gate[k], bool):
            raise ValueError(f"gate.{k} must be bool")
    # no unknown gate keys that could mask meaning? allow extras except required typed.
    for k, v in gate.items():
        if k not in REQUIRED_GATE_KEYS and not isinstance(v, bool):
            # keep simple/strict
            raise ValueError(f"gate.{k} must be bool when present")


def _validate_stack_return(sr: dict[str, Any]) -> None:
    for k in ("ret_cs", "ret_ip"):
        if k in sr:
            _require_u16(f"stack_return.{k}", sr[k])
    if "source" in sr and not isinstance(sr["source"], str):
        raise ValueError("stack_return.source must be str")
    if "len" in sr and (not isinstance(sr["len"], int) or sr["len"] < 0):
        raise ValueError("stack_return.len must be non-negative int")


def _validate_caller(caller: dict[str, Any]) -> None:
    status = caller.get("match_status")
    if status not in ALLOWED_MATCH_STATUS:
        raise ValueError(f"caller.match_status invalid: {status}")
    if status == "exact":
        # exact requires an explicit matched callsite/caller identity
        if not caller.get("matched_callsite_static"):
            raise ValueError("exact match requires matched_callsite_static")
        if not caller.get("caller_function"):
            raise ValueError("exact match requires caller_function")
    if status in {"ambiguous", "unknown"}:
        # must not assert a single confirmed caller identity
        if caller.get("caller_function") is not None:
            raise ValueError(f"{status} caller must not set caller_function")
        if caller.get("matched_callsite_static") is not None:
            raise ValueError(f"{status} caller must not set matched_callsite_static")
        if caller.get("caller_entry") is not None:
            raise ValueError(f"{status} caller must not set caller_entry")
        # diagnostic candidates may exist but must not look like a single selected match
        matches = caller.get("matches")
        if matches is not None:
            if not isinstance(matches, list):
                raise ValueError("caller.matches must be list when present")
    if status == "not_applicable":
        # no confirmed caller
        if caller.get("caller_function") not in (None, "") and caller.get("matched_callsite_static"):
            raise ValueError("not_applicable caller must not assert confirmed caller identity")


def _validate_rng_state(state: dict[str, Any]) -> None:
    # metadata only; values may be absent in prep.
    for name in ("r250_index", "lcg_low", "lcg_high"):
        if name in state:
            v = state[name]
            if not isinstance(v, dict):
                raise ValueError(f"rng_state.{name} must be dict")
            if "seg" in v: _require_u16(f"rng_state.{name}.seg", v["seg"])
            if "off" in v: _require_u16(f"rng_state.{name}.off", v["off"])
            if "len" in v and (not isinstance(v["len"], int) or v["len"] < 0):
                raise ValueError(f"rng_state.{name}.len must be non-negative int")
            if "sha256" in v and not isinstance(v["sha256"], str):
                raise ValueError(f"rng_state.{name}.sha256 must be str")


def validate_event(event: dict[str, Any]) -> None:
    required = ["run_id", "seq", "bp_id", "expected_static", "expected_runtime", "hit", "gate", "caller"]
    for k in required:
        if k not in event:
            raise ValueError(f"missing required field: {k}")
    if not isinstance(event["run_id"], str) or not event["run_id"]:
        raise ValueError("run_id must be non-empty str")
    if not isinstance(event["seq"], int) or event["seq"] < 1:
        raise ValueError("seq must be int >= 1")
    if event["bp_id"] not in ALLOWED_BP_IDS:
        raise ValueError(f"bp_id invalid: {event['bp_id']}")
    _require_hex_addr("expected_static", event["expected_static"])
    er = event["expected_runtime"]
    if not isinstance(er, dict):
        raise ValueError("expected_runtime must be dict")
    _require_u16("expected_runtime.seg", er.get("seg"))
    _require_u16("expected_runtime.off", er.get("off"))
    if not isinstance(event["hit"], dict):
        raise ValueError("hit must be dict")
    _validate_regs(event["hit"])
    if not isinstance(event["gate"], dict):
        raise ValueError("gate must be dict")
    _validate_gate(event["gate"])
    if "gate_detail" in event:
        if not isinstance(event["gate_detail"], dict):
            raise ValueError("gate_detail must be dict")
        for k in REQUIRED_GATE_KEYS:
            if k in event["gate_detail"] and not isinstance(event["gate_detail"][k], bool):
                raise ValueError(f"gate_detail.{k} must be bool")
    if "expected_runtime_confirmed" in event:
        if not isinstance(event["expected_runtime_confirmed"], bool):
            raise ValueError("expected_runtime_confirmed must be bool")
        required_ok = all(event["gate"].get(k) is True for k in REQUIRED_GATE_KEYS)
        if event["expected_runtime_confirmed"] and not required_ok:
            raise ValueError("expected_runtime_confirmed cannot be true unless all required gates pass")
        # also disallow false-positive confirmation via mismatch between gate/gate_detail
        if "gate_detail" in event:
            detail_ok = all(event["gate_detail"].get(k) is True for k in REQUIRED_GATE_KEYS)
            if event["expected_runtime_confirmed"] and not detail_ok:
                raise ValueError("expected_runtime_confirmed cannot be true unless gate_detail required gates pass")
    if "stack_return" in event:
        if not isinstance(event["stack_return"], dict):
            raise ValueError("stack_return must be dict")
        _validate_stack_return(event["stack_return"])
    if not isinstance(event["caller"], dict):
        raise ValueError("caller must be dict")
    _validate_caller(event["caller"])
    if "rng_state" in event:
        if not isinstance(event["rng_state"], dict):
            raise ValueError("rng_state must be dict")
        _validate_rng_state(event["rng_state"])
    if "ts_utc" in event and not isinstance(event["ts_utc"], str):
        raise ValueError("ts_utc must be str")


def make_event(
    *,
    run_id: str,
    seq: int,
    bp_id: str,
    expected_static: str,
    expected_runtime_seg: int,
    expected_runtime_off: int,
    hit_regs: dict[str, int],
    gate: dict[str, bool],
    caller: dict[str, Any],
    stack_return: dict[str, Any] | None = None,
    rng_state: dict[str, Any] | None = None,
    ts_utc: str | None = None,
    notes: str | None = None,
) -> dict[str, Any]:
    event: dict[str, Any] = {
        "ts_utc": ts_utc or _now_iso(),
        "run_id": run_id,
        "seq": seq,
        "bp_id": bp_id,
        "expected_static": expected_static.lower(),
        "expected_runtime": {"seg": int(expected_runtime_seg), "off": int(expected_runtime_off)},
        "hit": dict(hit_regs),
        "gate": dict(gate),
        "caller": dict(caller),
    }
    if stack_return is not None:
        event["stack_return"] = dict(stack_return)
    if rng_state is not None:
        event["rng_state"] = dict(rng_state)
    if notes is not None:
        event["notes"] = notes
    validate_event(event)
    return event


@dataclass
class S2EventLogger:
    run_id: str
    out_path: Path
    max_events: int = 10000
    seq: int = 0
    _closed: bool = False
    _failed_closed: bool = False
    events_written: int = 0
    allow_append_existing_empty: bool = False

    def __post_init__(self) -> None:
        if not self.run_id:
            raise ValueError("run_id required")
        if not isinstance(self.max_events, int) or self.max_events < 1:
            raise ValueError("max_events must be >= 1")
        self.out_path = Path(self.out_path)
        self.out_path.parent.mkdir(parents=True, exist_ok=True)
        # Safety: never silently append to an existing file (prevents mixed run_id/seq reuse).
        if self.out_path.exists():
            size = self.out_path.stat().st_size
            if size > 0 or not self.allow_append_existing_empty:
                raise RuntimeError(f"refusing to append to existing event file: {self.out_path}")
        # Create/truncate file only after validation to establish ownership for this run.
        with self.out_path.open("w", encoding="utf-8"):
            pass

    def next_seq(self) -> int:
        next_seq = self.seq + 1
        if self.events_written + 1 > self.max_events:
            raise RuntimeError(f"event limit reached: {self.max_events}")
        self.seq = next_seq
        return self.seq

    def log_event(self, event: dict[str, Any]) -> dict[str, Any]:
        if self._closed:
            raise RuntimeError("logger is closed")
        if self._failed_closed:
            raise RuntimeError("logger is fail-closed after write/rollback failure")
        if self.events_written >= self.max_events:
            raise RuntimeError(f"event limit reached: {self.max_events}")
        reserved_seq = self.seq
        original_size = self.out_path.stat().st_size if self.out_path.exists() else 0
        try:
            # enforce run_id/seq consistency before any write
            if event.get("run_id") != self.run_id:
                raise ValueError("event.run_id does not match logger.run_id")
            if event.get("seq") != self.seq:
                raise ValueError("event.seq does not match logger sequence; call next_seq() and pass seq")
            if event.get("seq") != self.events_written + 1:
                raise ValueError("event.seq must equal events_written+1")
            validate_event(event)
            line = json.dumps(event, ensure_ascii=False, separators=(",", ":")) + "\n"
            # Write only after full validation; protect against partial writes.
            with self.out_path.open("a", encoding="utf-8") as f:
                f.write(line)
                f.flush()
        except Exception as e:
            # seq was already advanced by next_seq(); keep it consistent with events_written.
            if self.seq == reserved_seq and reserved_seq == self.events_written + 1:
                self.seq = self.events_written
            # Attempt to roll back partial bytes. If rollback fails, fail closed.
            try:
                current_size = self.out_path.stat().st_size if self.out_path.exists() else 0
                if current_size != original_size:
                    with self.out_path.open("r+b") as f:
                        f.truncate(original_size)
                        f.flush()
            except Exception as rollback_err:
                self._failed_closed = True
                self._closed = True
                raise RuntimeError(
                    f"event write failed and rollback failed; logger is fail-closed: write={e!r}; rollback={rollback_err!r}"
                ) from e
            raise
        self.events_written += 1
        return event

    def close(self) -> None:
        self._closed = True

    @property
    def closed(self) -> bool:
        return self._closed
