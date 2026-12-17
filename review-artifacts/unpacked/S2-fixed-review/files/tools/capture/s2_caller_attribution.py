#!/usr/bin/env python3
"""Static caller attribution for S2 RNG wrapper (FUN_3bf9_048b).

Offline-only helper. No DOSBox-X, no memory/register writes, no runtime side effects.
Uses a precomputed callsite->return map (static decode evidence).
"""

from __future__ import annotations

import json
import re
from dataclasses import dataclass
from pathlib import Path
from typing import Any

CALLSITE_MAP_DEFAULT = Path(__file__).with_name("s2_callsite_return_map.json")
# The shipped map lists callers of the RNG wrapper only; load() enforces that callee on every record.
DEFAULT_EXPECTED_CALLEE = "3bf9:048b"
# return_status values that may still produce an "exact" attribution (static decode evidence only).
EXACT_RETURN_STATUSES = frozenset({"EXPECTED_FROM_STATIC_DECODE_ONLY", "CONFIRMED"})
_ADDR_RE = re.compile(r"^[0-9a-fA-F]{4}:[0-9a-fA-F]{4}$")


def _norm_u16(value: int, name: str) -> int:
    if not isinstance(value, int) or isinstance(value, bool):
        raise TypeError(f"{name} must be int")
    if not (0 <= value <= 0xFFFF):
        raise ValueError(f"{name} out of u16 range: {value}")
    return value


def _norm_addr_str(value: str, name: str) -> str:
    if not isinstance(value, str) or not _ADDR_RE.match(value):
        raise ValueError(f"{name} must be formatted as HHHH:HHHH (hex digits only)")
    seg_s, off_s = value.split(":")
    _norm_u16(int(seg_s, 16), f"{name}.seg")
    _norm_u16(int(off_s, 16), f"{name}.off")
    return f"{int(seg_s,16):04x}:{int(off_s,16):04x}"


def runtime_to_static(seg_runtime: int, off_runtime: int, load_seg: int) -> str:
    """Convert runtime seg:off to static seg:off using S1-confirmed formula.

    runtime_seg = load_seg + (static_seg - 0x1000)  => static_seg = runtime_seg - load_seg + 0x1000
    runtime_off = static_off
    """
    seg_runtime = _norm_u16(seg_runtime, "seg_runtime")
    off_runtime = _norm_u16(off_runtime, "off_runtime")
    load_seg = _norm_u16(load_seg, "load_seg")
    static_seg = (seg_runtime - load_seg + 0x1000) & 0xFFFF
    return f"{static_seg:04x}:{off_runtime:04x}"


def static_to_runtime(seg_static: int, off_static: int, load_seg: int) -> str:
    seg_static = _norm_u16(seg_static, "seg_static")
    off_static = _norm_u16(off_static, "off_static")
    load_seg = _norm_u16(load_seg, "load_seg")
    runtime_seg = (load_seg + (seg_static - 0x1000)) & 0xFFFF
    return f"{runtime_seg:04x}:{off_static:04x}"


@dataclass(frozen=True)
class CallerMatch:
    status: str  # exact | ambiguous | unknown
    reason: str
    raw_return_runtime: dict[str, Any]
    raw_return_static: str | None
    load_seg: int | None
    matches: list[dict[str, Any]]

    def to_dict(self) -> dict[str, Any]:
        return {
            "status": self.status,
            "reason": self.reason,
            "raw_return_runtime": self.raw_return_runtime,
            "raw_return_static": self.raw_return_static,
            "load_seg": None if self.load_seg is None else f"0x{self.load_seg:04x}",
            "matches": self.matches,
        }


