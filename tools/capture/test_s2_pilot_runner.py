#!/usr/bin/env python3
"""Offline mock tests for s2_pilot_runner.

No DOSBox-X, no MCP sockets, no live process.
"""

from __future__ import annotations

import json
import tempfile
from pathlib import Path

from s2_caller_attribution import CallerAttributionMap
from s2_event_logger import S2EventLogger
import hashlib

from s2_pilot_runner import (
    DEFAULT_EXE_SHA256,
    GateFailure,
    MockMCPClient,
    MockResponse,
    PilotConfig,
    PilotError,
    S2PilotRunner,
    SafetyViolation,
    check_exec_command,
    check_memread_args,
    make_default_points,
)


EXE_PATH = Path("/home/pva/ReverseEngineeringLab/projects/ScorchedEarth/original/extracted/Scorched Earth/SCORCH.EXE")


def _regs(cs, ip, ds=0x575B, ss=0x66DD, sp=0x27D2):
    return {
        "CS": cs, "IP": ip, "DS": ds, "ES": 0x66CD,
        "SS": ss, "SP": sp, "BP": 0x27E6,
        "SI": 1, "DI": 0xCA5E, "AX": 0, "BX": 0x0150, "CX": 0, "DX": 0xAE94,
    }


def _memread_bytes(b: bytes):
    return MockResponse(ok=True, lines=[f"DEBUG: MEMREAD 0000:0000 LEN={len(b):04X} HEX={b.hex()}"])


def _queue_rng_state(client: MockMCPClient, index=0, lcg_low=1, lcg_high=0):
    # order: r250_index(2), lcg_low(2), lcg_high(2)
    client.responses.setdefault("memread", []).extend([
        _memread_bytes(int(index).to_bytes(2, "little")),
        _memread_bytes(int(lcg_low).to_bytes(2, "little")),
        _memread_bytes(int(lcg_high).to_bytes(2, "little")),
    ])


def _queue_stack_return(client: MockMCPClient, ret_cs, ret_ip):
    client.responses.setdefault("memread", []).insert(0, _memread_bytes(int(ret_ip).to_bytes(2, "little") + int(ret_cs).to_bytes(2, "little")))


def _mk_runner(tmp: Path, mode="anchors", max_events=10, max_hits_per_bp=10, max_total_hits=10, max_wall_seconds=30.0, now_fn=None):
    cfg = PilotConfig(
        exe_path=EXE_PATH,
        out_dir=tmp,
        run_id="t",
        mode=mode,
        max_events=max_events,
        max_hits_per_bp=max_hits_per_bp,
        max_total_hits=max_total_hits,
        max_wall_seconds=max_wall_seconds,
        mock_mode=True,
        allow_real_connection=False,
    )
    logger = S2EventLogger(run_id="t", out_path=tmp / "events.jsonl", max_events=max_events)
    client = MockMCPClient()
    runner = S2PilotRunner(cfg, client, attribution_map=CallerAttributionMap.load(), logger=logger, now_fn=now_fn or (lambda: 0.0))
    return runner, client, logger


def test_successful_init_gate() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="anchors")
        pts = make_default_points()
        init = pts["rng_init"]
        # stack return must point to post_init_return
        _queue_stack_return(client, 0x2BC4, 0x01E3)
        _queue_rng_state(client)
        ev = runner.observe_hit(init, regs=_regs(0x341C, 0x0004), code_bytes=init.expected_bytes)
        assert ev["bp_id"] == "rng_init"
        assert ev["expected_runtime_confirmed"] is True
        assert ev["gate_detail"]["csip_match"] is True
        assert ev["gate_detail"]["bytes_match"] is True
        assert ev["gate_detail"]["ds_match"] is True
        assert ev["gate_detail"]["load_seg_match"] is True
        assert ev["gate_detail"]["return_match"] is True
        assert ev["caller"]["match_status"] == "not_applicable"
        assert runner.state.anchors_confirmed is True


def test_successful_wrapper_gate() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="wrapper")
        pts = make_default_points()
        w = pts["rng_wrapper"]
        # exact caller: static return 2144:00f2 => runtime 1967:00f2 for load_seg 0823
        _queue_stack_return(client, 0x1967, 0x00F2)
        _queue_rng_state(client, index=7, lcg_low=0xF269, lcg_high=0xAE94)
        ev = runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
        assert ev["bp_id"] == "rng_wrapper"
        assert ev["expected_runtime_confirmed"] is True
        assert ev["gate_detail"]["bytes_match"] is True
        assert ev["caller"]["match_status"] in {"exact", "ambiguous", "unknown"}  # will be exact for this map


