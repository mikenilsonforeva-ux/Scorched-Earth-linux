#!/usr/bin/env python3
"""Offline tests for the reconstructed read-only DOSBox-X MCP capture harness.

No DOSBox-X process is started. A tiny fake TCP client drives the MCP server.
Checks response framing, PING/BREAK/EXEC, the command guard, 200-byte MEMREAD
chunking, binary dump SHA-256, reconnect, and timeout handling.
"""

from __future__ import annotations

import json
import socket
import tempfile
import threading
import time
from pathlib import Path

from capture_harness import (
    HarnessError,
    JsonlLogger,
    MCPServer,
    Response,
    chunk_memory_dump,
    parse_ev,
    parse_memread,
    sha256_bytes,
    write_dump,
)


def ephemeral_server(td: Path) -> MCPServer:
    probe = MCPServer("127.0.0.1", 0, JsonlLogger(td / "probe.jsonl"))
    probe.start()
    assert probe._sock is not None
    port = probe._sock.getsockname()[1]
    probe.close()
    server = MCPServer(
        "127.0.0.1", port, JsonlLogger(td / "log.jsonl"), socket_timeout=0.3
    )
    server.start()
    return server


def fake_dosbox(
    client: socket.socket, server: MCPServer, script: list[tuple[str, str]]
) -> None:
    reader = client.makefile("rb")
    for expected, reply in script:
        raw = reader.readline()
        if not raw:
            raise AssertionError("MCP server closed before fake DOSBox-X reply")
        line = raw.decode().rstrip("\r\n")
        assert line == expected, (line, expected)
        rid = line.split()[1]
        client.sendall((reply.replace("{id}", rid) + "\n").encode())


def test_response_framing_ping_break_exec() -> None:
    with tempfile.TemporaryDirectory() as td:
        server = ephemeral_server(Path(td))
        client = socket.create_connection(("127.0.0.1", server.port), timeout=2)
        server.wait_for_connection(timeout=2)
        script = [
            ("REQ 1 PING", "BEGIN {id} OK\nPONG\nEND {id}"),
            ("REQ 2 BREAK", "BEGIN {id} OK\nEND {id}"),
            (
                "REQ 3 EXEC EV CS DS IP",
                "BEGIN {id} OK\nEV of 'CS DS IP' is:\n823 575b 2020\nEND {id}",
            ),
        ]
        thread = threading.Thread(target=fake_dosbox, args=(client, server, script), daemon=True)
        thread.start()
        try:
            ping = server.ping()
            assert ping.request_id == 1 and ping.command == "PING"
            assert ping.ok and ping.lines == ["PONG"]

            brk = server.break_()
            assert brk.request_id == 2 and brk.command == "BREAK"
            assert brk.ok and brk.lines == []

            ev = server.ev(["CS", "DS", "IP"])
            assert ev.request_id == 3 and ev.command == "EXEC"
            assert ev.payload == "EV CS DS IP"
            assert ev.ok and parse_ev(ev) == {"CS": 0x823, "DS": 0x575B, "IP": 0x2020}
        finally:
            server.close()
            client.close()
            thread.join(timeout=2)


def test_safe_command_list() -> None:
    with tempfile.TemporaryDirectory() as td:
        server = ephemeral_server(Path(td))
        try:
            for good in ("EV CS", "MEMREAD 575B:0 10", "BPLIST", "BP 1234:0004", "RUN",
                         "RUNWATCH", "VRT", "QUIT"):
                server._check_exec(good)
            forbidden = (
                "SM 575b:0 1 00",
                "SR AX 1",
                "MEMDUMPBIN 575b:0 4 x.bin",
                "MEMWRITE 575b:0 1 00",
                "W 575b:0 00",
                "E 575b:0",
                "UNKNOWN 1",
                "",
            )
            for bad in forbidden:
                try:
                    server.exec(bad)
                except HarnessError:
                    continue
                raise AssertionError(f"unsafe command accepted: {bad!r}")
        finally:
            server.close()


