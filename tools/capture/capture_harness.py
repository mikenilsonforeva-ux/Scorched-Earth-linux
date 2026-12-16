#!/usr/bin/env python3
"""Read-only DOSBox-X debugger MCP capture harness.

This file is a reconstruction from the protocol described in the DOSBox-X
sources and the surviving Stage-A/B notes. It is NOT claimed to be byte-for-byte
identical to the vanished /tmp/opencode/capture_harness.py.

Only these debugger operations are used:
  PING, BREAK, RUN, EV, MEMREAD, BPLIST, BP, QUIT.
No guest memory or register write command is available through this harness.
QUIT is a shutdown-only special case: DOSBox-X throws out of the MCP handler
before sending a framed response, so graceful shutdown is proven by the
standard quit-warning confirmation plus poll() == 0, not by an END frame.
"""

from __future__ import annotations

import argparse
import ctypes
import hashlib
import json
import os
import re
import select
import socket
import subprocess
import sys
import threading
import time
from dataclasses import dataclass, field
from datetime import datetime, timezone
from pathlib import Path
from typing import Any, Iterable

DEFAULT_HOST = "127.0.0.1"
DEFAULT_PORT = 58991
DEFAULT_DOSBOX = "/home/pva/ReverseEngineeringLab/tools/dosbox-x/src/dosbox-x"
DEFAULT_CONFIG = (
    "/home/pva/ReverseEngineeringLab/projects/ScorchedEarth/"
    "tests/reference/dosbox-x-t0.conf"
)
DEFAULT_STAGE = "/tmp/scorch"
MEMREAD_MAX = 256
SAFE_CHUNK = 200
READ_ONLY_EXEC = frozenset({"EV", "MEMREAD", "BPLIST", "BP"})
RESUME_EXEC = frozenset({"RUN", "RUNWATCH", "VRT"})
SHUTDOWN_EXEC = frozenset({"QUIT"})
QUIT_DIALOG_TITLE = "Quit DOSBox-X warning"
XK_RETURN = 0xFF0D

MEMREAD_RE = re.compile(
    r"^DEBUG:\s+MEMREAD\s+([0-9A-Fa-f]{4}):([0-9A-Fa-f]{4})\s+"
    r"LEN=([0-9A-Fa-f]{4})\s+HEX=([0-9A-Fa-f]*)$"
)
EV_HEADER_RE = re.compile(r"^EV of '(.*)' is:$")


def utc_now() -> str:
    return datetime.now(timezone.utc).isoformat(timespec="milliseconds")


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


class HarnessError(RuntimeError):
    pass


@dataclass
class Response:
    request_id: int
    command: str
    payload: str
    ok: bool
    lines: list[str] = field(default_factory=list)
    sent_at: str = ""
    received_at: str = ""

    @property
    def joined(self) -> str:
        return "\n".join(self.lines)


class JsonlLogger:
    def __init__(self, path: Path):
        self.path = path
        self.path.parent.mkdir(parents=True, exist_ok=True)
        self._lock = threading.Lock()

    def log(self, kind: str, **fields: Any) -> None:
        record = {"ts": utc_now(), "kind": kind, **fields}
        with self._lock:
            with self.path.open("a", encoding="utf-8") as f:
                f.write(json.dumps(record, ensure_ascii=False, sort_keys=True) + "\n")