def test_successful_caller_exact_match() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="wrapper")
        pts = make_default_points()
        w = pts["rng_wrapper"]
        _queue_stack_return(client, 0x1967, 0x00F2)
        _queue_rng_state(client)
        ev = runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
        caller = ev["caller"]
        assert caller["match_status"] == "exact"
        assert caller["matched_callsite_static"] == "2144:00ed"
        assert caller["caller_function"] == "FUN_2144_00c9"
        assert caller["raw_return_runtime"]["seg_int"] == 0x1967
        assert caller["raw_return_runtime"]["off_int"] == 0x00F2


def test_unknown_caller() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="wrapper")
        w = make_default_points()["rng_wrapper"]
        _queue_stack_return(client, 0xDEAD, 0xBEEF)
        _queue_rng_state(client)
        ev = runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
        assert ev["caller"]["match_status"] == "unknown"
        assert ev["caller"]["matches"] == []


def test_ambiguous_caller() -> None:
    # synthetic ambiguous map
    with tempfile.TemporaryDirectory() as td:
        cfg = PilotConfig(exe_path=EXE_PATH, out_dir=Path(td), run_id="t", mode="wrapper", mock_mode=True)
        logger = S2EventLogger(run_id="t", out_path=Path(td)/"events.jsonl", max_events=10)
        client = MockMCPClient()
        rec = {
            "caller_entry":"1000:0100","caller_name":"A","callsite_static":"1000:0200","callee_entry":"3bf9:048b",
            "ref_type_export":"UNCONDITIONAL_CALL","opcode":"9A","call_type":"FAR_PTR16_16","instr_len":5,
            "instr_bytes":"9a8b04f92b","decode_status":"CONFIRMED","return_static":"1000:0205",
            "return_status":"EXPECTED_FROM_STATIC_DECODE_ONLY","return_confidence":"HIGH_STATIC",
            "ambiguous_return":True,"target_matches_callee":True,
        }
        rec2 = dict(rec); rec2.update({"caller_entry":"1000:0300","caller_name":"B","callsite_static":"1000:0305"})
        runner = S2PilotRunner(cfg, client, attribution_map=CallerAttributionMap({"records":[rec,rec2]}), logger=logger, now_fn=lambda:0.0)
        w = make_default_points()["rng_wrapper"]
        _queue_stack_return(client, 0x0823, 0x0205)  # runtime for static 1000:0205 with load_seg 0823
        _queue_rng_state(client)
        ev = runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
        assert ev["caller"]["match_status"] == "ambiguous"
        assert len(ev["caller"]["matches"]) == 2


def test_wrong_cs_ip() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="wrapper")
        w = make_default_points()["rng_wrapper"]
        _queue_stack_return(client, 0x1967, 0x00F2)
        _queue_rng_state(client)
        try:
            runner.observe_hit(w, regs=_regs(0x341C, 0x048C), code_bytes=w.expected_bytes)
            assert False, "expected gate failure"
        except GateFailure as e:
            assert "csip_match" in str(e)
        events = [json.loads(l) for l in (Path(td)/"events.jsonl").read_text().splitlines()]
        assert len(events) == 1
        assert events[0]["expected_runtime_confirmed"] is False


def test_byte_mismatch() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="wrapper")
        w = make_default_points()["rng_wrapper"]
        _queue_stack_return(client, 0x1967, 0x00F2)
        _queue_rng_state(client)
        bad = b"\x90" * len(w.expected_bytes)
        try:
            runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=bad)
            assert False, "expected gate failure"
        except GateFailure as e:
            assert "bytes_match" in str(e)


def test_wrong_ds() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="wrapper")
        w = make_default_points()["rng_wrapper"]
        _queue_stack_return(client, 0x1967, 0x00F2)
        _queue_rng_state(client)
        try:
            runner.observe_hit(w, regs=_regs(0x341C, 0x048B, ds=0x1234), code_bytes=w.expected_bytes)
            assert False, "expected gate failure"
        except GateFailure as e:
            assert "ds_match" in str(e)


def test_wrong_load_seg() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="wrapper")
        w = make_default_points()["rng_wrapper"]
        _queue_stack_return(client, 0x1967, 0x00F2)
        _queue_rng_state(client)
        # wrong SS => wrong load_seg
        bad_regs = _regs(0x341C, 0x048B)
        bad_regs["SS"] = 0x66DE  # shifts load_seg by +1 (real MZ SS 0x5EBA => expected 0x66DD)
        try:
            runner.observe_hit(w, regs=bad_regs, code_bytes=w.expected_bytes)
            assert False, "expected gate failure"
        except GateFailure as e:
            assert "load_seg" in str(e).lower()
        # gate failure event must be written with required fields
        events = [json.loads(l) for l in (Path(td)/"events.jsonl").read_text().splitlines()]
        assert len(events) == 1
        ev = events[0]
        assert ev["gate"]["load_seg_match"] is False
        assert ev["expected_runtime_confirmed"] is False
        assert ev["gate_detail"]["load_seg_match"] is False
        # no stack/RNG reads on load_seg gate failure
        assert not any(c.get("method") == "memread" for c in client.calls)
        assert "stack_return" not in ev
        assert "rng_state" not in ev
        # runner state reflects stop and no new events accepted
        assert runner.state.stopped_reason == "gate_failure"
        assert any("load_seg" in err.lower() for err in runner.state.errors)
        try:
            runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
            assert False, "expected refusal after gate failure"
        except PilotError as e:
            assert "refusing new events" in str(e)
        assert len((Path(td)/"events.jsonl").read_text().splitlines()) == 1


