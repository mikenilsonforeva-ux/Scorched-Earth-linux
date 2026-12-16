import json, os, sys, time, subprocess, select, threading
from pathlib import Path
sys.path.insert(0, 'tools/capture')
from capture_harness import MCPServer, JsonlLogger, DosBoxProcess, parse_ev, DEFAULT_CONFIG, DEFAULT_DOSBOX, DEFAULT_STAGE

out = Path('/tmp/opencode/capture/runtime-rng-mapping')
out.mkdir(parents=True, exist_ok=True)
log = JsonlLogger(out / 'map_check.jsonl')
s = MCPServer('127.0.0.1', 58991, log, socket_timeout=10)
s.start()

master_fd, slave_fd = os.openpty()
pty_log = open(out/'map_check.pty.log','ab',buffering=0)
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
    process=proc; log_path=out/'map_check.pty.log'; master_fd=master_fd; drainer=th; _stop=stop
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
    data=b''; remaining=length; cur=off
    while remaining>0:
        n=min(200,remaining)
        r=s.exec(f"MEMREAD {seg:04X}:{cur:04X} {n:X}")
        if not r.ok: raise RuntimeError(r.lines)
        line=[l for l in r.lines if l.startswith('DEBUG: MEMREAD')][0]
        data += bytes.fromhex(line.split('HEX=')[1])
        cur += n; remaining -= n
    return data

# static bytes from file
exe=open('/tmp/scorch/SCORCH.EXE','rb').read(); load=0x6a00
header_ss = exe[14]|(exe[15]<<8)
header_cs = exe[22]|(exe[23]<<8)
header_ip = exe[20]|(exe[21]<<8)
reloc_count=exe[6]|(exe[7]<<8); reloc_off=exe[24]|(exe[25]<<8)
relocs=set()
for i in range(reloc_count):
    o=reloc_off+i*4
    off=exe[o]|(exe[o+1]<<8); seg=exe[o+2]|(exe[o+3]<<8)
    relocs.add(load + seg*16 + off)

def static_bytes(seg,off,n):
    s=load + (seg-0x1000)*16 + off
    return exe[s:s+n], [((s+i) in relocs) for i in range(n)]

def apply_relocs_for_loadseg(seg,off,n,load_seg):
    # returns expected bytes in memory when loaded at load_seg
    raw, isrel = static_bytes(seg,off,n)
    out=list(raw)
    # reloc entries are word locations pointing to segment values that get +load_seg
    # In our file, reloc list gives locations; we already know which byte offsets are reloc.
    # But reloc applies to a 16-bit word (segment). The reloc table marks the word's address.
    # Our isrel marks byte addresses present in reloc table; need to handle word.
    # Build set of reloc word addresses
    reloc_words=set()
    for i in range(reloc_count):
        o=reloc_off+i*4
        offv=exe[o]|(exe[o+1]<<8); segv=exe[o+2]|(exe[o+3]<<8)
        reloc_words.add(load + segv*16 + offv)
    s=load + (seg-0x1000)*16 + off
    for i in range(0,n-1):
        addr=s+i
        if addr in reloc_words:
            # little endian word
            w = raw[i] | (raw[i+1]<<8)
            w2 = (w + load_seg) & 0xFFFF
            out[i]=w2 & 0xFF
            out[i+1]=(w2>>8)&0xFF
    return bytes(out)