def test_ev_and_memread_parsers() -> None:
    ev = Response(
        1,
        "EXEC",
        "EV CS DS IP",
        True,
        ["EV of 'CS DS IP' is:", "823 575b 2020"],
    )
    assert parse_ev(ev) == {"CS": 0x823, "DS": 0x575B, "IP": 0x2020}
    payload = "DEADBEEF"
    mr = Response(
        2,
        "EXEC",
        "MEMREAD 575B:0000 4",
        True,
        [f"DEBUG: MEMREAD 575B:0000 LEN=0004 HEX={payload}"],
    )
    assert parse_memread(mr, 4) == bytes.fromhex(payload)
    bad = Response(3, "EXEC", "MEMREAD 575B:0000 4", False, ["DEBUG: error"])
    try:
        parse_memread(bad, 4)
    except HarnessError:
        pass
    else:
        raise AssertionError("failed MEMREAD parsed as success")


def test_chunking_dump_and_sha256() -> None:
    with tempfile.TemporaryDirectory() as td:
        td_path = Path(td)
        server = ephemeral_server(td_path)
        client = socket.create_connection(("127.0.0.1", server.port), timeout=2)
        server.wait_for_connection(timeout=2)
        data = bytes((i % 251 for i in range(500)))
        requests = [
            "REQ 1 EXEC MEMREAD 575B:EA12 C8",
            "REQ 2 EXEC MEMREAD 575B:EADA C8",
            "REQ 3 EXEC MEMREAD 575B:EBA2 64",
        ]
        script: list[tuple[str, str]] = []
        for i, request in enumerate(requests, 1):
            chunk = data[(i - 1) * 200 : i * 200]
            off = 0xEA12 + (i - 1) * 200
            script.append(
                (
                    request,
                    "BEGIN {id} OK\n"
                    f"DEBUG: MEMREAD 575B:{off:04X} LEN={len(chunk):04X} "
                    f"HEX={chunk.hex().upper()}\nEND {{id}}",
                )
            )
        thread = threading.Thread(target=fake_dosbox, args=(client, server, script), daemon=True)
        thread.start()
        try:
            blob, meta = chunk_memory_dump(server, 0x575B, 0xEA12, 500)
            assert blob == data
            assert len(meta["chunks"]) == 3
            assert all(chunk["length"] <= 200 for chunk in meta["chunks"])
            result = write_dump(td_path, "r250", blob, meta)
            assert result["sha256"] == sha256_bytes(data)
            assert Path(result["binary"]).read_bytes() == data
            saved = json.loads(Path(result["metadata"]).read_text())
            assert saved["sha256"] == result["sha256"]
            assert saved["chunk_max"] == 200
        finally:
            server.close()
            client.close()
            thread.join(timeout=2)


def test_reconnect() -> None:
    with tempfile.TemporaryDirectory() as td:
        server = ephemeral_server(Path(td))
        client1 = socket.create_connection(("127.0.0.1", server.port), timeout=2)
        peer1 = server.wait_for_connection(timeout=2)
        assert peer1[0] == "127.0.0.1"
        client1.sendall(b"BEGIN 1 OK\nPONG\nEND 1\n")
        server.disconnect()
        client1.close()
        client2 = socket.create_connection(("127.0.0.1", server.port), timeout=2)
        peer2 = server.wait_for_connection(timeout=2)
        assert peer2[0] == "127.0.0.1"
        assert server.connected
        server.logger.log("reconnect", peer=list(peer2))
        client2.close()
        server.close()


def test_timeouts() -> None:
    with tempfile.TemporaryDirectory() as td:
        server = ephemeral_server(Path(td))
        try:
            server.wait_for_connection(timeout=0.2)
        except HarnessError as exc:
            assert "no DOSBox-X MCP connection" in str(exc)
        else:
            raise AssertionError("connect timeout was not reported")

        client = socket.create_connection(("127.0.0.1", server.port), timeout=2)
        server.wait_for_connection(timeout=2)

        def begin_only() -> None:
            reader = client.makefile("rb")
            line = reader.readline().decode().rstrip("\r\n")
            assert line == "REQ 1 PING"
            client.sendall(b"BEGIN 1 OK\n")

        thread = threading.Thread(target=begin_only, daemon=True)
        thread.start()
        try:
            server.request("PING", timeout=0.5)
        except HarnessError as exc:
            assert "timed out waiting for END 1" in str(exc)
        else:
            raise AssertionError("missing END frame did not time out")
        finally:
            server.close()
            client.close()
            thread.join(timeout=2)


def main() -> int:
    test_response_framing_ping_break_exec()
    test_safe_command_list()
    test_ev_and_memread_parsers()
    test_chunking_dump_and_sha256()
    test_reconnect()
    test_timeouts()
    print("capture_test: OK")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
