import json, os, sys, time, subprocess, select, threading
from pathlib import Path
sys.path.insert(0, 'tools/capture')
from capture_harness import MCPServer, JsonlLogger, DosBoxProcess, parse_ev, sha256_file, DEFAULT_CONFIG, DEFAULT_DOSBOX, DEFAULT_STAGE

SIG_INIT = bytes.fromhex('c8040000565739269a5177059acea20000ff76069a901f000059c70606ec0000')
SIG_CALL = bytes.fromhex('6a006a009a5021000083c404509a0400f92b59')
out = Path('/tmp/opencode/capture/runtime-rng-mapping')
out.mkdir(parents=True, exist_ok=True)
log = JsonlLogger(out / 'find_code.jsonl')
s = MCPServer('127.0.0.1', 58991, log, socket_timeout=10)
s.start()

# Manual launch without -break-start so game boots; then we break via MCP.
exe = Path(DEFAULT_STAGE)/'SCORCH.EXE'
assert exe.exists()
master_fd, slave_fd = os.openpty()
pty_log = open(out/'find_code.pty.log','ab',buffering=0)
args=[DEFAULT_DOSBOX,'-conf',DEFAULT_CONFIG,'-c',r'C:\SCORCH.EXE']
proc=subprocess.Popen(args, stdin=slave_fd, stdout=slave_fd, stderr=slave_fd, start_new_session=True, close_fds=True)
os.close(slave_fd)
stop=threading.Event()
def drain():
    while not stop.is_set():
        try:
            r,_,_=select.select([master_fd],[],[],0.2)
        except OSError: break
        if not r: continue
        try: data=os.read(master_fd,65536)
        except OSError: break
        if not data: break
        pty_log.write(data)
th=threading.Thread(target=drain,daemon=True); th.start()

class D:
    process=proc
    log_path=out/'find_code.pty.log'
    master_fd=master_fd
    drainer=th
    _stop=stop
    def logger_note(self,msg): pass
    def close_handles(self):
        stop.set()
        try: os.close(master_fd)
        except OSError: pass
        th.join(timeout=2)
    def quit_via_mcp(self, server, timeout=30, debugger_state=None):
        return DosBoxProcess.quit_via_mcp(self, server, timeout=timeout, debugger_state=debugger_state)
d=D()

try:
    peer=s.wait_for_connection(30)
    print('connected',peer,flush=True)
    print('ping',s.ping().lines,flush=True)
    # let it boot/run a bit
    time.sleep(8)
    print('breaking',flush=True)
    br=s.break_()
    print('break ok',br.ok,flush=True)
    ev=s.ev(['CS','IP','DS','ES','SS','SP','BP','SI','DI','AX','BX','CX','DX'])
    regs=parse_ev(ev)
    print('REGS',regs,flush=True)

    # scan memory for signature. scan segments from 0x1000 upward in 0x1000-paragraph chunks? easier scan physical ranges.
    # We'll scan by reading DS area and also scan common ranges.
    # Strategy: read PSP/MCB-like? Instead brute force scan selected segments: for seg in range(0x0, 0xA000, 0x100) read 0x200 bytes.
    found=[]
    # Focus around likely load segs: 0x01A0..0x4000 step 0x10
    for seg in range(0x00A0, 0x4000, 0x10):
        try:
            blob, meta = chunk_memory_dump(s, seg, 0, 0x200, 200)
        except Exception as e:
            continue
        idx = blob.find(SIG_INIT)
        if idx != -1:
            found.append(('SIG_INIT', seg, idx))
            print('FOUND INIT at', hex(seg), hex(idx), flush=True)
        idx2 = blob.find(SIG_CALL)
        if idx2 != -1:
            found.append(('SIG_CALL', seg, idx2))
            print('FOUND CALL at', hex(seg), hex(idx2), flush=True)
    print('FOUND_TOTAL', len(found), found, flush=True)
    (out/'find_code_result.json').write_text(json.dumps({'regs':regs,'found':found}, indent=2), encoding='utf-8')

    shutdown=d.quit_via_mcp(s, timeout=30, debugger_state=regs)
    print('QUIT',shutdown['exit_code'],shutdown['mcp_eof'],flush=True)
finally:
    try: s.close()
    except: pass
    d.close_handles()