try:
    peer=s.wait_for_connection(30)
    print('connected',peer,flush=True)
    time.sleep(8)
    s.break_()
    ev=s.ev(['CS','IP','DS','ES','SS','SP','BP','SI','DI','AX','BX','CX','DX'])
    regs=parse_ev(ev)
    print('REGS',regs,flush=True)
    log.log('regs',regs=regs)

    load_seg = (regs['SS'] - header_ss) & 0xFFFF
    print('header_ss',hex(header_ss),'runtime_ss',hex(regs['SS']),'load_seg',hex(load_seg),flush=True)
    log.log('load_seg', header_ss=header_ss, runtime_ss=regs['SS'], load_seg=load_seg, header_cs=header_cs, header_ip=header_ip)

    # map static 1000:0000 -> load_seg:0000
    def rt(static_seg, static_off):
        return ((load_seg + (static_seg - 0x1000)) & 0xFFFF, static_off)

    init_rt_seg, init_rt_off = rt(0x3bf9, 0x0004)
    caller_rt_seg, caller_rt_off = rt(0x33a1, 0x01de)
    caller_fn_seg, caller_fn_off = rt(0x33a1, 0x001d)
    print('init_rt', hex(init_rt_seg), hex(init_rt_off), flush=True)
    print('caller_site_rt', hex(caller_rt_seg), hex(caller_rt_off), flush=True)
    print('caller_fn_rt', hex(caller_fn_seg), hex(caller_fn_off), flush=True)

    # read memory at computed locations
    init_mem = read_block(init_rt_seg, init_rt_off, 48)
    init_expected = apply_relocs_for_loadseg(0x3bf9,0x0004,48,load_seg)
    init_static_raw,_ = static_bytes(0x3bf9,0x0004,48)
    print('INIT mem == expected_relocated:', init_mem == init_expected, flush=True)
    print('INIT mem:', init_mem.hex(), flush=True)
    print('INIT exp:', init_expected.hex(), flush=True)
    print('INIT raw:', init_static_raw.hex(), flush=True)

    caller_mem = read_block(caller_rt_seg-0, (caller_rt_off-0x10), 64) # read around call site
    caller_expected = apply_relocs_for_loadseg(0x33a1, 0x01ce, 64, load_seg)
    print('CALLER mem == expected:', caller_mem == caller_expected, flush=True)
    print('CALLER mem:', caller_mem.hex(), flush=True)
    print('CALLER exp:', caller_expected.hex(), flush=True)

    # also verify entry point bytes: runtime load_seg:0000 should match relocated 1000:0000
    entry_mem = read_block(load_seg + header_cs, header_ip, 16)
    entry_expected = apply_relocs_for_loadseg(0x1000, 0x0000, 16, load_seg)
    print('ENTRY mem == expected:', entry_mem == entry_expected, flush=True)
    print('ENTRY mem:', entry_mem.hex(), flush=True)
    print('ENTRY exp:', entry_expected.hex(), flush=True)

    result = {
        'regs': regs,
        'header': {'ss':header_ss,'cs':header_cs,'ip':header_ip,'load_start':load},
        'load_seg': load_seg,
        'mapping_formula': 'runtime_seg = load_seg + (static_seg - 0x1000); runtime_off = static_off',
        'init_static': '3bf9:0004',
        'init_runtime': f'{init_rt_seg:04X}:{init_rt_off:04X}',
        'caller_static': '33a1:01de',
        'caller_runtime': f'{caller_rt_seg:04X}:{caller_rt_off:04X}',
        'caller_fn_static': '33a1:001d',
        'caller_fn_runtime': f'{caller_fn_seg:04X}:{caller_fn_off:04X}',
        'init_match': init_mem == init_expected,
        'caller_match': caller_mem == caller_expected,
        'entry_match': entry_mem == entry_expected,
        'init_mem_hex': init_mem.hex(),
        'init_expected_hex': init_expected.hex(),
        'caller_mem_hex': caller_mem.hex(),
        'caller_expected_hex': caller_expected.hex(),
    }
    (out/'map_check_result.json').write_text(json.dumps(result,indent=2),encoding='utf-8')
    print('RESULT_JSON_WRITTEN',flush=True)

    shutdown=d.quit_via_mcp(s, timeout=30, debugger_state=regs)
    print('QUIT',shutdown['exit_code'],shutdown['mcp_eof'],flush=True)
finally:
    try: s.close()
    except: pass
    d.close_handles()