class CallerAttributionMap:
    def __init__(self, map_data: dict[str, Any], expected_callee: str | None = None):
        """expected_callee: when set, a record whose callee_entry differs can never be "exact"."""
        self.map_data = map_data
        self.expected_callee = _norm_addr_str(expected_callee, "expected_callee") if expected_callee else None
        records = map_data.get("records")
        if not isinstance(records, list):
            raise ValueError("map_data.records must be a list")
        self.records = records
        self._by_static_return: dict[str, list[dict[str, Any]]] = {}
        self._by_runtime_return_expected: dict[str, list[dict[str, Any]]] = {}
        for rec in records:
            self._index_record(rec)

    def _index_record(self, rec: dict[str, Any]) -> None:
        static_ret = rec.get("return_static")
        if not isinstance(static_ret, str):
            # fail loudly: a record that cannot be indexed would silently shrink the attribution map
            raise ValueError(f"map record without a return_static address: {rec.get('callsite_static')!r}")
        static_ret = _norm_addr_str(static_ret, "return_static")
        self._by_static_return.setdefault(static_ret, []).append(rec)
        rt_ret = rec.get("return_runtime_expected_loadseg_0823")
        if isinstance(rt_ret, str):
            rt_ret = _norm_addr_str(rt_ret, "return_runtime_expected_loadseg_0823")
            self._by_runtime_return_expected.setdefault(rt_ret, []).append(rec)

    @classmethod
    def load(cls, path: str | Path = CALLSITE_MAP_DEFAULT, expected_callee: str | None = DEFAULT_EXPECTED_CALLEE) -> "CallerAttributionMap":
        data = json.loads(Path(path).read_text(encoding="utf-8"))
        return cls(data, expected_callee=expected_callee)

    @property
    def total_records(self) -> int:
        return len(self.records)

    def lookup_by_static_return(self, static_return: str) -> list[dict[str, Any]]:
        static_return = _norm_addr_str(static_return, "static_return")
        return list(self._by_static_return.get(static_return, []))

    def lookup_by_runtime_return(self, runtime_seg: int, runtime_off: int, load_seg: int) -> CallerMatch:
        runtime_seg = _norm_u16(runtime_seg, "runtime_seg")
        runtime_off = _norm_u16(runtime_off, "runtime_off")
        load_seg = _norm_u16(load_seg, "load_seg")
        raw = {
            "seg": f"0x{runtime_seg:04x}",
            "off": f"0x{runtime_off:04x}",
            "seg_int": runtime_seg,
            "off_int": runtime_off,
        }
        static_ret = runtime_to_static(runtime_seg, runtime_off, load_seg)
        matches = self.lookup_by_static_return(static_ret)
        return self._match_result(matches, raw=raw, static_ret=static_ret, load_seg=load_seg)

    def _match_result(
        self,
        matches: list[dict[str, Any]],
        *,
        raw: dict[str, Any],
        static_ret: str | None,
        load_seg: int | None,
    ) -> CallerMatch:
        if not matches:
            return CallerMatch(
                status="unknown",
                reason="no_exact_return_match",
                raw_return_runtime=raw,
                raw_return_static=static_ret,
                load_seg=load_seg,
                matches=[],
            )
        # exact only when there is one unique callsite record
        unique_keys = {
            (m.get("callsite_static"), m.get("caller_entry"), m.get("return_static"))
            for m in matches
        }
        if len(matches) == 1 and len(unique_keys) == 1:
            m = matches[0]
            reason = self._not_exact_reason(m)
            if reason == "record_flagged_ambiguous_return":
                return CallerMatch(
                    status="ambiguous",
                    reason=reason,
                    raw_return_runtime=raw,
                    raw_return_static=static_ret,
                    load_seg=load_seg,
                    matches=[self._public_match(m)],
                )
            if reason is not None:
                return CallerMatch(
                    status="unknown",
                    reason=reason,
                    raw_return_runtime=raw,
                    raw_return_static=static_ret,
                    load_seg=load_seg,
                    matches=[self._public_match(m)],
                )
            return CallerMatch(
                status="exact",
                reason="exact_return_match",
                raw_return_runtime=raw,
                raw_return_static=static_ret,
                load_seg=load_seg,
                matches=[self._public_match(m)],
            )
        return CallerMatch(
            status="ambiguous",
            reason="multiple_return_matches",
            raw_return_runtime=raw,
            raw_return_static=static_ret,
            load_seg=load_seg,
            matches=[self._public_match(m) for m in matches],
        )

    def _not_exact_reason(self, m: dict[str, Any]) -> str | None:
        """None only if the single matching record is fully usable as an exact attribution; else why not."""
        if m.get("decode_status") != "CONFIRMED":
            return "matching_record_not_confirmed"  # keeps the pre-existing reason string
        if m.get("return_status") not in EXACT_RETURN_STATUSES:
            return "matching_record_not_confirmed"
        if m.get("ambiguous_return") is True:
            return "record_flagged_ambiguous_return"
        if m.get("target_matches_callee") is not True:
            return "target_not_confirmed_as_callee"
        if self.expected_callee is not None:
            callee = m.get("callee_entry")
            try:
                callee_norm = _norm_addr_str(callee, "callee_entry") if isinstance(callee, str) else None
            except ValueError:
                callee_norm = None
            if callee_norm != self.expected_callee:
                return "callee_mismatch"
        return None

    @staticmethod
    def _public_match(rec: dict[str, Any]) -> dict[str, Any]:
        keep = [
            "caller_entry", "caller_name", "callsite_static", "callsite_linear",
            "callee_entry", "ref_type_export", "opcode", "call_type", "instr_len",
            "instr_bytes", "decode_status", "decode_reason", "return_static",
            "return_runtime_expected_loadseg_0823", "return_status", "return_confidence",
            "ambiguous_return", "target_matches_callee",
        ]
        return {k: rec.get(k) for k in keep if k in rec}


def attribute_return(
    *,
    runtime_cs: int,
    runtime_ip: int,
    load_seg: int,
    map_path: str | Path = CALLSITE_MAP_DEFAULT,
    attribution_map: CallerAttributionMap | None = None,
) -> dict[str, Any]:
    """Attribute a raw runtime return address to a static callsite.

    Returns a dict with status exact|ambiguous|unknown. Never guesses.
    """
    m = attribution_map or CallerAttributionMap.load(map_path)
    result = m.lookup_by_runtime_return(runtime_cs, runtime_ip, load_seg)
    return result.to_dict()