def test_hit_limit_exceeded() -> None:
    # boundary: 1 allows first hit, rejects second (N+1)
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="wrapper", max_hits_per_bp=1, max_total_hits=10, max_events=10)
        w = make_default_points()["rng_wrapper"]
        _queue_stack_return(client, 0x1967, 0x00F2); _queue_rng_state(client)
        ev = runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
        assert ev["seq"] == 1
        assert logger.events_written == 1
        # no more mock memread responses queued: if runner tries to read, it fails
        try:
            runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
            assert False, "expected limit failure"
        except GateFailure as e:
            assert "per-bp hit limit" in str(e)
        assert logger.events_written == 1
        assert runner.state.total_hits == 1
        assert runner.state.hits_per_bp["rng_wrapper"] == 1
        assert runner.state.stopped_reason == "limit_exceeded"
        # rejected hit must not create a gap/extra event; runner is stopped
        _queue_stack_return(client, 0x1967, 0x00F2); _queue_rng_state(client)
        try:
            runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
            assert False, "expected refusal after limit stop"
        except PilotError as e:
            assert "refusing new events" in str(e)
        assert logger.events_written == 1
        assert runner.state.total_hits == 1

    # total hits boundary N=2 allows 2 then rejects 3rd
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="wrapper", max_hits_per_bp=10, max_total_hits=2, max_events=10)
        w = make_default_points()["rng_wrapper"]
        for _ in range(2):
            _queue_stack_return(client, 0x1967, 0x00F2); _queue_rng_state(client)
            runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
        assert logger.events_written == 2
        try:
            runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
            assert False, "expected total hit limit"
        except GateFailure as e:
            assert "total hit limit exceeded" in str(e)
        assert logger.events_written == 2
        assert runner.state.total_hits == 2
        assert runner.state.stopped_reason == "limit_exceeded"


def test_time_limit_exceeded() -> None:
    # boundary: <= limit allowed, > limit rejected
    with tempfile.TemporaryDirectory() as td:
        t = {"v": 0.0}
        def now():
            return t["v"]
        runner, client, logger = _mk_runner(Path(td), mode="wrapper", max_wall_seconds=5.0, now_fn=now)
        w = make_default_points()["rng_wrapper"]
        t["v"] = 5.0
        _queue_stack_return(client, 0x1967, 0x00F2); _queue_rng_state(client)
        ev = runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes, start_mono=0.0)
        assert ev["seq"] == 1
        t["v"] = 5.001
        try:
            runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes, start_mono=0.0)
            assert False, "expected time limit failure"
        except GateFailure as e:
            assert "time limit exceeded" in str(e)
        assert logger.events_written == 1
        assert runner.state.total_hits == 1


def test_wall_clock_limit_persists_without_start_mono() -> None:
    with tempfile.TemporaryDirectory() as td:
        t = {"v": 0.0}
        def now():
            return t["v"]
        runner, client, logger = _mk_runner(Path(td), mode="wrapper", max_wall_seconds=5.0, now_fn=now)
        w = make_default_points()["rng_wrapper"]
        t["v"] = 1.0
        _queue_stack_return(client, 0x1967, 0x00F2); _queue_rng_state(client)
        ev1 = runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)  # sets run start to 1.0
        assert ev1["seq"] == 1
        t["v"] = 4.0
        _queue_stack_return(client, 0x1967, 0x00F2); _queue_rng_state(client)
        ev2 = runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)  # still within 5s of start
        assert ev2["seq"] == 2
        t["v"] = 6.1
        before_calls = len(client.calls)
        try:
            runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)  # must NOT reset timer
            assert False, "expected time limit failure"
        except GateFailure as e:
            assert "time limit exceeded" in str(e)
        assert logger.events_written == 2
        assert runner.state.total_hits == 2
        assert runner.state.stopped_reason == "limit_exceeded"
        # no memread happened for rejected hit
        assert len([c for c in client.calls[before_calls:] if c.get("method") == "memread"]) == 0


