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
    # For unknown/ambiguous status the caller identity must not be asserted.
    caller = {
        "match_status": caller_status,
        "raw_return_static": "1967:00f2",
    }
    if caller_status == "exact":
        caller["matched_callsite_static"] = matched_callsite
        caller["caller_function"] = caller_fn
    elif caller_status in {"ambiguous", "unknown"}:
        # diagnostics only; no single confirmed caller identity
        caller["matches"] = []
    return make_event(
        run_id="run_test",
        seq=seq,
        bp_id="rng_wrapper",
        expected_static="3bf9:048b",
        expected_runtime_seg=0x341C,
        expected_runtime_off=0x048B,
        hit_regs=_sample_regs(),
        gate={"csip_match": True, "bytes_match": False, "ds_match": True, "load_seg_match": True},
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
        # limit: must reject before creating a ghost sequence
        try:
            logger.next_seq()
            assert False, "expected limit error"
        except RuntimeError as e:
            assert "event limit reached" in str(e)
        assert logger.seq == 2
        assert logger.events_written == 2


def test_logger_rejects_existing_file_and_runid_seq_mismatch() -> None:
    with tempfile.TemporaryDirectory() as td:
        out = Path(td) / "events.jsonl"
        logger = S2EventLogger(run_id="run_test", out_path=out, max_events=10)
        logger.log_event(_sample_event(seq=logger.next_seq()))
        logger.close()
        # reopening existing file must fail (no silent append / run_id reuse)
        try:
            S2EventLogger(run_id="run_test", out_path=out, max_events=10)
            assert False, "expected existing file rejection"
        except RuntimeError as e:
            assert "refusing to append" in str(e)

        out2 = Path(td) / "events2.jsonl"
        logger2 = S2EventLogger(run_id="run_test", out_path=out2, max_events=10)
        bad = _sample_event(seq=logger2.next_seq())
        bad["run_id"] = "other"
        try:
            logger2.log_event(bad)
            assert False, "expected run_id mismatch"
        except ValueError as e:
            assert "run_id" in str(e)
        # seq was reserved then rolled back by validation/write failure path? for validation it should not advance written count
        assert logger2.events_written == 0
        # duplicate seq/write-order mismatch
        ok_seq = logger2.next_seq()
        logger2.log_event(_sample_event(seq=ok_seq))
        try:
            logger2.log_event(_sample_event(seq=ok_seq))  # seq reused
            assert False, "expected seq mismatch"
        except ValueError as e:
            assert "seq" in str(e)


def test_logger_partial_write_rollback_restores_file() -> None:
    with tempfile.TemporaryDirectory() as td:
        out = Path(td) / "events.jsonl"
        logger = S2EventLogger(run_id="run_test", out_path=out, max_events=10)
        logger.log_event(_sample_event(seq=logger.next_seq()))
        before = out.read_bytes()
        real_open = Path.open

        class PartialWriter:
            def __init__(self, f):
                self.f = f
            def write(self, s):
                # write a partial fragment then fail
                n = self.f.write(s[:10])
                self.f.flush()
                raise OSError("disk full mid-write")
            def flush(self):
                return self.f.flush()
            def __enter__(self):
                self.f.__enter__()
                return self
            def __exit__(self, exc_type, exc, tb):
                return self.f.__exit__(exc_type, exc, tb)

        def fake_open(self, mode="r", *a, **k):
            f = real_open(self, mode, *a, **k)
            if self == out and "a" in mode:
                return PartialWriter(f)
            return f

        Path.open = fake_open  # type: ignore
        try:
            try:
                logger.log_event(_sample_event(seq=logger.next_seq()))
                assert False, "expected OSError"
            except OSError as e:
                assert "disk full" in str(e)
        finally:
            Path.open = real_open  # type: ignore

        after = out.read_bytes()
        assert after == before
        assert logger.events_written == 1
        assert logger.seq == 1
        # next write works and file remains valid JSONL
        logger.log_event(_sample_event(seq=logger.next_seq()))
        lines = out.read_text().strip().splitlines()
        assert len(lines) == 2
        assert [json.loads(l)["seq"] for l in lines] == [1, 2]


def test_logger_failed_rollback_fails_closed() -> None:
    with tempfile.TemporaryDirectory() as td:
        out = Path(td) / "events.jsonl"
        logger = S2EventLogger(run_id="run_test", out_path=out, max_events=10)
        logger.log_event(_sample_event(seq=logger.next_seq()))
        real_open = Path.open
        state = {"partial": False}

        class PartialWriter:
            def __init__(self, f):
                self.f = f
            def write(self, s):
                n = self.f.write(s[:10])
                self.f.flush()
                state["partial"] = True
                raise OSError("disk full mid-write")
            def flush(self):
                return self.f.flush()
            def __enter__(self):
                self.f.__enter__()
                return self
            def __exit__(self, exc_type, exc, tb):
                return self.f.__exit__(exc_type, exc, tb)

        def fake_open(self, mode="r", *a, **k):
            if self == out and "r+b" in mode and state["partial"]:
                raise OSError("truncate failed")
            f = real_open(self, mode, *a, **k)
            if self == out and "a" in mode:
                return PartialWriter(f)
            return f

        Path.open = fake_open  # type: ignore
        try:
            try:
                logger.log_event(_sample_event(seq=logger.next_seq()))
                assert False, "expected fail-closed error"
            except RuntimeError as e:
                msg = str(e)
                assert "fail-closed" in msg
                assert "rollback failed" in msg
        finally:
            Path.open = real_open  # type: ignore

        assert logger._failed_closed is True
        assert logger.closed is True
        assert logger.events_written == 1
        # no further writes allowed
        try:
            logger.log_event(_sample_event(seq=2))
            assert False, "expected fail-closed rejection"
        except RuntimeError as e:
            assert "fail-closed" in str(e) or "logger is closed" in str(e)
        # file contains original valid line plus partial bytes (cannot be trusted/repaired) but logger blocks further appends
        content = out.read_bytes()
        assert content.startswith(b'{"ts_utc"')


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

    # unknown/ambiguous must not claim a single confirmed caller
    for status in ("unknown", "ambiguous"):
        bad2 = _sample_event(seq=1, caller_status=status)
        bad2["caller"]["caller_function"] = "FUN_fake"
        try:
            validate_event(bad2)
            assert False, f"expected {status} caller identity rejection"
        except ValueError:
            pass

    # gate must be complete and expected_runtime_confirmed cannot lie
    bad3 = _sample_event(seq=1)
    del bad3["gate"]["load_seg_match"]
    try:
        validate_event(bad3)
        assert False, "expected missing gate rejection"
    except ValueError as e:
        assert "missing required keys" in str(e)

    bad4 = _sample_event(seq=1)
    bad4["expected_runtime_confirmed"] = True
    bad4["gate"]["bytes_match"] = False
    try:
        validate_event(bad4)
        assert False, "expected expected_runtime_confirmed rejection"
    except ValueError as e:
        assert "cannot be true" in str(e)


def test_runtime_static_conversion_roundtrip() -> None:
    # known S1 anchor
    assert static_to_runtime(0x3BF9, 0x0004, 0x0823) == "341c:0004"
    assert runtime_to_static(0x341C, 0x0004, 0x0823) == "3bf9:0004"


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
        test_logger_rejects_existing_file_and_runid_seq_mismatch,
        test_logger_partial_write_rollback_restores_file,
        test_logger_failed_rollback_fails_closed,
        test_validation_rejects_bad_event,
        test_runtime_static_conversion_roundtrip,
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
