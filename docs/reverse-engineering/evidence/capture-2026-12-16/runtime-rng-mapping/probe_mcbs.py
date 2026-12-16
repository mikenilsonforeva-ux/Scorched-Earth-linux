import json, os, sys, time
from pathlib import Path
sys.path.insert(0, 'tools/capture')
from capture_harness import MCPServer, JsonlLogger, DosBoxProcess, parse_ev, DEFAULT_CONFIG, DEFAULT_DOSBOX, DEFAULT_STAGE

out = Path('/tmp/opencode/capture/runtime-rng-mapping')
out.mkdir(parents=True, exist_ok=True)
log = JsonlLogger(out / 'probe_mcbs.jsonl')
s = MCPServer('127.0.0.1', 58991, log, socket_timeout=10)
s.start()
p = DosBoxProcess.launch(dosbox=DEFAULT_DOSBOX, config=DEFAULT_CONFIG, stage=DEFAULT_STAGE, log_path=out/'probe_mcbs.pty.log')
try:
    s.wait_for_connection(30)
    print('connected', flush=True)
    s.ping()
    s.break_()
    ev = s.ev(['CS','IP','DS','ES','SS','SP','BP','SI','DI','AX','BX','CX','DX'])
    regs = parse_ev(ev)
    print('REGS', regs, flush=True)
    # try DOS MCBS / DOS KERN
    for cmd in ['DOS MCBS', 'DOS KERN']:
        r = s.exec(cmd)
        print('CMD', cmd, 'ok=', r.ok, 'lines=', len(r.lines), flush=True)
        for line in r.lines[:60]:
            print(' ', line, flush=True)
    shutdown = p.quit_via_mcp(s, timeout=30, debugger_state=regs)
    print('QUIT', shutdown['exit_code'], shutdown['mcp_eof'], flush=True)
    (out/'probe_mcbs_result.json').write_text(json.dumps({'regs':regs}, indent=2), encoding='utf-8')
finally:
    s.close()
    p.close_handles()
