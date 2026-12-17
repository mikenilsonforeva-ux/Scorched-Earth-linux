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
    MCPError,
    MockMCPClient,
    MockResponse,
    PilotConfig,
    PilotError,
    S2PilotRunner,
    SafetyViolation,
    check_exec_command,
    check_memread_args,
    main as runner_main,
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


def test_hit_limit_exceeded() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="wrapper", max_hits_per_bp=1, max_total_hits=10)
        w = make_default_points()["rng_wrapper"]
        _queue_stack_return(client, 0x1967, 0x00F2); _queue_rng_state(client)
        runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
        _queue_stack_return(client, 0x1967, 0x00F2); _queue_rng_state(client)
        try:
            runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
            assert False, "expected limit failure"
        except GateFailure as e:
            assert "per-bp hit limit" in str(e)


def test_time_limit_exceeded() -> None:
    with tempfile.TemporaryDirectory() as td:
        t = {"v": 0.0}
        def now():
            t["v"] += 10.0
            return t["v"]
        runner, client, logger = _mk_runner(Path(td), mode="wrapper", max_wall_seconds=5.0, now_fn=now)
        w = make_default_points()["rng_wrapper"]
        _queue_stack_return(client, 0x1967, 0x00F2); _queue_rng_state(client)
        try:
            runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
            assert False, "expected time limit failure"
        except GateFailure as e:
            assert "time limit exceeded" in str(e)


def test_mcp_error() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="wrapper")
        w = make_default_points()["rng_wrapper"]
        # make memread fail
        client.responses["memread"] = [RuntimeError("MCP disconnected")]
        try:
            runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
            assert False, "expected mcp error"
        except MCPError as e:
            assert "MCP disconnected" in str(e)
        assert runner.state.stopped_reason == "mcp_error"
        assert not (Path(td) / "events.jsonl").exists()  # no half-built event on transport error


def test_graceful_shutdown_protocol_mock() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="anchors")
        client.responses["quit"] = [{"ok": True, "exit_code": 0, "mcp_eof": True, "confirmation": "Quit DOSBox-X warning"}]
        res = runner.graceful_quit_mock()
        assert res["status"] == "quit"
        assert res["response"]["exit_code"] == 0
        assert client.quit_called is True
        assert any(c["method"] == "quit" for c in client.calls)


def test_no_write_commands() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="wrapper")
        w = make_default_points()["rng_wrapper"]
        _queue_stack_return(client, 0x1967, 0x00F2); _queue_rng_state(client)
        runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
        forbidden = ("SRM", "SR ", "SREG", "WRITEMEM", "POKE", "FILL", "SET ", "A ", "E ")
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


def test_no_real_dosbox_connection() -> None:
    # config rejects real connection when validated
    try:
        PilotConfig(exe_path=EXE_PATH, out_dir=Path("/tmp/x"), allow_real_connection=True, mock_mode=False)  # must raise HERE
        assert False, "expected safety violation"
    except SafetyViolation:
        pass
    try:
        PilotConfig(exe_path=EXE_PATH, out_dir=Path("/tmp/x"), allow_real_connection=False, mock_mode=False)  # must raise HERE
        assert False, "expected safety violation"
    except SafetyViolation:
        pass
    # runner also rejects on construction
    try:
        with tempfile.TemporaryDirectory() as td:
            cfg = PilotConfig(exe_path=EXE_PATH, out_dir=Path(td), run_id="t", mode="anchors", mock_mode=False, allow_real_connection=False)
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


# ----------------------------------------------------------------------------- new tests
def _expect(exc, fn, *a, **kw):
    try:
        fn(*a, **kw)
    except exc as e:
        return e
    raise AssertionError(f"expected {exc.__name__}")


def _ev(regs):
    return dict(regs)


def _queue_hit(client, spec, regs, stack=(0x1967, 0x00F2), code=None, rng=True):
    """Queue what one polled hit consumes: EV regs, MEMREAD code, then stack return + 3 RNG words."""
    client.responses.setdefault("ev", []).append(_ev(regs))
    client.responses.setdefault("memread", []).append(_memread_bytes(spec.expected_bytes if code is None else code))
    client.responses["memread"].append(_memread_bytes(int(stack[1]).to_bytes(2, "little") + int(stack[0]).to_bytes(2, "little")))
    if rng:
        client.responses["memread"].extend([_memread_bytes(b"\x00\x00")] * 3)


