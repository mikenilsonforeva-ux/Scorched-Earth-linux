import json, os, sys, time, subprocess, select, threading
from pathlib import Path
sys.path.insert(0, 'tools/capture')
from capture_harness import MCPServer, JsonlLogger, DosBoxProcess, parse_ev, DEFAULT_CONFIG, DEFAULT_DOSBOX, DEFAULT_STAGE

SIG_INIT = bytes.fromhex('c8040000565739269a5177059acea20000ff76069a901f000059c70606ec0000')
SIG_CALL = bytes.fromhex('6a006a009a5021000083c404509a0400f92b59')
out = Path('/tmp/opencode/capture/runtime-rng-mapping')
out.mkdir(parents=True, exist_ok=True)
log = JsonlLogger(out / 'find_code2.jsonl')
s = MCPServer('127.0.0.1', 58991, log, socket_timeout=10)
s.start()

master_fd, slave_fd = os.openpty()
pty_log = open(out/'find_code2.pty.log','ab',buffering=0)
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
    process=proc; log_path=out/'find_code2.pty.log'; master_fd=master_fd; drainer=th; _stop=stop
    def logger_note(self,msg): pass
    def close_handles(self):
        stop.set()
        try: os.close(master_fd)
        except OSError: pass
        th.join(timeout=2)
    def quit_via_mcp(self, server, timeout=30, debugger_state=None):
        return DosBoxProcess.quit_via_mcp(self, server, timeout=timeout, debugger_state=debugger_state)
d=D()

def read_block(seg, off, length):
    # read in 200-byte chunks
    data=b''
    remaining=length
    cur=off
    while remaining>0:
        n=min(200,remaining)
        r=s.exec(f"MEMREAD {seg:04X}:{cur:04X} {n:X}")
        if not r.ok:
            return None
        line=[l for l in r.lines if l.startswith('DEBUG: MEMREAD')][0]
        hexpart=line.split('HEX=')[1]
        data += bytes.fromhex(hexpart)
        cur += n
        remaining -= n
    return data

try:
    peer=s.wait_for_connection(30)
    print('connected',peer,flush=True)
    print('ping',s.ping().lines,flush=True)
    time.sleep(8)
    s.break_()
    ev=s.ev(['CS','IP','DS','ES','SS','SP','BP','SI','DI','AX','BX','CX','DX'])
    regs=parse_ev(ev)
    print('REGS',regs,flush=True)
    log.log('regs', regs=regs)

    found=[]
    # Scan full 64k-ish windows by stepping segment; read 0x1000 bytes per segment base at offset 0.
    # Cover 0x0A00-0x9F00 step 0x100 (each 0x100 paragraphs = 0x1000 bytes)
    for seg in range(0x0A00, 0x9F00, 0x100):
        try:
            blob=read_block(seg,0,0x1000)
        except Exception:
            continue
        if blob is None:
            continue
        idx = blob.find(SIG_INIT)
        if idx != -1:
            item=('SIG_INIT', seg, idx, seg*16+idx)
            found.append(item)
            print('FOUND INIT', item, flush=True)
            log.log('found', kind='SIG_INIT', seg=seg, off=idx, linear=seg*16+idx)
        idx2 = blob.find(SIG_CALL)
        if idx2 != -1:
            item=('SIG_CALL', seg, idx2, seg*16+idx2)
            found.append(item)
            print('FOUND CALL', item, flush=True)
            log.log('found', kind='SIG_CALL', seg=seg, off=idx2, linear=seg*16+idx2)
    # also scan with offset 0x800 to catch boundary crossings
    for seg in range(0x0A00, 0x9F00, 0x100):
        try:
            blob=read_block(seg,0x800,0x1000)
        except Exception:
            continue
        if blob is None: continue
        idx = blob.find(SIG_INIT)
        if idx != -1:
            item=('SIG_INIT_off800', seg, 0x800+idx, seg*16+0x800+idx)
            found.append(item)
            print('FOUND INIT off800', item, flush=True)
        idx2 = blob.find(SIG_CALL)
        if idx2 != -1:
            item=('SIG_CALL_off800', seg, 0x800+idx2, seg*16+0x800+idx2)
            found.append(item)
            print('FOUND CALL off800', item, flush=True)
    print('FOUND_TOTAL',len(found),flush=True)
    (out/'find_code2_result.json').write_text(json.dumps({'regs':regs,'found':found}, indent=2), encoding='utf-8')

    shutdown=d.quit_via_mcp(s, timeout=30, debugger_state=regs)
    print('QUIT',shutdown['exit_code'],shutdown['mcp_eof'],flush=True)
finally:
    try: s.close()
    except: pass
    d.close_handles()