def test_mcp_error() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="wrapper")
        w = make_default_points()["rng_wrapper"]
        # make memread fail
        client.responses["memread"] = [RuntimeError("MCP disconnected")]
        try:
            runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
            assert False, "expected mcp error"
        except RuntimeError as e:
            assert "MCP disconnected" in str(e)


def test_graceful_shutdown_protocol_mock() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="anchors")
        client.responses["quit"] = [{"ok": True, "exit_code": 0, "mcp_eof": True, "confirmation": "Quit DOSBox-X warning"}]
        res = runner.graceful_quit_mock()
        assert res["status"] == "quit"
        assert res["response"]["exit_code"] == 0
        assert client.quit_called is True
        assert any(c["method"] == "quit" for c in client.calls)


def test_bp_arm_failure_stops_before_hits() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="wrapper")
        # arm response reports failure
        client.responses["exec"] = [MockResponse(ok=False, lines=["ERR BP"])]
        client.responses["quit"] = [{"ok": True, "exit_code": 0, "mcp_eof": True}]
        w = make_default_points()["rng_wrapper"]
        hits = [{"bp_id":"rng_wrapper", "regs":_regs(0x341C,0x048B), "code_hex": w.expected_bytes.hex()}]
        try:
            runner.run_mock_script(hits)
            assert False, "expected arm failure"
        except PilotError as e:
            assert "BP arm failed" in str(e)
        assert client.quit_called is True
        assert runner.state.stopped_reason == "bp_arm_failure"
        assert logger.events_written == 0
        assert not any(c.get("method") == "memread" for c in client.calls)


def test_quit_failure_is_reported_not_masked() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="anchors")
        # no hits; arm ok, quit fails
        client.responses["exec"] = [MockResponse(ok=True), MockResponse(ok=True)]
        client.responses["quit"] = [RuntimeError("quit failed")]
        try:
            runner.run_mock_script([])
            assert False, "expected quit failure"
        except PilotError as e:
            assert "run failed" in str(e)
        assert client.quit_called is True
        assert runner.state.stopped_reason == "quit_failed"
        assert any("quit_failed" in err for err in runner.state.errors)


def test_bp_arm_failure_dict_ok_false_stops_before_hits() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="wrapper")
        # arm response as dict with explicit ok=False
        client.responses["exec"] = [{"ok": False, "error": "bp rejected"}]
        client.responses["quit"] = [{"ok": True, "exit_code": 0, "mcp_eof": True}]
        w = make_default_points()["rng_wrapper"]
        hits = [{"bp_id":"rng_wrapper", "regs":_regs(0x341C,0x048B), "code_hex": w.expected_bytes.hex()}]
        try:
            runner.run_mock_script(hits)
            assert False, "expected arm failure"
        except PilotError as e:
            assert "BP arm failed" in str(e)
        assert client.quit_called is True
        assert runner.state.stopped_reason == "bp_arm_failure"
        assert any("BP arm failed" in err for err in runner.state.errors)
        assert logger.events_written == 0
        assert not any(c.get("method") == "memread" for c in client.calls)


def test_bp_arm_missing_ok_is_error() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="wrapper")
        client.responses["exec"] = [{"result": "maybe"}]  # missing explicit ok
        client.responses["quit"] = [{"ok": True, "exit_code": 0, "mcp_eof": True}]
        w = make_default_points()["rng_wrapper"]
        hits = [{"bp_id":"rng_wrapper", "regs":_regs(0x341C,0x048B), "code_hex": w.expected_bytes.hex()}]
        try:
            runner.run_mock_script(hits)
            assert False, "expected arm failure"
        except PilotError as e:
            assert "invalid response" in str(e) or "missing required" in str(e)
        assert runner.state.stopped_reason == "bp_arm_failure"
        assert logger.events_written == 0
        assert not any(c.get("method") == "memread" for c in client.calls)


def test_quit_failure_dict_ok_false() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="anchors")
        client.responses["exec"] = [MockResponse(ok=True), MockResponse(ok=True)]
        client.responses["quit"] = [{"ok": False, "exit_code": 0, "mcp_eof": False}]
        try:
            runner.run_mock_script([])
            assert False, "expected quit failure"
        except PilotError as e:
            assert "run failed" in str(e) or "QUIT reported failure" in str(e)
        assert client.quit_called is True
        assert runner.state.stopped_reason == "quit_failed"
        assert any("QUIT reported failure" in err or "quit_failed" in err for err in runner.state.errors)


def test_quit_failure_nonzero_exit_code() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="anchors")
        client.responses["exec"] = [MockResponse(ok=True), MockResponse(ok=True)]
        client.responses["quit"] = [{"ok": True, "exit_code": 1, "mcp_eof": True}]
        try:
            runner.run_mock_script([])
            assert False, "expected quit failure"
        except PilotError as e:
            assert "run failed" in str(e) or "non-zero exit_code" in str(e)
        assert client.quit_called is True
        assert runner.state.stopped_reason == "quit_failed"
        assert any("non-zero exit_code" in err or "quit_failed" in err for err in runner.state.errors)