class MCPServer:
    """TCP server that speaks the DOSBox-X debugger MCP protocol.

    DOSBox-X connects to this server. The harness sends REQ lines and reads
    BEGIN/END framed responses. It accepts a replacement connection after a
    disconnect, which is how reconnect is tested.
    """

    def __init__(
        self,
        host: str = DEFAULT_HOST,
        port: int = DEFAULT_PORT,
        logger: JsonlLogger | None = None,
        socket_timeout: float = 20.0,
    ):
        self.host = host
        self.port = port
        self.logger = logger
        self.socket_timeout = socket_timeout
        self._sock: socket.socket | None = None
        self._conn: socket.socket | None = None
        self._reader = None
        self._peer: tuple[Any, ...] | None = None
        self._request_id = 0
        self._lock = threading.Lock()

    @property
    def connected(self) -> bool:
        return self._conn is not None

    @property
    def peer(self) -> tuple[Any, ...] | None:
        return self._peer

    def start(self) -> None:
        if self._sock is not None:
            return
        s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        s.bind((self.host, self.port))
        s.listen(1)
        s.settimeout(self.socket_timeout)
        self._sock = s
        self._log("listen", host=self.host, port=self.port)

    def _log(self, event: str, **fields: Any) -> None:
        if self.logger:
            self.logger.log(event, **fields)

    def wait_for_connection(self, timeout: float | None = None) -> tuple[Any, ...]:
        self.start()
        if self._conn is not None:
            return self._peer  # type: ignore[return-value]
        assert self._sock is not None
        old = self._sock.gettimeout()
        self._sock.settimeout(timeout if timeout is not None else self.socket_timeout)
        try:
            conn, peer = self._sock.accept()
        except socket.timeout as exc:
            raise HarnessError(f"no DOSBox-X MCP connection within {timeout} s") from exc
        finally:
            self._sock.settimeout(old)
        conn.settimeout(self.socket_timeout)
        self._conn = conn
        self._reader = conn.makefile("rb")
        self._peer = peer
        self._log("connected", peer=list(peer))
        return peer

    def disconnect(self) -> None:
        with self._lock:
            if self._reader is not None:
                try:
                    self._reader.close()
                except OSError:
                    pass
                self._reader = None
            if self._conn is not None:
                try:
                    self._conn.close()
                except OSError:
                    pass
                self._conn = None
            self._peer = None
        self._log("disconnected")

    def close(self) -> None:
        self.disconnect()
        if self._sock is not None:
            try:
                self._sock.close()
            except OSError:
                pass
            self._sock = None
            self._log("listen_closed")

    def _send_line(self, line: str) -> None:
        with self._lock:
            if self._conn is None:
                raise HarnessError("DOSBox-X MCP is not connected")
            self._log("send", line=line)
            self._conn.sendall(line.encode("utf-8") + b"\n")

    def _recv_line(self) -> str:
        if self._reader is None:
            raise HarnessError("DOSBox-X MCP reader is not available")
        raw = self._reader.readline()
        if not raw:
            raise ConnectionError("DOSBox-X MCP closed the connection")
        line = raw.decode("utf-8", errors="replace").rstrip("\r\n")
        self._log("recv", line=line)
        return line

    def _check_exec(self, payload: str) -> str:
        first = payload.strip().split(None, 1)[0].upper() if payload.strip() else ""
        if first in RESUME_EXEC or first in READ_ONLY_EXEC or first in SHUTDOWN_EXEC:
            return first
        raise HarnessError(
            f"refusing non-read-only debugger command: {first or '<empty>'}"
        )

    def send_no_wait(self, command: str, payload: str = "") -> tuple[int, str, str]:
        """Send a request and return (id, line, sent_at) without reading a reply.

        Used only for EXEC QUIT, whose handler throws before SendResponse().
        """
        command = command.upper()
        if command not in {"PING", "BREAK", "EXEC"}:
            raise HarnessError(f"unsupported MCP command: {command}")
        if command == "EXEC":
            self._check_exec(payload)
        with self._lock:
            self._request_id += 1
            rid = self._request_id
        line = f"REQ {rid} {command}"
        if command == "EXEC":
            line += f" {payload}"
        sent_at = utc_now()
        self._send_line(line)
        return rid, line, sent_at

    def request(
        self, command: str, payload: str = "", timeout: float | None = None
    ) -> Response:
        command = command.upper()
        if command not in {"PING", "BREAK", "EXEC"}:
            raise HarnessError(f"unsupported MCP command: {command}")
        if command == "EXEC":
            self._check_exec(payload)
        rid, line, sent_at = self.send_no_wait(command, payload)

        deadline = time.monotonic() + (timeout or self.socket_timeout)
        try:
            first = self._recv_line()
        except socket.timeout as exc:
            raise HarnessError(f"timed out waiting for BEGIN {rid}") from exc
        prefix = f"BEGIN {rid} "
        if not first.startswith(prefix):
            raise HarnessError(f"unexpected response header: {first!r}")
        ok = first[len(prefix) :].strip() == "OK"
        lines: list[str] = []
        while True:
            if time.monotonic() > deadline:
                raise HarnessError(f"timed out waiting for END {rid}")
            try:
                line = self._recv_line()
            except socket.timeout as exc:
                raise HarnessError(f"timed out waiting for END {rid}") from exc
            if line == f"END {rid}":
                break
            lines.append(line)
        return Response(
            request_id=rid,
            command=command,
            payload=payload,
            ok=ok,
            lines=lines,
            sent_at=sent_at,
            received_at=utc_now(),
        )

    def ping(self) -> Response:
        return self.request("PING")

    def break_(self) -> Response:
        return self.request("BREAK")

    def run(self) -> Response:
        # RUN returns immediately; use BREAK later to stop the guest again.
        return self.request("EXEC", "RUN")

    def exec(self, command: str) -> Response:
        return self.request("EXEC", command)

    def ev(self, names: Iterable[str]) -> Response:
        return self.exec("EV " + " ".join(names))

    def memread(self, seg: int, off: int, length: int) -> Response:
        if not 1 <= length <= MEMREAD_MAX:
            raise HarnessError(f"MEMREAD length {length} outside 1..{MEMREAD_MAX}")
        if not 0 <= seg <= 0xFFFF or not 0 <= off <= 0xFFFF:
            raise HarnessError("MEMREAD seg/off must be 16-bit")
        if off + length > 0x10000:
            raise HarnessError("MEMREAD must not cross a 64 KiB segment boundary")
        if seg * 16 + off + length > 0xA0000:
            raise HarnessError("MEMREAD must stay below A0000h")
        return self.exec(f"MEMREAD {seg:04X}:{off:04X} {length:X}")


