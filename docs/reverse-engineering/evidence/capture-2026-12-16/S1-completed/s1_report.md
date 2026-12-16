# S1 RNG Cold-Start Measurements

**Scope:** two independent cold starts of original SCORCH.EXE; read-only RNG init snapshots only. No S2/gameplay RNG consumption. No memory/register writes. No seed/DOS-time changes.

## Inputs
- EXE: `/tmp/scorch/SCORCH.EXE` SHA-256 `05e4a11643ec7055b1c811531a73c5b4f5c67c463612f3e4910e557301c3179f`
- Config: `/home/pva/ReverseEngineeringLab/projects/ScorchedEarth/tests/reference/dosbox-x-t0.conf` SHA-256 `2db500a645cd085ea6df0a84cf1233fe32995a79b5eebafa95c9bae2fa950064` (unchanged)
- DOSBox-X: `/home/pva/ReverseEngineeringLab/tools/dosbox-x/src/dosbox-x`
- Stage C reference (runtime-confirmed, re-verified per run): init `341C:0004`, post-init `2BC4:01E3`, DS `575B`, R250 `575B:EA12` len 500, index `575B:EC06`, LCG low `575B:C2E6`, LCG high `575B:C2E8`.

## Results
### run1: PASS
- init gate: hit=True cs_ip_match=True bytes_match=True ds_match=True return_match=True load_seg=0x823
- post gate: hit=True cs_ip_match=True bytes_match=True ds_match=True
- shutdown: exit_code=0 mcp_eof=True framed_response=None request=REQ 38 EXEC QUIT
- DOS date pre: ['Internal date: 12/16/2026']
- DOS time pre: ['Internal time: 7:13:33']
- DOS date post: ['Internal date: 12/16/2026']
- DOS time post: ['Internal time: 7:13:33']
### run2: PASS
- init gate: hit=True cs_ip_match=True bytes_match=True ds_match=True return_match=True load_seg=0x823
- post gate: hit=True cs_ip_match=True bytes_match=True ds_match=True
- shutdown: exit_code=0 mcp_eof=True framed_response=None request=REQ 38 EXEC QUIT
- DOS date pre: ['Internal date: 12/16/2026']
- DOS time pre: ['Internal time: 7:13:40']
- DOS date post: ['Internal date: 12/16/2026']
- DOS time post: ['Internal time: 7:13:40']

## Comparison
- same[dos_date_pre_init] = True
- same[dos_time_pre_init] = False
- same[dos_date_post_init] = True
- same[dos_time_post_init] = False
- same[pre_init_r250_state] = True
- same[pre_init_r250_index] = True
- same[pre_init_lcg_low] = True
- same[pre_init_lcg_high] = True
- same[post_init_r250_state] = False
- same[post_init_r250_index] = True
- same[post_init_lcg_low] = False
- same[post_init_lcg_high] = False
- same[init_regs] = False
- same[post_regs] = False