def _session_runner(td, mode="wrapper", **kw):
    runner, client, logger = _mk_runner(Path(td), mode=mode, **kw)
    # session tests need the SHA gate to pass without the (absent) original EXE: use a temp stand-in file
    fake = Path(td) / "fake.exe"
    fake.write_bytes(b"MZ-standin")
    runner.config.exe_path = fake
    runner.config.expected_exe_sha256 = hashlib.sha256(b"MZ-standin").hexdigest()
    return runner, client, logger


def test_allowlist_accepts_only_read_only_commands() -> None:
    ok = ["BP 341C:048B", "bp 341c:048b", "BPLIST", "EV CS IP DS", "MEMREAD 575B:EC06 2", "RUN", "QUIT"]
    for c in ok:
        check_exec_command(c)
    bad = [
        "", "   ", "SM 0000:0000 1", "SR AX 1", "sr ax 1", " E 0000:0000 90", "A 0000:0000", "FILL 0 10 0", "POKE 0 1",
        "MEMDUMPBIN 0:0 10", "MEMWRITE 0:0 90", "W 0 1", "SET CS 1", "REG AX 1", "BP 341C:048B; SR AX 1",
        "BP 341C:048B\nSR AX 1", "BP 341C", "BP 341C:048B extra", "EV AX=1", "EV AX+1", "EV FOO", "EV",
        "MEMREAD 575B:EC06 0", "MEMREAD 575B:EC06 101", "MEMREAD 575B:EC06", "BPDEL 1", "BPCLEAR", "RUNWATCH",
        "BР 341C:048B",  # Cyrillic Р
        None, 5, b"BP 341C:048B",
    ]
    for c in bad:
        _expect(SafetyViolation, check_exec_command, c)


def test_mock_client_blocks_write_commands_and_records_them() -> None:
    client = MockMCPClient()
    for c in ("SM 0000:0000 90", "SR AX 1", "e 0000:0000 90", "BP 1:2; SR AX 1"):
        _expect(SafetyViolation, client.exec, c)
    assert client.blocked == ["SM 0000:0000 90", "SR AX 1", "e 0000:0000 90", "BP 1:2; SR AX 1"]
    assert client.calls == []  # a blocked command never reaches the scripted "server"


def test_runner_exec_wrapper_blocks_writes() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _mk_runner(Path(td))
        for c in ("SR AX 1", "sm 0000:0000 1", "FILL 0 1 0", "A 0 90"):
            _expect(SafetyViolation, runner._exec, c)
        _expect(SafetyViolation, runner._forbid_write_exec, "poke 0 1")
        assert client.calls == []


def test_memread_bounds_guard() -> None:
    check_memread_args(0x575B, 0xEC06, 2)
    check_memread_args(0x1000, 0xFFFE, 2)
    for args in [(0x575B, 0xFFFF, 2), (0x575B, 0, 0), (0x575B, 0, 257), (0xA000, 0, 1), (0x10000, 0, 1),
                 (-1, 0, 1), (0x575B, 0x10000, 1), ("575B", 0, 1), (True, 0, 1)]:
        _expect(SafetyViolation, check_memread_args, *args)
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _mk_runner(Path(td))
        _expect(SafetyViolation, runner._memread, 0xA000, 0, 4)
        assert client.calls == []


def test_config_validation_at_construction() -> None:
    kw = dict(exe_path=EXE_PATH, out_dir=Path("/tmp/x"))
    _expect(SafetyViolation, PilotConfig, allow_real_connection=True, **kw)
    _expect(SafetyViolation, PilotConfig, mock_mode=False, **kw)
    _expect(ValueError, PilotConfig, mode="live", **kw)
    _expect(ValueError, PilotConfig, max_events=0, **kw)
    _expect(ValueError, PilotConfig, max_hits_per_bp=0, **kw)
    _expect(ValueError, PilotConfig, max_total_hits=0, **kw)
    _expect(ValueError, PilotConfig, max_wall_seconds=0, **kw)
    _expect(ValueError, PilotConfig, expected_exe_sha256="xyz", **kw)
    _expect(ValueError, PilotConfig, expected_load_seg=0x10000, **kw)


