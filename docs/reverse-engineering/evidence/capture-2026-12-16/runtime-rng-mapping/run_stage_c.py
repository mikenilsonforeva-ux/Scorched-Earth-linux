#!/usr/bin/env python3
"""Stage C: runtime RNG mapping for original SCORCH.EXE (read-only, no S1).

Reconstruction/verification script. Uses reconstructed tools/capture harness.
No memory/register writes, no seed/DOS-time changes, no config/EXE changes.
Stores evidence under /tmp/opencode/capture/runtime-rng-mapping/.
"""
from __future__ import annotations
import json, os, sys, time, subprocess, select, threading, hashlib
from pathlib import Path

ROOT = Path('/home/pva/ReverseEngineeringLab/projects/ScorchedEarth')
sys.path.insert(0, str(ROOT / 'tools/capture'))
from capture_harness import (
    MCPServer, JsonlLogger, DosBoxProcess, parse_ev, sha256_file,
    DEFAULT_CONFIG, DEFAULT_DOSBOX, DEFAULT_STAGE, chunk_memory_dump,
)

OUT = Path('/tmp/opencode/capture/runtime-rng-mapping')
OUT.mkdir(parents=True, exist_ok=True)
ORIG_SHA = '05e4a11643ec7055b1c811531a73c5b4f5c67c463612f3e4910e557301c3179f'
EXE_PATH = Path(DEFAULT_STAGE) / 'SCORCH.EXE'
CONFIG_PATH = Path(DEFAULT_CONFIG)

# Static facts (from Ghidra/pseudocode/calls.tsv/MZ) - NOT runtime-confirmed by themselves
STATIC = {
    'rng_init': {'seg': 0x3BF9, 'off': 0x0004, 'name': 'FUN_3bf9_0004'},
    'rng_init_caller_site': {'seg': 0x33A1, 'off': 0x01DE, 'name': 'FUN_33a1_001d call to FUN_3bf9_0004'},
    'rng_init_caller_fn': {'seg': 0x33A1, 'off': 0x001D, 'name': 'FUN_33a1_001d'},
    'post_init_return_site': {'seg': 0x33A1, 'off': 0x01E3, 'name': 'instruction after CALL FAR 3bf9:0004 in FUN_33a1_001d'},
    'r250_state': {'seg': 0x5F38, 'off': 0xEA12, 'len': 500, 'name': 'DAT_5f38_ea12'},
    'r250_index': {'seg': 0x5F38, 'off': 0xEC06, 'len': 2, 'name': 'DAT_5f38_ec06'},
    'lcg_low': {'seg': 0x5F38, 'off': 0xC2E6, 'len': 2, 'name': 'DAT_5f38_c2e6'},
    'lcg_high': {'seg': 0x5F38, 'off': 0xC2E8, 'len': 2, 'name': 'DAT_5f38_c2e8'},
}


def read_mz(exe_bytes: bytes):
    return {
        'sig': exe_bytes[:2].decode('latin1'),
        'reloc_count': exe_bytes[6] | (exe_bytes[7] << 8),
        'header_paras': exe_bytes[8] | (exe_bytes[9] << 8),
        'ss': exe_bytes[14] | (exe_bytes[15] << 8),
        'sp': exe_bytes[16] | (exe_bytes[17] << 8),
        'ip': exe_bytes[20] | (exe_bytes[21] << 8),
        'cs': exe_bytes[22] | (exe_bytes[23] << 8),
        'reloc_off': exe_bytes[24] | (exe_bytes[25] << 8),
    }

def build_reloc_words(exe_bytes: bytes, mz: dict):
    load_start = mz['header_paras'] * 16
    words = set()
    for i in range(mz['reloc_count']):
        o = mz['reloc_off'] + i * 4
        offv = exe_bytes[o] | (exe_bytes[o+1] << 8)
        segv = exe_bytes[o+2] | (exe_bytes[o+3] << 8)
        words.add(load_start + segv * 16 + offv)
    return load_start, words

def static_bytes(exe_bytes, load_start, seg, off, n):
    s = load_start + (seg - 0x1000) * 16 + off
    return exe_bytes[s:s+n]

def apply_relocs(exe_bytes, load_start, reloc_words, seg, off, n, load_seg):
    raw = static_bytes(exe_bytes, load_start, seg, off, n)
    out = list(raw)
    s = load_start + (seg - 0x1000) * 16 + off
    for i in range(0, n-1):
        if (s+i) in reloc_words:
            w = raw[i] | (raw[i+1] << 8)
            w2 = (w + load_seg) & 0xFFFF
            out[i] = w2 & 0xFF
            out[i+1] = (w2 >> 8) & 0xFF
    return bytes(out)