### Key details
- dos_date_run1: ['Internal date: 12/16/2026']
- dos_time_run1: ['Internal time: 7:13:33']
- dos_date_run2: ['Internal date: 12/16/2026']
- dos_time_run2: ['Internal time: 7:13:40']
- pre_init_r250_state_sha256_run1: e6304a473c65ecd0ccffbd2f5925a8f51c44b11f59b66cfcc055e4bb911b8fa0
- pre_init_r250_state_sha256_run2: e6304a473c65ecd0ccffbd2f5925a8f51c44b11f59b66cfcc055e4bb911b8fa0
- pre_init_r250_state_word_diff_count: 0
- pre_init_r250_index_sha256_run1: 96a296d224f285c67bee93c30f8a309157f0daa35dc5b87e410b78630a09cfc7
- pre_init_r250_index_sha256_run2: 96a296d224f285c67bee93c30f8a309157f0daa35dc5b87e410b78630a09cfc7
- pre_init_r250_index_run1_le: 0
- pre_init_r250_index_run2_le: 0
- pre_init_lcg_low_sha256_run1: 47dc540c94ceb704a23875c11273e16bb0b8a87aed84de911f2133568115f254
- pre_init_lcg_low_sha256_run2: 47dc540c94ceb704a23875c11273e16bb0b8a87aed84de911f2133568115f254
- pre_init_lcg_low_run1_le: 1
- pre_init_lcg_low_run2_le: 1
- pre_init_lcg_high_sha256_run1: 96a296d224f285c67bee93c30f8a309157f0daa35dc5b87e410b78630a09cfc7
- pre_init_lcg_high_sha256_run2: 96a296d224f285c67bee93c30f8a309157f0daa35dc5b87e410b78630a09cfc7
- pre_init_lcg_high_run1_le: 0
- pre_init_lcg_high_run2_le: 0
- post_init_r250_state_sha256_run1: f3f731d61bee4a3b30a928aadd8b7fda9e77c6d1ccd69635d280aea1be4c020d
- post_init_r250_state_sha256_run2: b9a177c9a8f19a05b056ef2e79426a9ba227446836d7fd4935d9a94f4c878198
- post_init_r250_state_word_diff_count: 248
- post_init_r250_index_sha256_run1: 96a296d224f285c67bee93c30f8a309157f0daa35dc5b87e410b78630a09cfc7
- post_init_r250_index_sha256_run2: 96a296d224f285c67bee93c30f8a309157f0daa35dc5b87e410b78630a09cfc7
- post_init_r250_index_run1_le: 0
- post_init_r250_index_run2_le: 0
- post_init_lcg_low_sha256_run1: cd73b7a7597fbec8f7558c9f94fdb0b147197157349d3248adf23a90789eea3a
- post_init_lcg_low_sha256_run2: b51a54d66f11d09374cf2ae36ba396a5a67aa3bf5fac7df8eec245076375e384
- post_init_lcg_low_run1_le: 62057
- post_init_lcg_low_run2_le: 6784
- post_init_lcg_high_sha256_run1: 25cd035a19354fcbaf700cfbdae9a38ca08ca313aba961760a693101982a1259
- post_init_lcg_high_sha256_run2: 7468ac1f23ecb252029985b8c4a339084641c5a1e214d1846c2bd5fd79233d87
- post_init_lcg_high_run1_le: 44692
- post_init_lcg_high_run2_le: 40788
- run1_r250_state_pre_eq_post: False
- run1_r250_index_pre_eq_post: True
- run1_lcg_low_pre_eq_post: False
- run1_lcg_high_pre_eq_post: False
- run2_r250_state_pre_eq_post: False
- run2_r250_index_pre_eq_post: True
- run2_lcg_low_pre_eq_post: False
- run2_lcg_high_pre_eq_post: False
- init_regs_run1: {'CS': 13340, 'IP': 4, 'DS': 22363, 'ES': 26333, 'SS': 26333, 'SP': 10194, 'BP': 10214, 'SI': 1, 'DI': 51806, 'AX': 32877, 'BX': 33, 'CX': 0, 'DX': 27426}
- init_regs_run2: {'CS': 13340, 'IP': 4, 'DS': 22363, 'ES': 26333, 'SS': 26333, 'SP': 10194, 'BP': 10214, 'SI': 1, 'DI': 51806, 'AX': 32884, 'BX': 40, 'CX': 0, 'DX': 27426}
- post_regs_run1: {'CS': 11204, 'IP': 483, 'DS': 22363, 'ES': 26333, 'SS': 26333, 'SP': 10198, 'BP': 10214, 'SI': 1, 'DI': 51806, 'AX': 1, 'BX': 336, 'CX': 28752, 'DX': 44692}
- post_regs_run2: {'CS': 11204, 'IP': 483, 'DS': 22363, 'ES': 26333, 'SS': 26333, 'SP': 10198, 'BP': 10214, 'SI': 1, 'DI': 51806, 'AX': 1, 'BX': 336, 'CX': 32206, 'DX': 40788}

## Runtime-confirmed facts
- Both runs were independent cold DOSBox-X processes (separate PIDs, separate pty/log files, run1 quit before run2 start).
- Per-run gates re-verified: RNG init breakpoint hit at 341C:0004, bytes matched relocated FUN_3bf9_0004, DS=575B, stack return=2BC4:01E3, post-init breakpoint hit at 2BC4:01E3, bytes matched.

## Limitations / unresolved
- Only 2 cold starts; no gameplay RNG consumption measured.
- DOS DATE/TIME was observed read-only via debugger command; no seed/DOS-time manipulation performed.
- No conclusion about Linux-port correctness is made from S1 alone.
