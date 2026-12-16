#!/usr/bin/env python3
"""Live DOSBox-X spawn test for the reconstructed read-only capture harness.

Uses the original SCORCH.EXE and the existing configuration unchanged.
Checks PING, BREAK, RUN, EV, MEMREAD, <=200-byte chunking, dump SHA-256,
reconnect to a fresh DOSBox-X instance, and graceful debugger QUIT.

Graceful QUIT is proven only by the standard quit-warning confirmation and
process poll() == 0. SIGTERM/SIGKILL is never used by the harness and never
counted as shutdown. If QUIT cannot be confirmed, the test must FAIL and keep
diagnostics. Results go under /tmp/opencode/capture/.
"""

from __future__ import annotations

import argparse
import json
import os
import sys
import time
from pathlib import Path
from typing import Any

from capture_harness import (
    DEFAULT_CONFIG,
    DEFAULT_DOSBOX,
    DEFAULT_PORT,
    DEFAULT_STAGE,
    DosBoxProcess,
    HarnessError,
    JsonlLogger,
    MCPServer,
    chunk_memory_dump,
    parse_ev,
    sha256_file,
    write_dump,
)

ORIGINAL_SHA256 = "05e4a11643ec7055b1c811531a73c5b4f5c67c463612f3e4910e557301c3179f"

QUIT_SOURCE_FACTS = {
    "mcp_handler": (
        "debug_mcp.cpp:545 ProcessControlCommand(); EXEC QUIT is passed to "
        "DEBUG_ExecuteCommand() after BeginCapture()"
    ),
    "debugger_command": (
        "debug.cpp:2212 ParseCommand('QUIT') calls DoKillSwitch()"
    ),
    "kill_switch": (
        "sdlmain.cpp:1431 KillSwitch() calls CheckQuit(), then throws int(1) "
        "at line 1445"
    ),
    "response_expectation": (
        "no framed BEGIN/END response: the throw bypasses EndCapture() and "
        "SendResponse() at debug_mcp.cpp:577-578; MCP EOF is expected"
    ),
}


def log_state(
    server: MCPServer,
    proc: DosBoxProcess,
    stage: str,
    **extra: Any,
) -> None:
    server.logger.log(
        "state",
        stage=stage,
        pid=proc.process.pid,
        poll=proc.process.poll(),
        mcp_connected=server.connected,
        **extra,
    )


def run_session(
    server: MCPServer,
    out_dir: Path,
    label: str,
    dosbox: str,
    config: str,
    stage: str,
    connect_timeout: float,
    pause_after_run: float,
    quit_timeout: float,
) -> dict[str, Any]:
    exe = Path(stage) / "SCORCH.EXE"
    exe_hash = sha256_file(exe)
    if exe_hash != ORIGINAL_SHA256:
        raise HarnessError(f"staged EXE SHA-256 mismatch: {exe}")

    dos_log = out_dir / f"{label}-dosbox-pty.log"
    proc = DosBoxProcess.launch(
        dosbox=dosbox, config=config, stage=stage, log_path=dos_log
    )
    report: dict[str, Any] = {
        "label": label,
        "pid": proc.process.pid,
        "exe_sha256": exe_hash,
        "steps": [],
        "forced_cleanup": False,
    }
    try:
        server.wait_for_connection(connect_timeout)
        log_state(server, proc, "connected")
        ping = server.ping()
        report["steps"].append({"step": "PING", "ok": ping.ok, "lines": ping.lines})
        if not ping.ok or "PONG" not in ping.lines:
            raise HarnessError("PING failed")

        pre_break = server.break_()
        report["steps"].append({"step": "BREAK-before-RUN", "ok": pre_break.ok})
        log_state(server, proc, "stopped-before-RUN")

        run = server.run()
        report["steps"].append({"step": "RUN", "ok": run.ok, "lines": run.lines})
        if not run.ok or "OK" not in run.lines:
            raise HarnessError("RUN failed")
        time.sleep(pause_after_run)

        stop = server.break_()
        report["steps"].append(
            {"step": "BREAK-after-RUN", "ok": stop.ok, "lines": stop.lines[:8]}
        )
        log_state(server, proc, "stopped-after-RUN")

        ev = server.ev(["CS", "DS", "ES", "SS", "SI", "BP", "SP", "IP"])
        regs = parse_ev(ev)
        report["steps"].append({"step": "EV", "ok": ev.ok, "registers": regs})
        if not regs.get("DS"):
            raise HarnessError("EV did not return DS")

        mr = server.memread(regs["DS"], 0x0000, 0x10)
        raw = bytes.fromhex(
            next(line.split("HEX=")[1] for line in mr.lines
                 if line.startswith("DEBUG: MEMREAD"))
        )
        report["steps"].append(
            {"step": "MEMREAD", "ok": mr.ok, "hex": raw.hex().upper()}
        )

        # Validation-only neutral region, not RNG state.
        blob, meta = chunk_memory_dump(server, regs["DS"], 0x0100, 200, 200)
        dumped = write_dump(out_dir, f"{label}-mem200", blob, meta)
        report["steps"].append(
            {
                "step": "chunked-dump",
                "sha256": dumped["sha256"],
                "chunk_count": len(dumped["chunks"]),
                "chunk_max": dumped["chunk_max"],
            }
        )
        log_state(server, proc, "before-QUIT", registers=regs)

        shutdown = proc.quit_via_mcp(
            server, timeout=quit_timeout, debugger_state=regs
        )
        report["shutdown"] = shutdown
        report["steps"].append(
            {
                "step": "QUIT",
                "request": shutdown["request_line"],
                "response_lines": shutdown["response_lines"],
                "framed_response": shutdown["framed_response"],
                "mcp_eof": shutdown["mcp_eof"],
                "exit_code": shutdown["exit_code"],
                "poll_before": shutdown["process"]["poll_before"],
                "poll_after": shutdown["poll_after"],
                "signals_sent": shutdown["signals_sent"],
            }
        )
        log_state(server, proc, "after-QUIT", exit_code=shutdown["exit_code"])
        return report
    except Exception as exc:
        report["forced_cleanup"] = False
        report["error"] = str(exc)
        server.logger.log(
            "test_error", stage=label, message=str(exc), pid=proc.process.pid,
            poll=proc.process.poll(), mcp_connected=server.connected,
        )
        # No SIGTERM/SIGKILL: leave process state observable for diagnosis.
        report["process_state_on_error"] = {
            "pid": proc.process.pid,
            "poll": proc.process.poll(),
            "pgid": os.getpgid(proc.process.pid),
        }
        raise
    finally:
        proc.close_handles()


