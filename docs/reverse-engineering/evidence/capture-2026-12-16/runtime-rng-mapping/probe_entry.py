import json, os, sys, time
from pathlib import Path
sys.path.insert(0, 'tools/capture')
from capture_harness import MCPServer, JsonlLogger, DosBoxProcess, parse_ev, sha256_file, DEFAULT_CONFIG, DEFAULT_DOSBOX, DEFAULT_STAGE

out = Path('/tmp/opencode/capture/runtime-rng-mapping')
out.mkdir(parents=True, exist_ok=True)
log = JsonlLogger(out / 'probe_entry.jsonl')
s = MCPServer('127.0.0.1', 58991, log, socket_timeout=10)
s.start()
p = DosBoxProcess.launch(dosbox=DEFAULT_DOSBOX, config=DEFAULT_CONFIG, stage=DEFAULT_STAGE, log_path=out/'probe_entry.pty.log')
try:
    s.wait_for_connection(30)
    print('connected', flush=True)
    # at break-start it should be stopped
    r = s.ping(); print('PING', r.ok, r.lines, flush=True)
    ev = s.ev(['CS','IP','DS','ES','SS','SP','BP','SI','DI','AX','BX','CX','DX'])
    regs = parse_ev(ev)
    print('REGS', regs, flush=True)
    # read bytes at CS:IP
    mr = s.memread(regs['CS'], regs['IP'], 16)
    print('ENTRY_BYTES', mr.lines, flush=True)
    # also read PSP-ish? DS usually points to PSP at entry
    mr2 = s.memread(regs['DS'], 0, 32)
    print('DS0', mr2.lines, flush=True)
    # graceful quit
    shutdown = p.quit_via_mcp(s, timeout=30, debugger_state=regs)
    print('QUIT', shutdown['exit_code'], shutdown['mcp_eof'], flush=True)
    (out/'probe_entry_result.json').write_text(json.dumps({'regs':regs,'shutdown':{'exit_code':shutdown['exit_code'],'mcp_eof':shutdown['mcp_eof'],'request':shutdown['request_line'],'response':shutdown['response_lines']}}, indent=2), encoding='utf-8')
finally:
    s.close()
    p.close_handles()