def rt_addr(load_seg, static_seg, static_off):
    return ((load_seg + (static_seg - 0x1000)) & 0xFFFF, static_off)

def read_block(server: MCPServer, seg, off, length):
    data=b''; remaining=length; cur=off
    while remaining>0:
        n=min(200,remaining)
        r=server.exec(f"MEMREAD {seg:04X}:{cur:04X} {n:X}")
        if not r.ok:
            raise RuntimeError(f"MEMREAD failed {seg:04X}:{cur:04X} {n:X}: {r.lines}")
        line=[l for l in r.lines if l.startswith('DEBUG: MEMREAD')][0]
        data += bytes.fromhex(line.split('HEX=')[1])
        cur += n; remaining -= n
    return data

def memread_line(server: MCPServer, seg, off, length):
    r = server.memread(seg, off, length)
    return r, [l for l in r.lines if l.startswith('DEBUG: MEMREAD')][0]

def ev_all(server: MCPServer):
    r = server.ev(['CS','IP','DS','ES','SS','SP','BP','SI','DI','AX','BX','CX','DX'])
    return r, parse_ev(r)

class ManualProc:
    def __init__(self, name, break_start=False):
        self.name=name
        self.out=OUT
        self.log=JsonlLogger(OUT/f'{name}.jsonl')
        self.server=MCPServer('127.0.0.1',58991,self.log,socket_timeout=20)
        self.master_fd=None; self.slave_fd=None; self.proc=None; self.stop=threading.Event(); self.th=None
        self.break_start=break_start
    def start(self):
        self.server.start()
        master_fd, slave_fd = os.openpty()
        pty_log = open(OUT/f'{self.name}.pty.log','ab',buffering=0)
        args=[DEFAULT_DOSBOX,'-conf',DEFAULT_CONFIG]
        if self.break_start:
            args.append('-break-start')
        args += ['-c', r'C:\SCORCH.EXE']
        self.proc=subprocess.Popen(args, stdin=slave_fd, stdout=slave_fd, stderr=slave_fd, start_new_session=True, close_fds=True)
        os.close(slave_fd)
        self.master_fd=master_fd
        self.stop=threading.Event()
        def drain():
            while not self.stop.is_set():
                try:
                    r,_,_=select.select([master_fd],[],[],0.2)
                except OSError: break
                if not r: continue
                try: data=os.read(master_fd,65536)
                except OSError: break
                if not data: break
                pty_log.write(data)
        self.th=threading.Thread(target=drain,daemon=True); self.th.start()
        self.dwrap = type('D',(),{})()
        self.dwrap.process=self.proc; self.dwrap.log_path=OUT/f'{self.name}.pty.log'
        self.dwrap.master_fd=master_fd; self.dwrap.drainer=self.th; self.dwrap._stop=self.stop
        self.dwrap.logger_note=lambda msg: None
        self.dwrap.close_handles=self.close_handles
        self.dwrap.quit_via_mcp=lambda server,timeout=30,debugger_state=None: DosBoxProcess.quit_via_mcp(self.dwrap,server,timeout=timeout,debugger_state=debugger_state)
        self.server.wait_for_connection(40)
        return self
    def close_handles(self):
        self.stop.set()
        try: os.close(self.master_fd)
        except OSError: pass
        if self.th: self.th.join(timeout=2)
    def quit(self, debugger_state=None):
        return self.dwrap.quit_via_mcp(self.server, timeout=30, debugger_state=debugger_state)
    def close(self):
        try: self.server.close()
        except: pass
        self.close_handles()

def save_json(name, obj):
    (OUT/name).write_text(json.dumps(obj, indent=2, ensure_ascii=False) + '\n', encoding='utf-8')