def test_quit_missing_required_fields_is_error() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="anchors")
        client.responses["exec"] = [MockResponse(ok=True), MockResponse(ok=True)]
        client.responses["quit"] = [{"ok": True}]  # missing exit_code
        try:
            runner.run_mock_script([])
            assert False, "expected quit failure"
        except PilotError as e:
            assert "exit_code" in str(e) or "run failed" in str(e)
        assert runner.state.stopped_reason == "quit_failed"
        assert any("exit_code" in err for err in runner.state.errors)

    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="anchors")
        client.responses["exec"] = [MockResponse(ok=True), MockResponse(ok=True)]
        client.responses["quit"] = [{"exit_code": 0}]  # missing ok
        try:
            runner.run_mock_script([])
            assert False, "expected quit failure"
        except PilotError as e:
            assert "ok" in str(e).lower()
        assert runner.state.stopped_reason == "quit_failed"


def test_quit_successful_response_contract() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="anchors")
        client.responses["exec"] = [MockResponse(ok=True), MockResponse(ok=True)]
        client.responses["quit"] = [{"ok": True, "exit_code": 0, "mcp_eof": True, "confirmation": "Quit DOSBox-X warning"}]
        res = runner.run_mock_script([])
        assert res["status"] == "ok"
        assert res["stopped_reason"] is None
        assert res["quit"]["status"] == "quit"
        assert res["quit"]["response"]["ok"] is True
        assert res["quit"]["response"]["exit_code"] == 0


def test_quit_transport_exception_after_successful_script() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="anchors")
        client.responses["exec"] = [MockResponse(ok=True), MockResponse(ok=True)]
        client.responses["quit"] = [RuntimeError("transport lost")]
        try:
            runner.run_mock_script([])
            assert False, "expected quit failure"
        except PilotError as e:
            msg = str(e)
            assert "run failed" in msg
            assert "quit_failed" in msg
        assert runner.state.stopped_reason == "quit_failed"
        assert any("QUIT transport/call failed" in err for err in runner.state.errors)
        transport_errs = [err for err in runner.state.errors if "transport lost" in err]
        assert len(transport_errs) == 1
        assert transport_errs[0] == "QUIT transport/call failed (quit_failed): transport lost"


def test_quit_transport_exception_after_bp_arm_failure_preserves_primary_reason() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="wrapper")
        client.responses["exec"] = [{"ok": False, "error": "bp rejected"}]
        client.responses["quit"] = [RuntimeError("transport lost during quit")]
        w = make_default_points()["rng_wrapper"]
        hits = [{"bp_id":"rng_wrapper", "regs":_regs(0x341C,0x048B), "code_hex": w.expected_bytes.hex()}]
        try:
            runner.run_mock_script(hits)
            assert False, "expected primary arm failure"
        except PilotError as e:
            assert "BP arm failed" in str(e)
        # primary reason preserved
        assert runner.state.stopped_reason == "bp_arm_failure"
        # quit error also recorded
        assert any("QUIT transport/call failed" in err for err in runner.state.errors)
        assert any("BP arm failed" in err for err in runner.state.errors)
        # no hit processing
        assert logger.events_written == 0
        assert not any(c.get("method") == "memread" for c in client.calls)
        # no pointless duplicate generic quit_failed line when detailed QUIT error exists
        assert sum(1 for err in runner.state.errors if "transport lost during quit" in err) == 1


def test_quit_transport_exception_does_not_mask_primary_script_error() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="wrapper")
        # arm succeeds, then hit processing fails due to missing memread response
        w = make_default_points()["rng_wrapper"]
        client.responses["quit"] = [RuntimeError("quit transport lost")]
        hits = [{"bp_id":"rng_wrapper", "regs":_regs(0x341C,0x048B), "code_hex": w.expected_bytes.hex()}]
        try:
            runner.run_mock_script(hits)
            assert False, "expected primary script error"
        except PilotError as e:
            # primary error is the memread/mock missing response (PilotError from mock)
            assert "mock has no response for memread" in str(e)
        # primary stop reason comes from script error, not quit
        assert runner.state.stopped_reason == "error"
        assert any("mock has no response for memread" in err for err in runner.state.errors)
        assert any("QUIT transport/call failed" in err for err in runner.state.errors)
        assert client.quit_called is True