def main(argv: list[str] | None = None) -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument(
        "--out", type=Path,
        default=Path("/tmp/opencode/capture/validation-spawn-rebuilt"),
    )
    ap.add_argument("--port", type=int, default=DEFAULT_PORT)
    ap.add_argument("--dosbox", default=DEFAULT_DOSBOX)
    ap.add_argument("--config", default=DEFAULT_CONFIG)
    ap.add_argument("--stage", default=DEFAULT_STAGE)
    ap.add_argument("--connect-timeout", type=float, default=60.0)
    ap.add_argument("--pause-after-run", type=float, default=4.0)
    ap.add_argument("--quit-timeout", type=float, default=30.0)
    ap.add_argument("--skip-second", action="store_true",
                    help="skip the reconnect/second cold start")
    args = ap.parse_args(argv)
    args.out.mkdir(parents=True, exist_ok=True)

    logger = JsonlLogger(args.out / "mcp.jsonl")
    server = MCPServer(
        "127.0.0.1", args.port, logger, socket_timeout=args.quit_timeout
    )
    report: dict[str, Any] = {
        "status": "FAIL",
        "port": args.port,
        "config": args.config,
        "config_sha256": sha256_file(Path(args.config)),
        "quit_source_facts": QUIT_SOURCE_FACTS,
        "sessions": [],
    }
    try:
        first = run_session(
            server, args.out, "session1", args.dosbox, args.config, args.stage,
            args.connect_timeout, args.pause_after_run, args.quit_timeout,
        )
        report["sessions"].append(first)
        if not args.skip_second:
            second = run_session(
                server, args.out, "session2", args.dosbox, args.config, args.stage,
                args.connect_timeout, args.pause_after_run, args.quit_timeout,
            )
            report["sessions"].append(second)
        graceful = all(
            session.get("shutdown", {}).get("exit_code") == 0
            and session.get("shutdown", {}).get("mcp_eof") is True
            and not session.get("forced_cleanup", True)
            for session in report["sessions"]
        )
        if not graceful:
            raise HarnessError("graceful QUIT was not confirmed for every session")
        report["status"] = "OK"
    except Exception as exc:
        report["error"] = str(exc)
        logger.log("test_final_error", message=str(exc))
        print(f"FAIL: {exc}", file=sys.stderr)
    finally:
        server.close()
        (args.out / "report.json").write_text(
            json.dumps(report, indent=2, sort_keys=True) + "\n", encoding="utf-8"
        )
    print(json.dumps(report, indent=2, sort_keys=True))
    return 0 if report["status"] == "OK" else 1


if __name__ == "__main__":
    raise SystemExit(main())