def test_exe_sha256_gate() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _session_runner(td)
        assert runner.verify_exe_sha256() == hashlib.sha256(b"MZ-standin").hexdigest()
        runner.config.expected_exe_sha256 = DEFAULT_EXE_SHA256
        e = _expect(GateFailure, runner.verify_exe_sha256)
        assert "SHA256 mismatch" in str(e)
        runner.config.exe_path = Path(td) / "missing.exe"
        e = _expect(GateFailure, runner.verify_exe_sha256)
        assert "cannot read EXE" in str(e)


def test_unknown_or_inactive_bp_hit_rejected() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _mk_runner(Path(td), mode="wrapper")
        _expect(PilotError, runner.process_mock_hit, {"bp_id": "nope", "regs": _regs(1, 1), "code_hex": "00"})
        _expect(PilotError, runner.process_mock_hit, {"bp_id": "rng_wrapper", "regs": _regs(0x341C, 0x048B), "code_hex": "zz"})
        step = make_default_points()["rng_step"]  # armed only in r250_step mode
        e = _expect(GateFailure, runner.observe_hit, step, regs=_regs(0x341C, 0x0099), code_bytes=step.expected_bytes)
        assert "not armed" in str(e)
        assert runner.state.total_hits == 0
        assert client.calls == []


def test_gate_failure_logs_event_without_attribution_or_guest_reads() -> None:
    cases = [
        ("csip", dict(cs=0x341C, ip=0x048C), None, "csip_match"),
        ("ds", dict(cs=0x341C, ip=0x048B, ds=0x1234), None, "ds_match"),
        ("bytes", dict(cs=0x341C, ip=0x048B), b"\x90" * 32, "bytes_match"),
        ("load_seg", dict(cs=0x341C, ip=0x048B, ss=0x66DE), None, "load_seg_match"),
    ]
    for name, rk, code, needle in cases:
        with tempfile.TemporaryDirectory() as td:
            runner, client, _ = _mk_runner(Path(td), mode="wrapper")
            w = make_default_points()["rng_wrapper"]
            e = _expect(GateFailure, runner.observe_hit, w, regs=_regs(**rk), code_bytes=code or w.expected_bytes)
            assert needle in str(e), (name, str(e))
            assert client.calls == [], name  # nothing read from the guest after a failed gate
            events = [json.loads(l) for l in (Path(td) / "events.jsonl").read_text().splitlines()]
            assert len(events) == 1 and events[0]["expected_runtime_confirmed"] is False, name
            assert events[0]["caller"]["match_status"] == "not_applicable", name
            assert "caller_function" not in events[0]["caller"], name
            assert runner.state.stopped_reason == "gate_failure", name


def test_init_return_mismatch_fails() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _mk_runner(Path(td), mode="anchors")
        init = make_default_points()["rng_init"]
        _queue_stack_return(client, 0x2BC4, 0x01E4)  # wrong return offset
        _queue_rng_state(client)
        e = _expect(GateFailure, runner.observe_hit, init, regs=_regs(0x341C, 0x0004), code_bytes=init.expected_bytes)
        assert "return_match" in str(e)
        assert runner.state.anchors_confirmed is False


def test_unknown_and_ambiguous_never_assign_caller() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _mk_runner(Path(td), mode="wrapper")
        w = make_default_points()["rng_wrapper"]
        _queue_stack_return(client, 0xDEAD, 0xBEEF); _queue_rng_state(client)
        ev = runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
        assert ev["caller"]["match_status"] == "unknown"
        for k in ("caller_function", "caller_entry", "matched_callsite_static"):
            assert k not in ev["caller"]
        assert ev["caller"]["raw_return_runtime"]["seg_int"] == 0xDEAD  # raw return preserved


