#!/usr/bin/env python3
"""Offline tests for S2 caller attribution + event logger.

No DOSBox-X, no Ghidra MCP, no network.
"""

from __future__ import annotations

import json
import tempfile
from pathlib import Path

from s2_caller_attribution import CallerAttributionMap, attribute_return, runtime_to_static, static_to_runtime
from s2_event_logger import S2EventLogger, make_event, validate_event


def _sample_regs():
    return {
        "CS": 0x341C, "IP": 0x048B, "DS": 0x575B, "ES": 0x66CD,
        "SS": 0x66CD, "SP": 0x27D2, "BP": 0x27E6,
        "SI": 0x0001, "DI": 0xCA5E, "AX": 0x0001, "BX": 0x0150, "CX": 0x0000, "DX": 0xAE94,
    }


def _sample_event(seq=1, caller_status="unknown", matched_callsite=None, caller_fn=None):
    caller = {
        "match_status": caller_status,
        "raw_return_static": "1967:00f2",
        "matched_callsite_static": matched_callsite,
        "caller_function": caller_fn,
    }
    return make_event(
        run_id="run_test",
        seq=seq,
        bp_id="rng_wrapper",
        expected_static="3bf9:048b",
        expected_runtime_seg=0x341C,
        expected_runtime_off=0x048B,
        hit_regs=_sample_regs(),
        gate={"csip_match": True, "bytes_match": False, "ds_match": True},
        stack_return={"ret_cs": 0x1967, "ret_ip": 0x00F2, "source": "SS:SP", "len": 4},
        caller=caller,
        rng_state={
            "r250_index": {"seg": 0x575B, "off": 0xEC06, "len": 2, "sha256": "x"},
            "lcg_low": {"seg": 0x575B, "off": 0xC2E6, "len": 2},
            "lcg_high": {"seg": 0x575B, "off": 0xC2E8, "len": 2},
        },
        ts_utc="2026-12-16T00:00:00Z",
        notes="offline test",
    )


def test_exact_match_far_call() -> None:
    m = CallerAttributionMap.load(Path(__file__).with_name("s2_callsite_return_map.json"))
    # first record: static return 2144:00f2, runtime expected 1967:00f2 for load_seg=0x0823
    res = attribute_return(runtime_cs=0x1967, runtime_ip=0x00F2, load_seg=0x0823, attribution_map=m)
    assert res["status"] == "exact"
    assert res["raw_return_runtime"]["seg"] == "0x1967"
    assert res["raw_return_runtime"]["off"] == "0x00f2"
    assert res["raw_return_static"] == "2144:00f2"
    match = res["matches"][0]
    assert match["callsite_static"] == "2144:00ed"
    assert match["caller_entry"] == "2144:00c9"
    assert match["call_type"] == "FAR_PTR16_16"
    assert match["instr_len"] == 5
    assert res["matches"][0]["target_matches_callee"] is True


def test_near_call_logic() -> None:
    # synthetic near-call map: E8 rel16, length 3
    data = {"records": [{
        "caller_entry": "1000:0100", "caller_name": "FUN_test", "callsite_static": "1000:0200",
        "callee_entry": "1000:0300", "ref_type_export": "UNCONDITIONAL_CALL", "opcode": "E8",
        "call_type": "NEAR_REL16", "instr_len": 3, "instr_bytes": "e8fd00", "decode_status": "CONFIRMED",
        "return_static": "1000:0203", "return_runtime_expected_loadseg_0823": "0823:0203",
        "return_status": "EXPECTED_FROM_STATIC_DECODE_ONLY", "return_confidence": "HIGH_STATIC",
        "ambiguous_return": False, "target_matches_callee": True,
    }]}
    m = CallerAttributionMap(data)
    res = m.lookup_by_runtime_return(0x0823, 0x0203, 0x0823)
    assert res.status == "exact"
    assert res.matches[0]["call_type"] == "NEAR_REL16"
    assert res.matches[0]["instr_len"] == 3
    assert res.raw_return_static == "1000:0203"