def parse_ev(response: Response) -> dict[str, int]:
    """Parse the two-line EV response form used by DOSBox-X."""
    if not response.ok:
        raise HarnessError(f"EV failed: {response.joined}")
    header: str | None = None
    values: list[int] | None = None
    for line in response.lines:
        m = EV_HEADER_RE.match(line)
        if m:
            header = m.group(1)
            continue
        if header is not None and line.strip():
            values = [int(x, 16) for x in line.split()]
            break
    if header is None or values is None:
        raise HarnessError(f"could not parse EV response: {response.lines!r}")
    names = header.split()
    if len(names) != len(values):
        raise HarnessError(
            f"EV name/value count mismatch: {names!r} vs {values!r}"
        )
    return dict(zip(names, values))


def parse_memread(response: Response, expected_len: int | None = None) -> bytes:
    if not response.ok:
        raise HarnessError(f"MEMREAD failed: {response.joined}")
    for line in response.lines:
        m = MEMREAD_RE.match(line)
        if not m:
            continue
        seg, off, length, hexdata = m.groups()
        data = bytes.fromhex(hexdata)
        if len(data) != int(length, 16):
            raise HarnessError(
                f"MEMREAD length mismatch: LEN={length} but {len(data)} bytes"
            )
        if expected_len is not None and len(data) != expected_len:
            raise HarnessError(
                f"MEMREAD expected {expected_len} bytes, got {len(data)}"
            )
        return data
    raise HarnessError(f"no MEMREAD line in response: {response.lines!r}")


def chunk_memory_dump(
    server: MCPServer, seg: int, off: int, length: int, chunk: int = SAFE_CHUNK
) -> tuple[bytes, dict[str, Any]]:
    """Read a bounded memory range in <=200-byte chunks. Read-only."""
    if chunk < 1 or chunk > MEMREAD_MAX:
        raise HarnessError(f"chunk {chunk} outside 1..{MEMREAD_MAX}")
    if off + length > 0x10000:
        raise HarnessError("dump must not cross a 64 KiB segment boundary")
    pieces: list[bytes] = []
    meta: list[dict[str, Any]] = []
    done = 0
    while done < length:
        n = min(chunk, length - done)
        response = server.memread(seg, off + done, n)
        data = parse_memread(response, n)
        pieces.append(data)
        meta.append(
            {
                "seg": f"{seg:04X}",
                "off": f"{off + done:04X}",
                "length": n,
                "request_id": response.request_id,
                "sha256": sha256_bytes(data),
            }
        )
        done += n
    blob = b"".join(pieces)
    if len(blob) != length:
        raise HarnessError(f"dump length mismatch: {len(blob)} != {length}")
    return blob, {
        "seg": f"{seg:04X}",
        "start_off": f"{off:04X}",
        "length": length,
        "chunk_max": chunk,
        "chunks": meta,
    }