def test_mock_quit_on_error_and_no_post_error_events() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="wrapper", max_events=10)
        w = make_default_points()["rng_wrapper"]
        _queue_stack_return(client, 0x1967, 0x00F2); _queue_rng_state(client)
        # second hit: force MCP error after counters/logging preconditions pass; use bad memread response
        client.responses["memread"] = [
            _memread_bytes(int(0x00F2).to_bytes(2,"little") + int(0x1967).to_bytes(2,"little")),
            _memread_bytes(int(0).to_bytes(2,"little")),
            _memread_bytes(int(1).to_bytes(2,"little")),
            _memread_bytes(int(0).to_bytes(2,"little")),
            RuntimeError("MCP disconnected"),
        ]
        client.responses["quit"] = [{"ok": True, "exit_code": 0, "mcp_eof": True}]
        hits = [
            {"bp_id":"rng_wrapper", "regs":_regs(0x341C,0x048B), "code_hex": w.expected_bytes.hex()},
            {"bp_id":"rng_wrapper", "regs":_regs(0x341C,0x048B), "code_hex": w.expected_bytes.hex()},
        ]
        try:
            runner.run_mock_script(hits)
            assert False, "expected error"
        except RuntimeError as e:
            assert "MCP disconnected" in str(e)
        assert client.quit_called is True
        # only first event was written; no event after failure
        lines = (Path(td)/"events.jsonl").read_text().strip().splitlines()
        assert len(lines) == 1
        assert json.loads(lines[0])["seq"] == 1
        assert runner.state.stopped_reason == "error"


def test_event_limit_blocks_next_event() -> None:
    # N=1 allows 1 event, blocks 2nd before memread/logging
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="wrapper", max_events=1, max_hits_per_bp=10, max_total_hits=10)
        w = make_default_points()["rng_wrapper"]
        _queue_stack_return(client, 0x1967, 0x00F2); _queue_rng_state(client)
        runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
        assert logger.events_written == 1
        try:
            runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
            assert False, "expected event limit"
        except GateFailure as e:
            assert "event limit exceeded" in str(e)
        assert logger.events_written == 1
        assert not any(c.get("method") == "memread" for c in client.calls[5:])  # no reads for blocked hit


def test_no_write_commands() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="wrapper")
        w = make_default_points()["rng_wrapper"]
        _queue_stack_return(client, 0x1967, 0x00F2); _queue_rng_state(client)
        runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
        forbidden = ("SRM", "SR ", "SREG", "WRITEMEM", "POKE", "FILL", "SET ", "A ", "E ", "R ", "M ", "D ", "SM ", "MW", "FM")
        for call in client.calls:
            if call.get("method") == "exec":
                cmd = call["command"].upper()
                assert not any(cmd.startswith(f) or cmd == f.strip() for f in forbidden), cmd
        # also verify arming uses only BP
        with tempfile.TemporaryDirectory() as td2:
            runner2, client2, _ = _mk_runner(Path(td2), mode="wrapper")
            armed = runner2.arm_breakpoints()
            assert len(armed) == 1
            assert armed[0]["cmd"].startswith("BP ")
            assert all(c["command"].startswith("BP ") for c in client2.calls if c.get("method")=="exec")


def test_exec_allowlist_blocks_write_and_bad_commands() -> None:
    # direct guard checks
    for bad in ["SR AX=1234", "SM 575B:EA12 00", "WRITEMEM", "POKE 0 0", "FILL 0 0 0", "SET", "A 1234:0000", "E 1234:0000", "R AX=1", "M 0", "D 0", "BP 1234:0000;SR AX=1", "BP 1234:0000 && EV"]:
        try:
            check_exec_command(bad)
            assert False, f"expected rejection for {bad}"
        except SafetyViolation:
            pass
    assert check_exec_command("BP 341C:048B") == "BP 341C:048B"
    assert check_exec_command("ev") == "ev"

    # runner/client path: write-like command must not be sent
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _mk_runner(Path(td), mode="wrapper")
        try:
            client.exec("SR AX=1234")
            assert False, "expected safety violation"
        except SafetyViolation:
            pass
        assert client.blocked == ["SR AX=1234"]
        assert not any(c.get("command") == "SR AX=1234" for c in client.calls if c.get("method") == "exec")


def test_memread_validation_before_client() -> None:
    for args in [(-1,0,2), (0,-1,2), (0,0,0), (0,0,9999), (0,0xFFFF,2), ("0",0,2)]:
        try:
            check_memread_args(*args)
            assert False, f"expected rejection for {args}"
        except SafetyViolation:
            pass
    assert check_memread_args(0x575B, 0xEC06, 2) == (0x575B, 0xEC06, 2)

    with tempfile.TemporaryDirectory() as td:
        # runner-initiated invalid read must not hit client
        runner, client, _ = _mk_runner(Path(td), mode="wrapper")
        bad_regs = _regs(0x341C, 0x048B)
        bad_regs["SP"] = 0xFFFF  # 0xFFFF + 4 crosses segment boundary
        try:
            runner.read_stack_return(bad_regs)
            assert False, "expected memread validation failure"
        except SafetyViolation:
            pass
        assert not any(c.get("method") == "memread" for c in client.calls)