def test_indirect_call_record_is_unknown_without_unique_target() -> None:
    # indirect FF /2 has known return but callee identity may be ambiguous in general;
    # our matcher returns exact only when map record itself is CONFIRMED and unique.
    # simulate a non-confirmed record to ensure we do not guess.
    data = {"records": [{
        "caller_entry": "2000:0010", "caller_name": "FUN_ind", "callsite_static": "2000:0020",
        "callee_entry": "3bf9:048b", "ref_type_export": "UNCONDITIONAL_CALL", "opcode": "FF/2",
        "call_type": "NEAR_INDIRECT", "instr_len": 2, "instr_bytes": "ff10", "decode_status": "UNKNOWN",
        "decode_reason": "indirect target not proven", "return_static": "2000:0022",
        "return_status": "UNKNOWN", "return_confidence": "UNKNOWN", "ambiguous_return": False,
        "target_matches_callee": None,
    }]}
    m = CallerAttributionMap(data)
    res = m.lookup_by_runtime_return(0x1823, 0x0022, 0x0823)
    assert res.status == "unknown"
    assert res.reason == "matching_record_not_confirmed"
    assert res.raw_return_static == "2000:0022"
    assert len(res.matches) == 1


def test_unknown_return() -> None:
    m = CallerAttributionMap.load(Path(__file__).with_name("s2_callsite_return_map.json"))
    res = m.lookup_by_runtime_return(0x1967, 0xFFFF, 0x0823)
    assert res.status == "unknown"
    assert res.reason == "no_exact_return_match"
    assert res.matches == []
    assert res.raw_return_static is not None


def test_ambiguous_return() -> None:
    rec = {
        "caller_entry": "1000:0100", "caller_name": "A", "callsite_static": "1000:0200",
        "callee_entry": "3bf9:048b", "ref_type_export": "UNCONDITIONAL_CALL", "opcode": "E8",
        "call_type": "NEAR_REL16", "instr_len": 3, "instr_bytes": "e80000", "decode_status": "CONFIRMED",
        "return_static": "1000:0203", "return_status": "EXPECTED_FROM_STATIC_DECODE_ONLY",
        "return_confidence": "HIGH_STATIC", "ambiguous_return": True, "target_matches_callee": True,
    }
    rec2 = dict(rec)
    rec2.update({"caller_entry": "1000:0300", "caller_name": "B", "callsite_static": "1000:0305"})
    m = CallerAttributionMap({"records": [rec, rec2]})
    res = m.lookup_by_runtime_return(0x0823, 0x0203, 0x0823)
    assert res.status == "ambiguous"
    assert res.reason == "multiple_return_matches"
    assert len(res.matches) == 2
    assert res.raw_return_runtime["off"] == "0x0203"


def test_wrong_load_seg() -> None:
    m = CallerAttributionMap.load(Path(__file__).with_name("s2_callsite_return_map.json"))
    # same raw return but wrong load seg => static return differs => unknown
    res = m.lookup_by_runtime_return(0x1967, 0x00F2, 0x0824, )
    assert res.status == "unknown"
    assert res.raw_return_static == "2143:00f2"  # shifted by 1 segment


def test_wrong_cs_or_ip() -> None:
    m = CallerAttributionMap.load(Path(__file__).with_name("s2_callsite_return_map.json"))
    assert m.lookup_by_runtime_return(0x1966, 0x00F2, 0x0823).status == "unknown"  # wrong CS
    assert m.lookup_by_runtime_return(0x1967, 0x00F3, 0x0823).status == "unknown"  # wrong IP


def test_no_caller_assigned_on_unknown_or_ambiguous() -> None:
    m = CallerAttributionMap.load(Path(__file__).with_name("s2_callsite_return_map.json"))
    unk = m.lookup_by_runtime_return(0x0000, 0x0000, 0x0823).to_dict()
    assert unk["status"] == "unknown"
    assert unk["matches"] == []
    # ambiguous synthetic
    data = {"records": [
        {"caller_entry":"1:1","caller_name":"A","callsite_static":"1000:0001","callee_entry":"3bf9:048b","ref_type_export":"UNCONDITIONAL_CALL","opcode":"9A","call_type":"FAR_PTR16_16","instr_len":5,"instr_bytes":"9a00000000","decode_status":"CONFIRMED","return_static":"1000:0006","return_status":"EXPECTED_FROM_STATIC_DECODE_ONLY","return_confidence":"HIGH_STATIC","ambiguous_return":True,"target_matches_callee":True},
        {"caller_entry":"2:2","caller_name":"B","callsite_static":"1000:0002","callee_entry":"3bf9:048b","ref_type_export":"UNCONDITIONAL_CALL","opcode":"9A","call_type":"FAR_PTR16_16","instr_len":5,"instr_bytes":"9a00000000","decode_status":"CONFIRMED","return_static":"1000:0006","return_status":"EXPECTED_FROM_STATIC_DECODE_ONLY","return_confidence":"HIGH_STATIC","ambiguous_return":True,"target_matches_callee":True},
    ]}
    amb = CallerAttributionMap(data).lookup_by_runtime_return(0x0823, 0x0006, 0x0823).to_dict()
    assert amb["status"] == "ambiguous"
    # caller identity must not be collapsed to one
    names = [x["caller_name"] for x in amb["matches"]]
    assert names == ["A", "B"]