def write_dump(out_dir: Path, name: str, blob: bytes, meta: dict[str, Any]) -> dict[str, Any]:
    out_dir.mkdir(parents=True, exist_ok=True)
    bin_path = out_dir / f"{name}.bin"
    json_path = out_dir / f"{name}.json"
    bin_path.write_bytes(blob)
    digest = sha256_bytes(blob)
    meta = {**meta, "sha256": digest, "binary": str(bin_path)}
    json_path.write_text(json.dumps(meta, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    return {**meta, "metadata": str(json_path)}


def find_quit_confirmation_window(timeout: float = 15.0) -> int:
    """Find the *visible* zenity quit-confirmation window.

    DOSBox-X CheckQuit() uses tinyfd_messageBox(..., "yesno", ...) and zenity
    is installed here. The hidden 1x1 zenity helper windows must be ignored.
    """
    pattern = re.compile(
        r'0x([0-9a-f]+) "' + re.escape(QUIT_DIALOG_TITLE)
        + r'": \("zenity" "zenity"\)'
    )
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        tree = subprocess.run(
            ["xwininfo", "-root", "-tree"], capture_output=True, text=True
        ).stdout
        for match in pattern.finditer(tree):
            wid = int(match.group(1), 16)
            info = subprocess.run(
                ["xwininfo", "-id", hex(wid)], capture_output=True, text=True
            ).stdout
            if "Map State: IsViewable" not in info:
                continue
            w = re.search(r"Width:\s+(\d+)", info)
            h = re.search(r"Height:\s+(\d+)", info)
            if w and h and int(w.group(1)) > 100 and int(h.group(1)) > 100:
                return wid
        time.sleep(0.1)
    raise HarnessError(f"visible {QUIT_DIALOG_TITLE!r} dialog not found")


def confirm_quit_dialog(timeout: float = 15.0) -> dict[str, Any]:
    """Confirm the standard DOSBox-X quit warning with Return (= Yes).

    This does not guess at game keys. It targets only the zenity dialog created
    by CheckQuit() for EXEC QUIT and uses the default Yes button. The isolated
    zenity --question check returned status 0 for Return.
    """
    wid = find_quit_confirmation_window(timeout)
    x11 = ctypes.CDLL("libX11.so.6")
    xtst = ctypes.CDLL("libXtst.so.6")
    x11.XOpenDisplay.restype = ctypes.c_void_p
    x11.XOpenDisplay.argtypes = [ctypes.c_char_p]
    x11.XSetInputFocus.argtypes = [
        ctypes.c_void_p, ctypes.c_ulong, ctypes.c_int, ctypes.c_ulong
    ]
    x11.XGetInputFocus.argtypes = [
        ctypes.c_void_p, ctypes.POINTER(ctypes.c_ulong), ctypes.POINTER(ctypes.c_int)
    ]
    x11.XSync.argtypes = [ctypes.c_void_p, ctypes.c_int]
    x11.XKeysymToKeycode.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
    x11.XKeysymToKeycode.restype = ctypes.c_uint
    x11.XFlush.argtypes = [ctypes.c_void_p]
    x11.XCloseDisplay.argtypes = [ctypes.c_void_p]
    xtst.XTestFakeKeyEvent.argtypes = [
        ctypes.c_void_p, ctypes.c_uint, ctypes.c_int, ctypes.c_ulong
    ]

    display = x11.XOpenDisplay(None)
    if not display:
        raise HarnessError("X11 display unavailable for quit confirmation")
    try:
        x11.XSetInputFocus(display, wid, 2, 0)
        x11.XSync(display, 0)
        focused = ctypes.c_ulong()
        revert = ctypes.c_int()
        x11.XGetInputFocus(display, ctypes.byref(focused), ctypes.byref(revert))
        if focused.value != wid:
            raise HarnessError(
                f"quit dialog {hex(wid)} did not receive focus (focus={hex(focused.value)})"
            )
        keycode = x11.XKeysymToKeycode(display, XK_RETURN)
        if not keycode:
            raise HarnessError("X11 Return keysym unavailable")
        xtst.XTestFakeKeyEvent(display, keycode, 1, 0)
        xtst.XTestFakeKeyEvent(display, keycode, 0, 0)
        x11.XFlush(display)
    finally:
        x11.XCloseDisplay(display)
    return {
        "window": hex(wid),
        "title": QUIT_DIALOG_TITLE,
        "key": "Return",
        "meaning": "default Yes in zenity --question",
    }


@dataclass
class DosBoxProcess:
    process: subprocess.Popen
    master_fd: int
    log_path: Path
    drainer: threading.Thread
    _stop: threading.Event = field(default_factory=threading.Event)

    @staticmethod
    def launch(
        dosbox: str = DEFAULT_DOSBOX,
        config: str = DEFAULT_CONFIG,
        stage: str = DEFAULT_STAGE,
        extra_args: Iterable[str] = (),
        log_path: Path | None = None,
    ) -> "DosBoxProcess":
        exe = Path(stage) / "SCORCH.EXE"
        if not exe.is_file():
            raise HarnessError(f"staged EXE missing: {exe}")
        if log_path is None:
            log_path = Path("/tmp/opencode/capture/dosbox-stderr.log")
        log_path.parent.mkdir(parents=True, exist_ok=True)
        master_fd, slave_fd = os.openpty()
        log_file = log_path.open("ab", buffering=0)
        args = [
            dosbox,
            "-conf",
            config,
            "-break-start",
            *extra_args,
            "-c",
            r"C:\SCORCH.EXE",
        ]

        def drain() -> None:
            while not self_stop.is_set():
                try:
                    readable, _, _ = select.select([master_fd], [], [], 0.2)
                except OSError:
                    break
                if not readable:
                    continue
                try:
                    data = os.read(master_fd, 65536)
                except OSError:
                    break
                if not data:
                    break
                log_file.write(data)

        self_stop = threading.Event()
        proc = subprocess.Popen(
            args,
            stdin=slave_fd,
            stdout=slave_fd,
            stderr=slave_fd,
            start_new_session=True,
            close_fds=True,
        )
        os.close(slave_fd)
        drainer = threading.Thread(target=drain, daemon=True, name="dosbox-pty-drainer")
        drainer.start()
        return DosBoxProcess(proc, master_fd, log_path, drainer, self_stop)

    def wait(self, timeout: float = 20.0) -> int:
        return self.process.wait(timeout=timeout)

    def quit_via_mcp(
        self,
        server: MCPServer,
        timeout: float = 30.0,
        debugger_state: dict[str, Any] | None = None,
    ) -> dict[str, Any]:
        """Graceful shutdown: EXEC QUIT + standard quit-warning confirmation.

        No SIGTERM or SIGKILL is used. Source facts:
        - debug_mcp.cpp ProcessControlCommand() sends a framed response only
          after DEBUG_ExecuteCommand() returns.
        - debug.cpp ParseCommand("QUIT") calls DoKillSwitch().
        - sdlmain.cpp KillSwitch() calls CheckQuit() and then `throw 1`.
        Therefore no BEGIN/END response is expected; the evidence is the
        zenity confirmation, MCP EOF and poll() == 0.
        """
        poll_before = self.process.poll()
        if poll_before is not None:
            raise HarnessError(f"DOSBox-X already exited before QUIT: {poll_before}")

        rid, request_line, sent_at = server.send_no_wait("EXEC", "QUIT")
        evidence: dict[str, Any] = {
            "method": "EXEC QUIT + quit-warning confirmation",
            "request_id": rid,
            "request_line": request_line,
            "sent_at": sent_at,
            "process": {
                "pid": self.process.pid,
                "pgid": os.getpgid(self.process.pid),
                "poll_before": poll_before,
            },
            "debugger_state": debugger_state or {},
            "framed_response": None,
            "response_lines": [],
            "mcp_eof": False,
            "confirmation": None,
            "exit_code": None,
            "poll_after": None,
            "signals_sent": [],
        }
        if server.logger:
            server.logger.log("quit_request", line=request_line, id=rid, pid=self.process.pid,
                              poll=poll_before, debugger_state=debugger_state or {})

        evidence["confirmation"] = confirm_quit_dialog(timeout=timeout)
        if server.logger:
            server.logger.log("quit_confirmation", **evidence["confirmation"])

        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            rc = self.process.poll()
            if rc is not None:
                break
            time.sleep(0.1)
        rc = self.process.poll()
        evidence["poll_after"] = rc
        evidence["exit_code"] = rc
        if rc is None:
            raise HarnessError("EXEC QUIT confirmed but DOSBox-X process did not exit")

        # The throw path skips SendResponse(); collect whatever the socket gave us.
        read_deadline = time.monotonic() + min(5.0, timeout)
        while time.monotonic() < read_deadline:
            try:
                evidence["response_lines"].append(server._recv_line())
            except ConnectionError:
                evidence["mcp_eof"] = True
                break
            except socket.timeout:
                break
        if evidence["response_lines"]:
            first = evidence["response_lines"][0]
            if first.startswith(f"BEGIN {rid} "):
                evidence["framed_response"] = evidence["response_lines"]

        if server.logger:
            server.logger.log(
                "quit_response",
                id=rid,
                lines=evidence["response_lines"],
                framed_response=evidence["framed_response"],
                mcp_eof=evidence["mcp_eof"],
                exit_code=rc,
                poll_after=rc,
            )
        server.disconnect()
        self.logger_note(
            f"shutdown=EXEC_QUIT exit_code={rc} mcp_eof={evidence['mcp_eof']} "
            f"framed_response={evidence['framed_response'] is not None}"
        )
        if rc != 0:
            raise HarnessError(f"graceful QUIT exited with status {rc}")
        if not evidence["mcp_eof"]:
            raise HarnessError("graceful QUIT did not close the MCP connection")
        return evidence

    def logger_note(self, message: str) -> None:
        path = self.log_path.with_suffix(".events.log")
        with path.open("a", encoding="utf-8") as f:
            f.write(f"{utc_now()} {message}\n")

    def close_handles(self) -> None:
        """Stop log draining and close local handles without signaling DOSBox-X.

        This is intentionally not a shutdown mechanism. Graceful shutdown is
        only `quit_via_mcp()`. The harness must not send SIGTERM/SIGKILL.
        """
        self._stop.set()
        try:
            os.close(self.master_fd)
        except OSError:
            pass
        self.master_fd = -1
        self.drainer.join(timeout=2)


def build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--host", default=DEFAULT_HOST)
    p.add_argument("--port", type=int, default=DEFAULT_PORT)
    p.add_argument("--out", type=Path, default=Path("/tmp/opencode/capture/harness"))
    p.add_argument("--timeout", type=float, default=20.0)
    p.add_argument("--connect-timeout", type=float, default=60.0)
    sub = p.add_subparsers(dest="action", required=True)

    sub.add_parser("ping", help="wait for one DOSBox-X connection and PING")

    dump = sub.add_parser("dump", help="read a bounded memory range in 200-byte chunks")
    dump.add_argument("--seg", required=True)
    dump.add_argument("--off", required=True)
    dump.add_argument("--length", type=int, required=True)
    dump.add_argument("--name", default="dump")

    ev = sub.add_parser("ev", help="evaluate debugger expressions")
    ev.add_argument("names", nargs="+")

    mr = sub.add_parser("memread", help="read 1..256 bytes")
    mr.add_argument("--seg", required=True)
    mr.add_argument("--off", required=True)
    mr.add_argument("--length", type=int, required=True)

    return p


def main(argv: list[str] | None = None) -> int:
    args = build_parser().parse_args(argv)
    out_dir = args.out
    logger = JsonlLogger(out_dir / "mcp.jsonl")
    server = MCPServer(args.host, args.port, logger, args.timeout)
    try:
        server.wait_for_connection(args.connect_timeout)
        if args.action == "ping":
            response = server.ping()
            print(response.joined)
            return 0 if response.ok else 1
        if args.action == "ev":
            response = server.ev(args.names)
            print(response.joined)
            return 0 if response.ok else 1
        if args.action == "memread":
            response = server.memread(
                int(args.seg, 16), int(args.off, 16), args.length
            )
            print(response.joined)
            return 0 if response.ok else 1
        if args.action == "dump":
            blob, meta = chunk_memory_dump(
                server, int(args.seg, 16), int(args.off, 16), args.length
            )
            result = write_dump(out_dir, args.name, blob, meta)
            print(json.dumps(result, indent=2, sort_keys=True))
            return 0
        raise HarnessError(f"unhandled action: {args.action}")
    except (HarnessError, ConnectionError, OSError, ValueError) as exc:
        logger.log("error", message=str(exc))
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2
    finally:
        server.close()


if __name__ == "__main__":
    raise SystemExit(main())