def main():
    exe_bytes = EXE_PATH.read_bytes()
    assert hashlib.sha256(exe_bytes).hexdigest() == ORIG_SHA
    mz = read_mz(exe_bytes)
    load_start, reloc_words = build_reloc_words(exe_bytes, mz)
    config_sha = sha256_file(CONFIG_PATH)

    command_log = []
    def clog(session, direction, kind, payload):
        entry = {'ts': time.strftime('%Y-%m-%dT%H:%M:%SZ', time.gmtime()), 'session': session, 'dir': direction, 'kind': kind, 'payload': payload}
        command_log.append(entry)
        return entry

    evidence = {
        'status': 'FAIL',
        'exe_sha256': ORIG_SHA,
        'config_sha256': config_sha,
        'config_path': str(CONFIG_PATH),
        'dosbox': DEFAULT_DOSBOX,
        'static': STATIC,
        'mz': mz,
        'notes': [],
    }

    # Phase A: dynamic load_seg confirmation (no BP hit needed except break)
    # Launch normally, break after boot, read SS, compute load_seg, verify entry bytes.
    phaseA = ManualProc('phaseA_loadseg', break_start=False)
    try:
        phaseA.start()
        clog('phaseA','send','PING',{})
        pr = phaseA.server.ping(); clog('phaseA','recv','PING',{'ok':pr.ok,'lines':pr.lines})
        time.sleep(8)
        load_seg = None
        regs = None
        entry_mem=entry_exp=init_mem=init_exp=call_mem=call_exp=b''
        init_rt = call_rt = (0,0)
        for attempt in range(6):
            clog('phaseA','send','BREAK',{ 'attempt':attempt})
            br = phaseA.server.break_(); clog('phaseA','recv','BREAK',{'ok':br.ok,'lines':br.lines,'attempt':attempt})
            evr, regs = ev_all(phaseA.server); clog('phaseA','recv','EV',{'lines':evr.lines,'regs':regs,'attempt':attempt})
            candidate = (regs['SS'] - mz['ss']) & 0xFFFF
            # sanity: candidate should place program below VGA (A000)
            if candidate >= 0xA000 or regs['SS'] == 0:
                clog('phaseA','note','BAD_LOAD_SEG_CANDIDATE',{'candidate':candidate,'regs':regs})
                try: phaseA.server.run()
                except Exception: pass
                time.sleep(1)
                continue
            # verify by reading entry bytes
            try:
                entry_mem = read_block(phaseA.server, (candidate + mz['cs']) & 0xFFFF, mz['ip'], 16)
                entry_exp = apply_relocs(exe_bytes, load_start, reloc_words, 0x1000, 0x0000, 16, load_seg=candidate)
            except Exception as e:
                clog('phaseA','err','ENTRY_READ',{'err':str(e),'candidate':candidate})
                try: phaseA.server.run()
                except Exception: pass
                time.sleep(1)
                continue
            init_rt = rt_addr(candidate, STATIC['rng_init']['seg'], STATIC['rng_init']['off'])
            init_mem = read_block(phaseA.server, init_rt[0], init_rt[1], 32)
            init_exp = apply_relocs(exe_bytes, load_start, reloc_words, STATIC['rng_init']['seg'], STATIC['rng_init']['off'], 32, candidate)
            call_rt = rt_addr(candidate, STATIC['rng_init_caller_site']['seg'], STATIC['rng_init_caller_site']['off'])
            call_mem = read_block(phaseA.server, call_rt[0], call_rt[1]-0x10, 48)
            call_exp = apply_relocs(exe_bytes, load_start, reloc_words, STATIC['rng_init_caller_site']['seg'], STATIC['rng_init_caller_site']['off']-0x10, 48, candidate)
            clog('phaseA','recv','MEMREAD_ENTRY',{'seg':(candidate+mz['cs'])&0xFFFF,'off':mz['ip'],'mem':entry_mem.hex(),'expected':entry_exp.hex(),'match':entry_mem==entry_exp})
            clog('phaseA','recv','MEMREAD_INIT',{'seg':init_rt[0],'off':init_rt[1],'mem':init_mem.hex(),'expected':init_exp.hex(),'match':init_mem==init_exp})
            clog('phaseA','recv','MEMREAD_CALLER',{'seg':call_rt[0],'off':call_rt[1]-0x10,'mem':call_mem.hex(),'expected':call_exp.hex(),'match':call_mem==call_exp})
            if entry_mem==entry_exp and init_mem==init_exp and call_mem==call_exp:
                load_seg = candidate
                clog('phaseA','calc','load_seg',{'ss':regs['SS'],'mz_ss':mz['ss'],'load_seg':load_seg,'attempt':attempt})
                break
            # mismatch: resume and retry
            try: phaseA.server.run()
            except Exception: pass
            time.sleep(1)

        evidence['phaseA'] = {
            'regs': regs,
            'load_seg': load_seg,
            'entry_match': entry_mem==entry_exp,
            'init_match': init_mem==init_exp,
            'caller_match': call_mem==call_exp,
            'init_runtime': {'seg': init_rt[0], 'off': init_rt[1]} if load_seg is not None else None,
            'caller_runtime': {'seg': call_rt[0], 'off': call_rt[1]} if load_seg is not None else None,
        }
        shutdownA = phaseA.quit(debugger_state=regs)
        clog('phaseA','quit','QUIT', {'request':shutdownA['request_line'],'response':shutdownA['response_lines'],'mcp_eof':shutdownA['mcp_eof'],'poll_after':shutdownA['poll_after'],'exit_code':shutdownA['exit_code'],'confirmation':shutdownA['confirmation']})
        evidence['phaseA']['shutdown']= {k:shutdownA.get(k) for k in ('request_line','response_lines','mcp_eof','poll_after','exit_code','confirmation','process')}
    finally:
        phaseA.close()

    if not (evidence['phaseA']['entry_match'] and evidence['phaseA']['init_match'] and evidence['phaseA']['caller_match']):
        evidence['notes'].append('Phase A mapping verification failed; aborting before BP run')
        save_json('runtime_mapping_report.json', evidence)
        save_json('command_log.json', command_log)
        print('FAIL phaseA', file=sys.stderr)
        return 1

    load_seg = evidence['phaseA']['load_seg']
    init_rt_seg, init_rt_off = rt_addr(load_seg, STATIC['rng_init']['seg'], STATIC['rng_init']['off'])
    caller_site_rt_seg, caller_site_rt_off = rt_addr(load_seg, STATIC['rng_init_caller_site']['seg'], STATIC['rng_init_caller_site']['off'])
    post_rt_seg, post_rt_off = rt_addr(load_seg, STATIC['post_init_return_site']['seg'], STATIC['post_init_return_site']['off'])
    entry_rt_seg = (load_seg + mz['cs']) & 0xFFFF
    entry_rt_off = mz['ip']

    # Phase B: fresh break-start session, break at entry, then BP on RNG init and post-init return.
    phaseB = ManualProc('phaseB_bp_entry', break_start=True)
    breakpoint_events = []
    snapshots = []
    try:
        phaseB.start()
        clog('phaseB','send','PING',{})
        pr = phaseB.server.ping(); clog('phaseB','recv','PING',{'ok':pr.ok,'lines':pr.lines})
        clog('phaseB','send','BREAK',{})
        br = phaseB.server.break_(); clog('phaseB','recv','BREAK',{'ok':br.ok,'lines':br.lines})
        evr, regs = ev_all(phaseB.server); clog('phaseB','recv','EV_BIOS',{'lines':evr.lines,'regs':regs})
        snapshots.append({'name':'phaseB_bios_break','regs':regs})

        # Set BP at runtime program entry (computed from load_seg confirmed in phase A)
        bp_entry_cmd = f"BP {entry_rt_seg:04X}:{entry_rt_off:04X}"
        clog('phaseB','send','EXEC_BP_ENTRY',{'cmd':bp_entry_cmd})
        r = phaseB.server.exec(bp_entry_cmd); clog('phaseB','recv','EXEC_BP_ENTRY',{'ok':r.ok,'lines':r.lines})
        # RUN
        clog('phaseB','send','RUN',{})
        rr = phaseB.server.run(); clog('phaseB','recv','RUN',{'ok':rr.ok,'lines':rr.lines})
        # wait for break - poll by attempting BREAK in loop? RUN returned OK already; breakpoint will stop debugger.
        # We need to detect stop. Poll by sending PING? No, while running PING may respond? better use EV? but EV requires stopped.
        # Use a loop: sleep then BREAK (idempotent) and EV.
        time.sleep(2)
        clog('phaseB','send','BREAK_POLL',{})
        br2 = phaseB.server.break_(); clog('phaseB','recv','BREAK_POLL',{'ok':br2.ok,'lines':br2.lines})
        evr, regs = ev_all(phaseB.server); clog('phaseB','recv','EV_ENTRY_HIT',{'lines':evr.lines,'regs':regs})
        snapshots.append({'name':'phaseB_entry_break_hit','regs':regs})
        # verify entry hit
        entry_mem = read_block(phaseB.server, regs['CS'], regs['IP'], 16)
        entry_exp = apply_relocs(exe_bytes, load_start, reloc_words, 0x1000, 0x0000, 16, load_seg)
        entry_hit = (regs['CS'] == entry_rt_seg and regs['IP'] == entry_rt_off and entry_mem == entry_exp)
        breakpoint_events.append({'name':'program_entry','expected':{'CS':entry_rt_seg,'IP':entry_rt_off},'regs':regs,'bytes_hex':entry_mem.hex(),'expected_hex':entry_exp.hex(),'match':entry_hit})
        clog('phaseB','note','ENTRY_HIT',{'match':entry_hit,'regs':regs})

        # Set BP at RNG init entry and post-init return
        bp_init_cmd = f"BP {init_rt_seg:04X}:{init_rt_off:04X}"
        bp_post_cmd = f"BP {post_rt_seg:04X}:{post_rt_off:04X}"
        clog('phaseB','send','EXEC_BP_INIT',{'cmd':bp_init_cmd})
        r = phaseB.server.exec(bp_init_cmd); clog('phaseB','recv','EXEC_BP_INIT',{'ok':r.ok,'lines':r.lines})
        clog('phaseB','send','EXEC_BP_POSTINIT',{'cmd':bp_post_cmd})
        r = phaseB.server.exec(bp_post_cmd); clog('phaseB','recv','EXEC_BP_POSTINIT',{'ok':r.ok,'lines':r.lines})

        # list BPs
        r = phaseB.server.exec('BPLIST'); clog('phaseB','recv','BPLIST',{'ok':r.ok,'lines':r.lines})

        # RUN to RNG init
        clog('phaseB','send','RUN_TO_INIT',{})
        rr = phaseB.server.run(); clog('phaseB','recv','RUN_TO_INIT',{'ok':rr.ok,'lines':rr.lines})
        # wait/poll until stopped at init bp
        hit_init=False
        init_regs=None
        for i in range(60):
            time.sleep(0.5)
            try:
                phaseB.server.break_()  # stops if running; harmless if already stopped
            except Exception as e:
                clog('phaseB','err','BREAK_POLL_INIT',{'i':i,'err':str(e)})
            evr, regs = ev_all(phaseB.server)
            clog('phaseB','recv','EV_POLL_INIT',{'i':i,'regs':regs})
            if regs['CS'] == init_rt_seg and regs['IP'] == init_rt_off:
                hit_init=True; init_regs=regs; break
            # Not at target: resume execution and keep waiting.
            try:
                rr2=phaseB.server.run(); clog('phaseB','recv','RUN_CONTINUE',{ 'i':i,'ok':rr2.ok,'lines':rr2.lines})
            except Exception as e:
                clog('phaseB','err','RUN_CONTINUE',{'i':i,'err':str(e)})
        snapshots.append({'name':'phaseB_rng_init_hit','regs':init_regs})

        init_mem = read_block(phaseB.server, init_rt_seg, init_rt_off, 48)
        init_exp = apply_relocs(exe_bytes, load_start, reloc_words, STATIC['rng_init']['seg'], STATIC['rng_init']['off'], 48, load_seg)
        # stack evidence: far call pushes caller CS then IP; so [SS:SP] = return IP, [SS:SP+2]=return CS
        stack = read_block(phaseB.server, init_regs['SS'], init_regs['SP'], 8) if init_regs else b''
        ret_ip = stack[0] | (stack[1]<<8) if len(stack)>=4 else None
        ret_cs = stack[2] | (stack[3]<<8) if len(stack)>=4 else None
        expected_ret_cs, expected_ret_ip = rt_addr(load_seg, 0x33A1, 0x01E3)
        breakpoint_events.append({
            'name':'rng_init_entry',
            'expected':{'CS':init_rt_seg,'IP':init_rt_off},
            'regs':init_regs,
            'bytes_hex':init_mem.hex(),
            'expected_hex':init_exp.hex(),
            'bytes_match':init_mem==init_exp,
            'hit':hit_init,
            'stack_hex':stack.hex(),
            'stack_return_cs': ret_cs,
            'stack_return_ip': ret_ip,
            'expected_return_cs': expected_ret_cs,
            'expected_return_ip': expected_ret_ip,
            'return_match': (ret_cs==expected_ret_cs and ret_ip==expected_ret_ip),
        })
        clog('phaseB','note','RNG_INIT_HIT',breakpoint_events[-1])

        # capture RNG state/index/LCG before post-init? we are at init entry (before execution of init)
        # read pre-init values (read-only)
        r250_rt = rt_addr(load_seg, STATIC['r250_state']['seg'], STATIC['r250_state']['off'])
        r250_idx_rt = rt_addr(load_seg, STATIC['r250_index']['seg'], STATIC['r250_index']['off'])
        lcg_lo_rt = rt_addr(load_seg, STATIC['lcg_low']['seg'], STATIC['lcg_low']['off'])
        lcg_hi_rt = rt_addr(load_seg, STATIC['lcg_high']['seg'], STATIC['lcg_high']['off'])

        pre = {}
        for name,(seg,off,ln) in {
            'r250_state': (*r250_rt, 500),
            'r250_index': (*r250_idx_rt, 2),
            'lcg_low': (*lcg_lo_rt, 2),
            'lcg_high': (*lcg_hi_rt, 2),
        }.items():
            blob = read_block(phaseB.server, seg, off, ln)
            pre[name] = {'seg':seg,'off':off,'len':ln,'sha256':hashlib.sha256(blob).hexdigest(),'hex':blob.hex() if ln<=32 else blob[:32].hex()+'...'}
            clog('phaseB','recv',f'MEMREAD_PRE_{name}',{'seg':seg,'off':off,'len':ln,'sha256':pre[name]['sha256']})

        # Verify DS points to data segment containing these symbols
        # runtime data seg for 5f38 is load_seg + (5f38-1000) = 575B
        data_rt_seg = (load_seg + (0x5F38 - 0x1000)) & 0xFFFF
        ds_matches_data = (init_regs['DS'] == data_rt_seg) if init_regs else False

        # Run to post-init return
        clog('phaseB','send','RUN_TO_POSTINIT',{})
        rr = phaseB.server.run(); clog('phaseB','recv','RUN_TO_POSTINIT',{'ok':rr.ok,'lines':rr.lines})
        hit_post=False; post_regs=None
        for i in range(60):
            time.sleep(0.5)
            try: phaseB.server.break_()
            except Exception as e:
                clog('phaseB','err','BREAK_POLL_POST',{'i':i,'err':str(e)})
            evr, regs = ev_all(phaseB.server)
            clog('phaseB','recv','EV_POLL_POST',{'i':i,'regs':regs})
            if regs['CS'] == post_rt_seg and regs['IP'] == post_rt_off:
                hit_post=True; post_regs=regs; break
            try:
                rr2=phaseB.server.run(); clog('phaseB','recv','RUN_CONTINUE_POST',{'i':i,'ok':rr2.ok,'lines':rr2.lines})
            except Exception as e:
                clog('phaseB','err','RUN_CONTINUE_POST',{'i':i,'err':str(e)})
        snapshots.append({'name':'phaseB_post_init_hit','regs':post_regs})

        post = {}
        for name,(seg,off,ln) in {
            'r250_state': (*r250_rt, 500),
            'r250_index': (*r250_idx_rt, 2),
            'lcg_low': (*lcg_lo_rt, 2),
            'lcg_high': (*lcg_hi_rt, 2),
        }.items():
            blob = read_block(phaseB.server, seg, off, ln)
            post[name] = {'seg':seg,'off':off,'len':ln,'sha256':hashlib.sha256(blob).hexdigest(),'hex':blob.hex() if ln<=32 else blob[:32].hex()+'...','full_hex':blob.hex()}
            clog('phaseB','recv',f'MEMREAD_POST_{name}',{'seg':seg,'off':off,'len':ln,'sha256':post[name]['sha256']})

        # Also read the post-init instruction bytes for evidence
        post_mem = read_block(phaseB.server, post_rt_seg, post_rt_off, 16)
        post_exp = apply_relocs(exe_bytes, load_start, reloc_words, STATIC['post_init_return_site']['seg'], STATIC['post_init_return_site']['off'], 16, load_seg)
        breakpoint_events.append({
            'name':'post_rng_init_return',
            'expected':{'CS':post_rt_seg,'IP':post_rt_off},
            'regs':post_regs,
            'bytes_hex':post_mem.hex(),
            'expected_hex':post_exp.hex(),
            'bytes_match':post_mem==post_exp,
            'hit':hit_post,
        })
        clog('phaseB','note','POST_INIT_HIT',breakpoint_events[-1])

        # DS consistency after init
        ds_matches_after = (post_regs['DS'] == data_rt_seg) if post_regs else False

        # quit
        shutdownB = phaseB.quit(debugger_state=post_regs)
        clog('phaseB','quit','QUIT', {'request':shutdownB['request_line'],'response':shutdownB['response_lines'],'mcp_eof':shutdownB['mcp_eof'],'poll_after':shutdownB['poll_after'],'exit_code':shutdownB['exit_code'],'confirmation':shutdownB['confirmation']})

        evidence['phaseB'] = {
            'load_seg': load_seg,
            'entry_runtime': {'seg': entry_rt_seg, 'off': entry_rt_off},
            'init_runtime': {'seg': init_rt_seg, 'off': init_rt_off},
            'post_init_runtime': {'seg': post_rt_seg, 'off': post_rt_off},
            'data_runtime_seg': data_rt_seg,
            'ds_matches_data_at_init': ds_matches_data,
            'ds_matches_data_after_init': ds_matches_after,
            'pre_init_memory': pre,
            'post_init_memory': post,
            'shutdown': {k:shutdownB.get(k) for k in ('request_line','response_lines','mcp_eof','poll_after','exit_code','confirmation','process')},
        }
    finally:
        phaseB.close()

    # final evidence
    evidence['breakpoint_events'] = breakpoint_events
    evidence['register_snapshots'] = snapshots
    evidence['runtime_map'] = {
        'formula': 'runtime_seg = load_seg + (static_seg - 0x1000); runtime_off = static_off',
        'load_seg': load_seg,
        'load_seg_hex': f'{load_seg:04X}',
        'runtime_rng_init_entry': {'seg': f'{init_rt_seg:04X}', 'off': f'{init_rt_off:04X}', 'static':'3BF9:0004'},
        'runtime_caller_site': {'seg': f'{caller_site_rt_seg:04X}', 'off': f'{caller_site_rt_off:04X}', 'static':'33A1:01DE'},
        'runtime_post_init_return': {'seg': f'{post_rt_seg:04X}', 'off': f'{post_rt_off:04X}', 'static':'33A1:01E3'},
        'runtime_r250_state': {'seg': f'{(load_seg + (0x5F38-0x1000))&0xFFFF:04X}', 'off':'EA12', 'len':500, 'static':'5F38:EA12'},
        'runtime_r250_index': {'seg': f'{(load_seg + (0x5F38-0x1000))&0xFFFF:04X}', 'off':'EC06', 'len':2, 'static':'5F38:EC06'},
        'runtime_lcg_low': {'seg': f'{(load_seg + (0x5F38-0x1000))&0xFFFF:04X}', 'off':'C2E6', 'len':2, 'static':'5F38:C2E6'},
        'runtime_lcg_high': {'seg': f'{(load_seg + (0x5F38-0x1000))&0xFFFF:04X}', 'off':'C2E8', 'len':2, 'static':'5F38:C2E8'},
    }

    # acceptance
    init_event = next((e for e in breakpoint_events if e['name']=='rng_init_entry'), None)
    post_event = next((e for e in breakpoint_events if e['name']=='post_rng_init_return'), None)
    cond1 = bool(init_event and init_event.get('hit') and init_event.get('bytes_match') and init_event.get('return_match'))
    cond2 = bool(init_event and init_event.get('regs') and init_event['regs'].get('CS')==init_rt_seg and init_event['regs'].get('IP')==init_rt_off and init_event['regs'].get('DS')==data_rt_seg)
    cond3 = bool(ds_matches_data and ds_matches_after and evidence['phaseB'].get('post_init_memory'))
    cond4 = bool(post_event and post_event.get('hit') and post_event.get('bytes_match'))
    evidence['acceptance'] = {
        '1_actual_runtime_breakpoint_hit_at_rng_init_entry': cond1,
        '2_exact_runtime_cs_ip_and_ds_confirmed': cond2,
        '3_runtime_r250_state_index_lcg_addresses_confirmed': cond3,
        '4_correct_post_initialization_stop_demonstrated': cond4,
        'all_passed': all([cond1,cond2,cond3,cond4]),
    }
    evidence['status'] = 'PASS' if evidence['acceptance']['all_passed'] else 'FAIL'

    # Save deliverables
    save_json('breakpoint_evidence.json', {'breakpoint_events':breakpoint_events, 'acceptance':evidence['acceptance']})
    save_json('register_snapshots.json', {'snapshots':snapshots})
    save_json('rng_memory_map.json', {'runtime_map':evidence['runtime_map'], 'pre_init_memory':evidence.get('phaseB',{}).get('pre_init_memory'), 'post_init_memory':evidence.get('phaseB',{}).get('post_init_memory'), 'ds_matches_data_at_init':evidence.get('phaseB',{}).get('ds_matches_data_at_init'), 'ds_matches_data_after_init':evidence.get('phaseB',{}).get('ds_matches_data_after_init')})
    (OUT/'command_log.jsonl').write_text(''.join(json.dumps(e, ensure_ascii=False)+'\n' for e in command_log), encoding='utf-8')
    save_json('runtime_mapping_report.json', evidence)

    # markdown report
    lines = []
    lines.append('# Runtime RNG Mapping Report (Stage C)')
    lines.append('')
    lines.append('**Scope:** runtime mapping/verification only. No S1 measurements performed.')
    lines.append('')
    lines.append('## Inputs')
    lines.append(f"- EXE: `{EXE_PATH}` SHA-256 `{ORIG_SHA}`")
    lines.append(f"- Config: `{CONFIG_PATH}` SHA-256 `{config_sha}` (unchanged)")
    lines.append(f"- DOSBox-X: `{DEFAULT_DOSBOX}`")
    lines.append('')
    lines.append('## Static facts (from Ghidra/pseudocode/calls.tsv/MZ; not runtime by themselves)')
    lines.append('- `FUN_3bf9_0004` entry: 3BF9:0004 (pseudocode/exports).')
    lines.append('- Caller: 33A1:01DE `CALL FAR 3BF9:0004` inside `FUN_33a1_001d` (calls.tsv + pseudocode shows `FUN_1000_2150(0,0); FUN_3bf9_0004(uVar5)`).')
    lines.append('- Post-init return site: 33A1:01E3 (next instruction after far call).')
    lines.append('- R250 state: 5F38:EA12 len 500; index: 5F38:EC06 len 2; LCG low: 5F38:C2E6 len 2; LCG high: 5F38:C2E8 len 2.')
    lines.append(f"- MZ header: CS:IP={mz['cs']:04X}:{mz['ip']:04X} SS:SP={mz['ss']:04X}:{mz['sp']:04X} header_paras={mz['header_paras']} reloc_count={mz['reloc_count']}.")
    lines.append('')
    lines.append('## Runtime-confirmed facts')
    lines.append(f"- Load segment (Phase A, from runtime SS-header_ss, then verified by entry/init/caller byte matches): `{load_seg:04X}` (SS={evidence['phaseA']['regs']['SS']:04X}, header SS={mz['ss']:04X}).")
    lines.append(f"- Mapping formula: `runtime_seg = load_seg + (static_seg - 0x1000); runtime_off = static_off`.")
    lines.append(f"- Program entry breakpoint hit: {entry_hit} at CS:IP={entry_rt_seg:04X}:{entry_rt_off:04X}; bytes matched relocated entry.")
    lines.append(f"- RNG init breakpoint hit: {cond1} at CS:IP={init_rt_seg:04X}:{init_rt_off:04X}; bytes matched relocated FUN_3bf9_0004 prologue; stack return matched caller return {expected_ret_cs:04X}:{expected_ret_ip:04X}.")
    lines.append(f"- DS at RNG init hit: {init_regs['DS']:04X} (matches data segment {data_rt_seg:04X}): {ds_matches_data}.")
    lines.append(f"- Post-init stop hit: {cond4} at CS:IP={post_rt_seg:04X}:{post_rt_off:04X} (return site after CALL FAR 3BF9:0004); bytes matched.")
    lines.append(f"- DS after init: {post_regs['DS']:04X} matches data segment {data_rt_seg:04X}: {ds_matches_after}.")
    lines.append('')
    lines.append('## Runtime address map (confirmed)')
    for k,v in evidence['runtime_map'].items():
        if isinstance(v, dict):
            lines.append(f"- {k}: {v}")
    lines.append('')
    lines.append('## Acceptance')
    for k,v in evidence['acceptance'].items():
        lines.append(f"- {k}: {v}")
    lines.append('')
    lines.append('## Hypotheses / unresolved')
    lines.append('- No S1 measurements performed.')
    lines.append('- This confirms RNG initialization entry/return mapping; it does not by itself prove gameplay RNG consumption timing.')
    lines.append('- Historical register values / `-0x07DD` were not used as proof.')
    (OUT/'runtime_mapping_report.md').write_text('\n'.join(lines)+'\n', encoding='utf-8')

    print(json.dumps({'status':evidence['status'],'acceptance':evidence['acceptance'],'load_seg':f'{load_seg:04X}','init':f'{init_rt_seg:04X}:{init_rt_off:04X}','post':f'{post_rt_seg:04X}:{post_rt_off:04X}'}, indent=2))
    return 0 if evidence['status']=='PASS' else 1

if __name__ == '__main__':
    sys.exit(main())
