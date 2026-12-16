import json, os, sys, time
from pathlib import Path
sys.path.insert(0, 'tools/capture')
from capture_harness import MCPServer, JsonlLogger, DosBoxProcess, parse_ev, chunk_memory_dump, DEFAULT_CONFIG, DEFAULT_DOSBOX, DEFAULT_STAGE

SIG_INIT = bytes.fromhex('c8040000565739269a5177059acea20000ff76069a901f000059c70606ec0000')
SIG_CALL = bytes.fromhex('6a006a009a5021000083c404509a0400f92b59') # push 0;push 0;call far 1000:2150; add sp,4; push ax; call far 3bf9:0004

out = Path('/tmp/opencode/capture/runtime-rng-mapping')
log = JsonlLogger(out / 'scan_sig.jsonl')
s = MCPServer('127.0.0.1', 58991, log, socket_timeout=10)
s.start()
# launch WITHOUT break-start so program loads normally; we'll break after connect
p = DosBoxProcess.launch(dosbox=DEFAULT_DOSBOX, config=DEFAULT_CONFIG, stage=DEFAULT_STAGE,
                         extra_args=[], log_path=out/'scan_sig.pty.log')
# but launch() always includes -break-start; need custom
# workaround: monkeypatch by launching manually
s.close(); p.close_handles()