def test_gate_failure_prevents_stack_rng_caller_reads() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="wrapper")
        w = make_default_points()["rng_wrapper"]
        # no memread responses queued: any read would fail
        try:
            runner.observe_hit(w, regs=_regs(0x341C, 0x048C), code_bytes=w.expected_bytes)  # bad CS:IP
            assert False, "expected gate failure"
        except GateFailure:
            pass
        assert not any(c.get("method") == "memread" for c in client.calls)
        ev = json.loads((Path(td)/"events.jsonl").read_text().strip())
        assert ev["expected_runtime_confirmed"] is False
        assert "stack_return" not in ev
        assert "rng_state" not in ev
        assert ev["caller"]["match_status"] == "not_applicable"


def test_runner_revalidates_config_before_client_calls() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _mk_runner(Path(td), mode="wrapper")
        # mutate config after construction
        runner.config.require_bytes_match = False
        w = make_default_points()["rng_wrapper"]
        try:
            runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
            assert False, "expected safety violation"
        except SafetyViolation:
            pass
        assert not any(c.get("method") == "memread" for c in client.calls)

    # also blocks mutated limits/unsafe flags before arming
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _mk_runner(Path(td), mode="wrapper")
        runner.config.mock_mode = False
        try:
            runner.arm_breakpoints()
            assert False, "expected safety violation"
        except SafetyViolation:
            pass
        assert not any(c.get("method") == "exec" for c in client.calls)


def test_logger_rejects_bad_events_and_write_failure_rolls_back_seq() -> None:
    from s2_event_logger import S2EventLogger, make_event, validate_event
    def _sample_event(seq=1, caller_status="unknown", matched_callsite=None, caller_fn=None):
        caller = {"match_status": caller_status, "raw_return_static": "1967:00f2"}
        if caller_status == "exact":
            caller["matched_callsite_static"] = matched_callsite
            caller["caller_function"] = caller_fn
        elif caller_status in {"ambiguous", "unknown"}:
            caller["matches"] = []
        return make_event(run_id="t", seq=seq, bp_id="rng_wrapper", expected_static="3bf9:048b",
            expected_runtime_seg=0x341C, expected_runtime_off=0x048B, hit_regs=_regs(0x341C,0x048B),
            gate={"csip_match": True, "bytes_match": False, "ds_match": True, "load_seg_match": True},
            stack_return={"ret_cs":0x1967,"ret_ip":0x00F2,"source":"SS:SP","len":4}, caller=caller,
            ts_utc="2026-12-16T00:00:00Z", notes="offline test")

    with tempfile.TemporaryDirectory() as td:
        out = Path(td) / "events.jsonl"
        logger = S2EventLogger(run_id="t", out_path=out, max_events=10)
        # bad event: missing gate key
        bad = _sample_event(seq=logger.next_seq())
        del bad["gate"]["ds_match"]
        try:
            logger.log_event(bad)
            assert False, "expected validation error"
        except ValueError:
            pass
        assert logger.events_written == 0
        assert logger.seq == 0  # rolled back
        # next write works and uses seq 1 (no gap)
        logger.log_event(_sample_event(seq=logger.next_seq()))
        assert logger.events_written == 1
        assert logger.seq == 1

        # false expected_runtime_confirmed rejected
        bad2 = _sample_event(seq=2)
        bad2["expected_runtime_confirmed"] = True
        bad2["gate"]["bytes_match"] = False
        try:
            validate_event(bad2)
            assert False, "expected rejection"
        except ValueError:
            pass

    # write failure should not advance written count / leave ghost seq
    with tempfile.TemporaryDirectory() as td:
        out = Path(td) / "events.jsonl"
        logger = S2EventLogger(run_id="t", out_path=out, max_events=10)
        seq = logger.next_seq()
        ev = _sample_event(seq=seq)
        real_open = Path.open
        def boom(self, *a, **k):
            if self == out and "a" in a:
                raise OSError("disk full")
            return real_open(self, *a, **k)
        Path.open = boom  # type: ignore
        try:
            try:
                logger.log_event(ev)
                assert False, "expected OSError"
            except OSError:
                pass
        finally:
            Path.open = real_open  # type: ignore
        assert logger.events_written == 0
        assert logger.seq == 0
        # file should contain no event bytes
        assert out.read_text() == ""