def test_raw_return_preserved() -> None:
    m = CallerAttributionMap.load(Path(__file__).with_name("s2_callsite_return_map.json"))
    res = m.lookup_by_runtime_return(0xDEAD, 0xBEEF, 0x0823).to_dict()
    assert res["raw_return_runtime"]["seg"] == "0xdead"
    assert res["raw_return_runtime"]["off"] == "0xbeef"
    assert res["raw_return_runtime"]["seg_int"] == 0xDEAD
    assert res["raw_return_runtime"]["off_int"] == 0xBEEF
    assert res["load_seg"] == "0x0823"


def test_jsonl_and_event_limit() -> None:
    with tempfile.TemporaryDirectory() as td:
        out = Path(td) / "events.jsonl"
        logger = S2EventLogger(run_id="run_test", out_path=out, max_events=2)
        e1 = _sample_event(seq=logger.next_seq(), caller_status="unknown")
        logger.log_event(e1)
        e2 = _sample_event(seq=logger.next_seq(), caller_status="unknown")
        logger.log_event(e2)
        lines = out.read_text(encoding="utf-8").strip().splitlines()
        assert len(lines) == 2
        obj = json.loads(lines[0])
        assert obj["seq"] == 1
        assert obj["run_id"] == "run_test"
        assert obj["caller"]["match_status"] == "unknown"
        # limit: next_seq() advances sequence, but log_event must reject due to limit
        try:
            e3 = _sample_event(seq=logger.next_seq(), caller_status="unknown")
            logger.log_event(e3)
            assert False, "expected limit error"
        except RuntimeError as e:
            assert "event limit reached" in str(e)


def test_validation_rejects_bad_event() -> None:
    bad = _sample_event(seq=1)
    bad["hit"]["CS"] = 70000  # out of range
    try:
        validate_event(bad)
        assert False, "expected validation error"
    except ValueError:
        pass

    # exact status without matched callsite/caller must be rejected
    try:
        _sample_event(seq=1, caller_status="exact", matched_callsite=None, caller_fn=None)
        assert False, "expected exact-match validation error"
    except ValueError as e:
        assert "exact match requires" in str(e)


def test_runtime_static_conversion_roundtrip() -> None:
    # known S1 anchor
    assert static_to_runtime(0x3BF9, 0x0004, 0x0823) == "341c:0004"
    assert runtime_to_static(0x341C, 0x0004, 0x0823) == "3bf9:0004"


# ---- review fixes (M7): "exact" requires a fully usable record --------------------------------
def _real_first_record() -> dict:
    import copy
    m = json.loads(Path(__file__).with_name("s2_callsite_return_map.json").read_text())
    return copy.deepcopy(m["records"][0])


def _lookup_single(rec: dict, expected_callee=None):
    m = CallerAttributionMap({"records": [rec]}, expected_callee=expected_callee)
    rs, ro = rec["return_static"].split(":")
    seg = (0x0823 + int(rs, 16) - 0x1000) & 0xFFFF
    return m.lookup_by_runtime_return(seg, int(ro, 16), 0x0823)


def test_exact_requires_target_matches_callee() -> None:
    assert _lookup_single(_real_first_record()).status == "exact"
    for bad in (False, None):
        rec = _real_first_record(); rec["target_matches_callee"] = bad
        res = _lookup_single(rec)
        assert res.status == "unknown" and res.reason == "target_not_confirmed_as_callee", bad


