import json,sys,time,os,subprocess
from pathlib import Path
sys.path.insert(0,'tools/capture')
from capture_harness import MCPServer, JsonlLogger, DosBoxProcess, confirm_quit_dialog
out=Path('/tmp/opencode/capture/runtime-rng-mapping')
# find dosbox pids
res=subprocess.run(['pgrep','-af','dosbox-x'], capture_output=True,text=True)
pids=[]
for line in res.stdout.splitlines():
    if 'SCORCH.EXE' in line and 'pgrep' not in line:
        pids.append(int(line.split()[0]))
print('orphan candidates',pids)
for pid in pids:
    log=JsonlLogger(out/f'cleanup_{pid}.jsonl')
    s=MCPServer('127.0.0.1',58991,log,socket_timeout=5)
    try:
        s.start()
        try:
            peer=s.wait_for_connection(5)
        except Exception as e:
            print('pid',pid,'no connect',e)
            s.close(); continue
        print('pid',pid,'connected',peer)
        # send quit
        rid,line,sent = s.send_no_wait('EXEC','QUIT')
        print('sent',line)
        try:
            conf=confirm_quit_dialog(timeout=15)
            print('confirmed',conf)
        except Exception as e:
            print('confirm failed',e)
        # wait
        for _ in range(40):
            try: os.kill(pid,0)
            except ProcessLookupError:
                print('pid',pid,'exited')
                break
            time.sleep(0.25)
        else:
            print('pid',pid,'still alive')
        # drain
        time.sleep(0.5)
        try:
            while True:
                print('resp',s._recv_line())
        except Exception as e:
            print('eof',type(e).__name__)
        s.close()
    except Exception as e:
        print('err',e)
        try:s.close()
        except: pass