def test_no_real_dosbox_connection() -> None:
    # config rejects real connection when validated
    try:
        cfg = PilotConfig(exe_path=EXE_PATH, out_dir=Path("/tmp/x"), allow_real_connection=True, mock_mode=False)
        cfg.validate()
        assert False, "expected safety violation"
    except SafetyViolation:
        pass
    try:
        cfg = PilotConfig(exe_path=EXE_PATH, out_dir=Path("/tmp/x"), allow_real_connection=False, mock_mode=False)
        cfg.validate()
        assert False, "expected safety violation"
    except SafetyViolation:
        pass
    # runner also rejects on construction
    try:
        with tempfile.TemporaryDirectory() as td:
            cfg = PilotConfig.__new__(PilotConfig)
            object.__setattr__(cfg, 'exe_path', EXE_PATH)
            object.__setattr__(cfg, 'out_dir', Path(td))
            object.__setattr__(cfg, 'run_id', 't')
            object.__setattr__(cfg, 'mode', 'anchors')
            object.__setattr__(cfg, 'expected_exe_sha256', DEFAULT_EXE_SHA256)
            object.__setattr__(cfg, 'expected_load_seg', 0x0823)
            object.__setattr__(cfg, 'expected_mz_ss', 0x5EBA)
            object.__setattr__(cfg, 'max_events', 10)
            object.__setattr__(cfg, 'max_hits_per_bp', 10)
            object.__setattr__(cfg, 'max_wall_seconds', 30.0)
            object.__setattr__(cfg, 'max_total_hits', 10)
            object.__setattr__(cfg, 'require_bytes_match', True)
            object.__setattr__(cfg, 'require_ds_match', True)
            object.__setattr__(cfg, 'require_csip_match', True)
            object.__setattr__(cfg, 'require_load_seg_match', True)
            object.__setattr__(cfg, 'allow_real_connection', False)
            object.__setattr__(cfg, 'mock_mode', False)
            S2PilotRunner(cfg, MockMCPClient(), attribution_map=CallerAttributionMap.load(), logger=S2EventLogger(run_id="t", out_path=Path(td)/"e.jsonl"))
        assert False, "expected safety violation"
    except SafetyViolation:
        pass
    # runner method is explicit
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _mk_runner(Path(td))
        try:
            runner.connect_live_forbidden()
            assert False, "expected safety violation"
        except SafetyViolation:
            pass
        # no socket/connect API; no live transport
        assert not hasattr(runner, "connect")
        assert "connect" not in S2PilotRunner.__dict__
        src = Path(__file__).with_name("s2_pilot_runner.py").read_text()
        assert "import socket" not in src.lower()
        assert "MCPServer(" not in src
        assert "connect_live_forbidden(" in src  # explicit guard exists
        assert "def connect(" not in src


def test_mode_separation() -> None:
    pts = make_default_points()
    assert list(pts.keys()) == ["rng_init", "post_init_return", "rng_wrapper", "rng_step"]
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _mk_runner(Path(td), mode="anchors")
        assert runner.active_bp_ids == ["rng_init", "post_init_return"]
        runner2, _, _ = _mk_runner(Path(td + "/2"), mode="wrapper")
        assert runner2.active_bp_ids == ["rng_wrapper"]
        runner3, _, _ = _mk_runner(Path(td + "/3"), mode="r250_step")
        assert runner3.active_bp_ids == ["rng_step"]


def main() -> int:
    tests = [
        test_successful_init_gate,
        test_successful_wrapper_gate,
        test_successful_caller_exact_match,
        test_unknown_caller,
        test_ambiguous_caller,
        test_wrong_cs_ip,
        test_byte_mismatch,
        test_wrong_ds,
        test_wrong_load_seg,
        test_hit_limit_exceeded,
        test_time_limit_exceeded,
        test_wall_clock_limit_persists_without_start_mono,
        test_mcp_error,
        test_graceful_shutdown_protocol_mock,
        test_bp_arm_failure_stops_before_hits,
        test_bp_arm_failure_dict_ok_false_stops_before_hits,
        test_bp_arm_missing_ok_is_error,
        test_quit_failure_is_reported_not_masked,
        test_quit_failure_dict_ok_false,
        test_quit_failure_nonzero_exit_code,
        test_quit_missing_required_fields_is_error,
        test_quit_successful_response_contract,
        test_quit_transport_exception_after_successful_script,
        test_quit_transport_exception_after_bp_arm_failure_preserves_primary_reason,
        test_quit_transport_exception_does_not_mask_primary_script_error,
        test_mock_quit_on_error_and_no_post_error_events,
        test_event_limit_blocks_next_event,
        test_no_write_commands,
        test_exec_allowlist_blocks_write_and_bad_commands,
        test_memread_validation_before_client,
        test_gate_failure_prevents_stack_rng_caller_reads,
        test_runner_revalidates_config_before_client_calls,
        test_logger_rejects_bad_events_and_write_failure_rolls_back_seq,
        test_no_real_dosbox_connection,
        test_mode_separation,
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