def test_total_hit_and_event_limits() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _mk_runner(Path(td), mode="wrapper", max_total_hits=1, max_hits_per_bp=10)
        w = make_default_points()["rng_wrapper"]
        _queue_stack_return(client, 0x1967, 0x00F2); _queue_rng_state(client)
        runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
        e = _expect(GateFailure, runner.observe_hit, w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
        assert "total hit limit" in str(e) and runner.state.stopped_reason == "total_hit_limit"
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _mk_runner(Path(td), mode="wrapper", max_events=1, max_total_hits=10, max_hits_per_bp=10)
        w = make_default_points()["rng_wrapper"]
        _queue_stack_return(client, 0x1967, 0x00F2); _queue_rng_state(client)
        runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
        e = _expect(GateFailure, runner.observe_hit, w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
        assert "event limit" in str(e) and runner.state.stopped_reason == "event_limit"
        lines = (Path(td) / "events.jsonl").read_text().splitlines()
        assert len(lines) == 1  # the limit never lets an extra event through


def test_refuses_existing_evidence_file() -> None:
    with tempfile.TemporaryDirectory() as td:
        ev = Path(td) / "events.jsonl"
        ev.write_text('{"keep":"me"}\n')
        before = ev.read_bytes()
        cfg = PilotConfig(exe_path=EXE_PATH, out_dir=Path(td), run_id="t", mode="wrapper")
        logger = S2EventLogger(run_id="t", out_path=ev, max_events=5)
        _expect(SafetyViolation, S2PilotRunner, cfg, MockMCPClient(), attribution_map=CallerAttributionMap.load(), logger=logger)
        assert ev.read_bytes() == before


def test_session_success_anchors_and_graceful_quit() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _session_runner(td, mode="anchors")
        pts = make_default_points()
        _queue_hit(client, pts["rng_init"], _regs(0x341C, 0x0004), stack=(0x2BC4, 0x01E3))
        _queue_hit(client, pts["post_init_return"], _regs(0x2BC4, 0x01E3), stack=(0x2BC4, 0x01E3))
        res = runner.run_polling_session(max_polls=2)
        assert res["status"] == "ok" and res["live_runtime_executed"] is False
        assert [e["bp_id"] for e in res["events"]] == ["rng_init", "post_init_return"]
        assert runner.state.anchors_confirmed is True
        assert client.quit_called is True and res["quit"]["status"] == "quit"
        assert [c["method"] for c in client.calls][-1] == "quit"
        sent = [c["command"] for c in client.calls if c["method"] == "exec"]
        assert sent == ["BP 341C:0004", "BP 2BC4:01E3"]
        assert client.blocked == []


def test_session_unexpected_stop_resumes_then_stops_at_max_polls() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _session_runner(td, mode="wrapper")
        for _ in range(3):
            client.responses.setdefault("ev", []).append(_ev(_regs(0x1234, 0x0000)))
        res = runner.run_polling_session(max_polls=3)
        assert res["status"] == "ok" and res["events"] == []
        assert res["stopped_reason"] == "max_polls"
        assert client.quit_called and sum(1 for c in client.calls if c["method"] == "run") == 3


def test_session_mcp_error_still_quits() -> None:
    for where in ("ev", "memread", "run", "break", "ping"):
        with tempfile.TemporaryDirectory() as td:
            runner, client, _ = _session_runner(td, mode="wrapper")
            w = make_default_points()["rng_wrapper"]
            if where == "ev":
                client.responses["ev"] = [ConnectionError("socket closed")]
            elif where == "memread":
                client.responses["ev"] = [_ev(_regs(0x341C, 0x048B))]
                client.responses["memread"] = [TimeoutError("timeout")]
            else:
                client.responses[where] = [ConnectionError("socket closed")]
            res = runner.run_polling_session(max_polls=1)
            assert res["status"] == "error" and "MCPError" in res["error"], (where, res)
            assert res["stopped_reason"] == "mcp_error", where
            assert client.quit_called is True, where


def test_session_malformed_responses_are_mcp_errors() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _session_runner(td, mode="wrapper")
        client.responses["ev"] = [MockResponse(ok=True, lines=["garbage"])]
        res = runner.run_polling_session(max_polls=1)
        assert res["status"] == "error" and res["stopped_reason"] == "mcp_error" and client.quit_called
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _session_runner(td, mode="wrapper")
        bad = _regs(0x341C, 0x048B); bad["AX"] = 0x10000
        client.responses["ev"] = [_ev(bad)]
        res = runner.run_polling_session(max_polls=1)
        assert res["status"] == "error" and client.quit_called


def test_session_gate_failure_logs_and_quits() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _session_runner(td, mode="wrapper")
        w = make_default_points()["rng_wrapper"]
        client.responses["ev"] = [_ev(_regs(0x341C, 0x048B))]
        client.responses["memread"] = [_memread_bytes(b"\x90" * len(w.expected_bytes))]  # wrong bytes at BP address
        res = runner.run_polling_session(max_polls=2)
        assert res["status"] == "error" and "bytes_match" in res["error"]
        assert res["stopped_reason"] == "gate_failure" and client.quit_called
        lines = (Path(td) / "events.jsonl").read_text().splitlines()
        assert len(lines) == 1 and json.loads(lines[0])["expected_runtime_confirmed"] is False
        assert sum(1 for c in client.calls if c["method"] == "memread") == 1  # no stack/RNG reads after failure


def test_session_quit_failure_reported_not_masked() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _session_runner(td, mode="wrapper")
        client.responses["ev"] = [_ev(_regs(0x1234, 0))]
        client.responses["quit"] = [ConnectionError("eof before ack")]
        res = runner.run_polling_session(max_polls=1)
        assert res["status"] == "ok" and res["quit"]["status"] == "quit_failed"
        assert any("quit failed" in e for e in runner.state.errors)


def test_session_time_limit_quits() -> None:
    with tempfile.TemporaryDirectory() as td:
        t = {"v": 0.0}
        def now():
            t["v"] += 10.0
            return t["v"]
        runner, client, _ = _session_runner(td, mode="wrapper", max_wall_seconds=5.0, now_fn=now)
        res = runner.run_polling_session(max_polls=5)
        assert res["status"] == "error" and res["stopped_reason"] == "time_limit" and client.quit_called


def test_session_never_sends_forbidden_commands() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _session_runner(td, mode="r250_step")
        pts = make_default_points()
        _queue_hit(client, pts["rng_step"], _regs(0x341C, 0x0099))
        runner.run_polling_session(max_polls=1)
        sent = {c["command"].split()[0] for c in client.calls if c["method"] == "exec"}
        assert sent <= {"BP", "BPLIST", "EV", "MEMREAD", "RUN", "QUIT"}
        assert client.blocked == []


def test_cli_refuses_real_connection_and_stays_offline() -> None:
    _expect(SystemExit, runner_main, ["--allow-real-connection", "--mock"]) if False else None
    try:
        runner_main(["--allow-real-connection"])
        raise AssertionError("expected SafetyViolation")
    except SafetyViolation:
        pass
    assert runner_main(["--mode", "wrapper"]) == 0



# ----------------------------------------------------------------------------- review-fix tests (S1,S3,M1,M3)
class _FakeLiveClient:
    """Stand-in for a real harness adapter: has the whole client surface but is NOT the trusted mock."""
    def __init__(self):
        self.calls = []
    def ping(self): self.calls.append("ping")
    def break_(self): self.calls.append("break")
    def run(self): self.calls.append("run")
    def ev(self, names): self.calls.append("ev")
    def memread(self, seg, off, length): self.calls.append("memread")
    def exec(self, command): self.calls.append(("exec", command))
    def quit(self): self.calls.append("quit")


def test_s1_runner_rejects_non_mock_client() -> None:
    with tempfile.TemporaryDirectory() as td:
        cfg = PilotConfig(exe_path=EXE_PATH, out_dir=Path(td), run_id="t", mode="wrapper")
        fake = _FakeLiveClient()
        e = _expect(SafetyViolation, S2PilotRunner, cfg, fake, attribution_map=CallerAttributionMap.load())
        assert "MockMCPClient" in str(e)
        assert fake.calls == []  # nothing was touched
        class SubMock(MockMCPClient):  # even a subclass is allowed only because it IS the mock type; plain duck types are not
            pass
        S2PilotRunner(cfg, SubMock(), attribution_map=CallerAttributionMap.load())


def test_s1_config_mutation_after_construction_is_blocked() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _mk_runner(Path(td), mode="wrapper")
        runner.config.mock_mode = False
        _expect(SafetyViolation, runner.arm_breakpoints)
        runner.config.mock_mode = True
        runner.config.allow_real_connection = True
        _expect(SafetyViolation, runner._exec, "BPLIST")
        _expect(SafetyViolation, runner.graceful_quit_mock)
        assert client.calls == [] and client.quit_called is False


def test_s3_gates_cannot_be_disabled() -> None:
    kw = dict(exe_path=EXE_PATH, out_dir=Path("/tmp/x"))
    for flag in ("require_bytes_match", "require_ds_match", "require_csip_match", "require_load_seg_match"):
        e = _expect(SafetyViolation, PilotConfig, **{flag: False}, **kw)
        assert flag in str(e)
    # even if someone flips a flag AFTER construction the gate result does not change
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _mk_runner(Path(td), mode="wrapper")
        runner.config.require_bytes_match = False
        runner.config.require_ds_match = False
        w = make_default_points()["rng_wrapper"]
        e = _expect(GateFailure, runner.observe_hit, w, regs=_regs(0x341C, 0x048B, ds=0x1111), code_bytes=b"\x90" * 32)
        assert "bytes_match" in str(e) and "ds_match" in str(e)
        events = [json.loads(l) for l in (Path(td) / "events.jsonl").read_text().splitlines()]
        assert events[0]["expected_runtime_confirmed"] is False


def test_s3_confirmation_and_gate_export() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _mk_runner(Path(td), mode="anchors")
        pts = make_default_points()
        _queue_stack_return(client, 0x2BC4, 0x01E3); _queue_rng_state(client)
        ev = runner.observe_hit(pts["rng_init"], regs=_regs(0x341C, 0x0004), code_bytes=pts["rng_init"].expected_bytes)
        assert ev["expected_runtime_confirmed"] is True and ev["confirmation_scope"] == "this_hit_this_run_only"
        assert ev["gate"] == {"csip_match": True, "bytes_match": True, "ds_match": True, "load_seg_match": True, "return_match": True}
        # post_init_return: nothing to verify on the stack -> NO return_match entry at all (was a fake True)
        client.responses.setdefault("memread", []).extend([_memread_bytes(b"\0\0\0\0")] + [_memread_bytes(b"\0\0")] * 3)
        ev2 = runner.observe_hit(pts["post_init_return"], regs=_regs(0x2BC4, 0x01E3), code_bytes=pts["post_init_return"].expected_bytes)
        assert "return_match" not in ev2["gate"] and "return_match" not in ev2["gate_detail"]
        assert ev2["expected_runtime_confirmed"] is True  # four gates passed for this hit only


def test_s3_failed_event_exports_every_gate() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _mk_runner(Path(td), mode="wrapper")
        w = make_default_points()["rng_wrapper"]
        bad = _regs(0x341C, 0x048B); bad["SS"] = 0x66DE
        _expect(GateFailure, runner.observe_hit, w, regs=bad, code_bytes=w.expected_bytes)
        ev = json.loads((Path(td) / "events.jsonl").read_text().splitlines()[0])
        assert ev["gate"]["load_seg_match"] is False and ev["gate"]["bytes_match"] is True
        assert ev["expected_runtime_confirmed"] is False


def test_m1_wall_clock_window_not_reset_per_hit() -> None:
    with tempfile.TemporaryDirectory() as td:
        t = {"v": 0.0}
        runner, client, _ = _mk_runner(Path(td), mode="wrapper", max_wall_seconds=5.0, now_fn=lambda: t["v"])
        w = make_default_points()["rng_wrapper"]
        _queue_stack_return(client, 0x1967, 0x00F2); _queue_rng_state(client)
        runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)  # window opens at t=0
        t["v"] = 100.0
        e = _expect(GateFailure, runner.observe_hit, w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
        assert "time limit" in str(e) and runner.state.stopped_reason == "time_limit"


def test_m1_no_seq_gap_after_rejected_event() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, logger = _mk_runner(Path(td), mode="wrapper")
        w = make_default_points()["rng_wrapper"]
        runner._caller_for_hit = lambda *a, **k: {"match_status": "exact"}  # invalid: exact without identity
        _queue_stack_return(client, 0x1967, 0x00F2); _queue_rng_state(client)
        _expect(ValueError, runner.observe_hit, w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
        assert logger.seq == 0 and logger.events_written == 0
        del runner._caller_for_hit
        _queue_stack_return(client, 0x1967, 0x00F2); _queue_rng_state(client)
        ev = runner.observe_hit(w, regs=_regs(0x341C, 0x048B), code_bytes=w.expected_bytes)
        assert ev["seq"] == 1 and logger.seq == 1


def _script_hit(spec, regs, code=None):
    return {"bp_id": spec.bp_id, "regs": regs, "code_hex": (spec.expected_bytes if code is None else code).hex()}


def test_m3_run_mock_script_success_quits() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _session_runner(td, mode="wrapper")
        w = make_default_points()["rng_wrapper"]
        _queue_stack_return(client, 0x1967, 0x00F2); _queue_rng_state(client)
        res = runner.run_mock_script([_script_hit(w, _regs(0x341C, 0x048B))])
        assert res["status"] == "ok" and len(res["events"]) == 1 and res["live_runtime_executed"] is False
        assert res["quit"]["status"] == "quit" and client.quit_called is True
        assert [c["command"] for c in client.calls if c["method"] == "exec"] == ["BP 341C:048B"]


def test_m3_run_mock_script_failure_quits_and_reraises() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _session_runner(td, mode="wrapper")
        w = make_default_points()["rng_wrapper"]
        e = _expect(GateFailure, runner.run_mock_script, [_script_hit(w, _regs(0x341C, 0x048B), code=b"\x90" * 32)])
        assert "bytes_match" in str(e) and client.quit_called is True
        assert runner.state.stopped_reason == "gate_failure"
    with tempfile.TemporaryDirectory() as td:  # unknown bp id in the script
        runner, client, _ = _session_runner(td, mode="wrapper")
        _expect(PilotError, runner.run_mock_script, [{"bp_id": "nope", "regs": _regs(1, 1), "code_hex": "00"}])
        assert client.quit_called is True


def test_m3_sha_mismatch_stops_before_any_exec_and_quits() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _session_runner(td, mode="wrapper")
        runner.config.expected_exe_sha256 = DEFAULT_EXE_SHA256  # stand-in file does not match
        _expect(GateFailure, runner.run_mock_script, [])
        assert [c for c in client.calls if c["method"] == "exec"] == [] and client.quit_called is True
        runner2, client2, _ = _session_runner(td + "/b", mode="wrapper")
        runner2.config.expected_exe_sha256 = DEFAULT_EXE_SHA256
        res = runner2.run_polling_session(max_polls=1)
        assert res["status"] == "error" and "SHA256 mismatch" in res["error"] and client2.quit_called
        assert [c for c in client2.calls if c["method"] == "exec"] == []


def test_m3_failed_bp_arming_is_an_error() -> None:
    with tempfile.TemporaryDirectory() as td:
        runner, client, _ = _session_runner(td, mode="wrapper")
        client.responses["exec"] = [MockResponse(ok=False, lines=["ERR no such breakpoint"])]
        res = runner.run_polling_session(max_polls=1)
        assert res["status"] == "error" and res["stopped_reason"] == "mcp_error" and client.quit_called
        assert not any(c["method"] == "run" for c in client.calls)  # never resumed the guest with no BP armed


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
        test_mcp_error,
        test_graceful_shutdown_protocol_mock,
        test_no_write_commands,
        test_no_real_dosbox_connection,
        test_mode_separation,
        test_allowlist_accepts_only_read_only_commands,
        test_mock_client_blocks_write_commands_and_records_them,
        test_runner_exec_wrapper_blocks_writes,
        test_memread_bounds_guard,
        test_config_validation_at_construction,
        test_exe_sha256_gate,
        test_unknown_or_inactive_bp_hit_rejected,
        test_gate_failure_logs_event_without_attribution_or_guest_reads,
        test_init_return_mismatch_fails,
        test_unknown_and_ambiguous_never_assign_caller,
        test_total_hit_and_event_limits,
        test_refuses_existing_evidence_file,
        test_session_success_anchors_and_graceful_quit,
        test_session_unexpected_stop_resumes_then_stops_at_max_polls,
        test_session_mcp_error_still_quits,
        test_session_malformed_responses_are_mcp_errors,
        test_session_gate_failure_logs_and_quits,
        test_session_quit_failure_reported_not_masked,
        test_session_time_limit_quits,
        test_session_never_sends_forbidden_commands,
        test_cli_refuses_real_connection_and_stays_offline,
        test_s1_runner_rejects_non_mock_client,
        test_s1_config_mutation_after_construction_is_blocked,
        test_s3_gates_cannot_be_disabled,
        test_s3_confirmation_and_gate_export,
        test_s3_failed_event_exports_every_gate,
        test_m1_wall_clock_window_not_reset_per_hit,
        test_m1_no_seq_gap_after_rejected_event,
        test_m3_run_mock_script_success_quits,
        test_m3_run_mock_script_failure_quits_and_reraises,
        test_m3_sha_mismatch_stops_before_any_exec_and_quits,
        test_m3_failed_bp_arming_is_an_error,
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