def test_exact_requires_expected_callee_when_configured() -> None:
    rec = _real_first_record()
    assert _lookup_single(rec, expected_callee="3bf9:048b").status == "exact"
    rec["callee_entry"] = "1111:2222"
    res = _lookup_single(rec, expected_callee="3bf9:048b")
    assert res.status == "unknown" and res.reason == "callee_mismatch"
    rec["callee_entry"] = None
    assert _lookup_single(rec, expected_callee="3bf9:048b").reason == "callee_mismatch"
    # the default loader enforces the wrapper callee on the shipped map (all 104 records still usable)
    m = CallerAttributionMap.load()
    assert m.expected_callee == "3bf9:048b" and m.total_records == 104


def test_flagged_ambiguous_single_record_is_ambiguous() -> None:
    rec = _real_first_record(); rec["ambiguous_return"] = True
    res = _lookup_single(rec)
    assert res.status == "ambiguous" and res.reason == "record_flagged_ambiguous_return"


def test_unconfirmed_return_status_is_unknown() -> None:
    for st in ("UNKNOWN", "UNCONFIRMED", "", None):
        rec = _real_first_record(); rec["return_status"] = st
        res = _lookup_single(rec)
        assert res.status == "unknown" and res.reason == "matching_record_not_confirmed", st
    rec = _real_first_record(); rec["decode_status"] = "UNKNOWN"
    assert _lookup_single(rec).status == "unknown"


def test_record_without_return_static_fails_loudly() -> None:
    for bad in (None, 5, "+123:0000", "0x12:0000", " 123:0000", "1_23:0000", "12345:000"):
        rec = _real_first_record(); rec["return_static"] = bad
        try:
            CallerAttributionMap({"records": [rec]})
            assert False, f"expected ValueError for {bad!r}"
        except ValueError:
            pass
    rec = _real_first_record(); del rec["return_static"]
    try:
        CallerAttributionMap({"records": [rec]}); assert False
    except ValueError:
        pass


def test_shipped_map_is_internally_consistent() -> None:
    data = json.loads(Path(__file__).with_name("s2_callsite_return_map.json").read_text())
    recs = data["records"]
    assert len(recs) == 104
    rets = [r["return_static"] for r in recs]
    assert len(set(rets)) == len(rets), "duplicate return_static"
    for r in recs:
        cs, co = r["callsite_static"].split(":"); rs, ro = r["return_static"].split(":")
        assert cs == rs and int(co, 16) + r["instr_len"] == int(ro, 16)
        assert r["callee_entry"] == "3bf9:048b" and r["target_matches_callee"] is True
    # a wrong load_seg (+-1) must never turn a known return into a DIFFERENT exact caller
    m = CallerAttributionMap.load()
    for r in recs:
        sseg, soff = int(r["return_static"][:4], 16), int(r["return_static"][5:], 16)
        seg = (0x0823 + sseg - 0x1000) & 0xFFFF
        for ls in (0x0822, 0x0824):
            res = m.lookup_by_runtime_return(seg, soff, ls)
            assert not (res.status == "exact" and res.matches[0]["callsite_static"] != r["callsite_static"])
            assert res.status != "exact" or res.matches[0]["callsite_static"] == r["callsite_static"]


def main() -> int:
    tests = [
        test_exact_match_far_call,
        test_near_call_logic,
        test_indirect_call_record_is_unknown_without_unique_target,
        test_unknown_return,
        test_ambiguous_return,
        test_wrong_load_seg,
        test_wrong_cs_or_ip,
        test_no_caller_assigned_on_unknown_or_ambiguous,
        test_raw_return_preserved,
        test_jsonl_and_event_limit,
        test_validation_rejects_bad_event,
        test_runtime_static_conversion_roundtrip,
        test_exact_requires_target_matches_callee,
        test_exact_requires_expected_callee_when_configured,
        test_flagged_ambiguous_single_record_is_ambiguous,
        test_unconfirmed_return_status_is_unknown,
        test_record_without_return_static_fails_loudly,
        test_shipped_map_is_internally_consistent,
    ]
    failures = []
    for t in tests:
        try:
            t()
            print(f"PASS {t.__name__}")
        except Exception as e:
            failures.append((t.__name__, str(e)))
            print(f"FAIL {t.__name__}: {e}")
    print(f"{len(tests)-len(failures)}/{len(tests)} passed")
    return 1 if failures else 0


if __name__ == "__main__":
    raise SystemExit(main())
