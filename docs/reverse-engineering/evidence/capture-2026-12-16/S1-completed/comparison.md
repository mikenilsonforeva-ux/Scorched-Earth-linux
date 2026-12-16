# S1 Comparison

| item | same? | run1 | run2 |
|---|---:|---|---|
| dos_date_pre_init | True | Internal date: 12/16/2026 | Internal date: 12/16/2026 |
| dos_time_pre_init | False | Internal time: 7:13:33 | Internal time: 7:13:40 |
| pre_init_r250_state | True | e6304a473c65ecd0ccffbd2f5925a8f51c44b11f59b66cfcc055e4bb911b8fa0 | e6304a473c65ecd0ccffbd2f5925a8f51c44b11f59b66cfcc055e4bb911b8fa0 |
| post_init_r250_state | False | f3f731d61bee4a3b30a928aadd8b7fda9e77c6d1ccd69635d280aea1be4c020d | b9a177c9a8f19a05b056ef2e79426a9ba227446836d7fd4935d9a94f4c878198 |
| pre_init_r250_index | True | sha256=96a296d224f285c67bee93c30f8a309157f0daa35dc5b87e410b78630a09cfc7 le=0 | sha256=96a296d224f285c67bee93c30f8a309157f0daa35dc5b87e410b78630a09cfc7 le=0 |
| post_init_r250_index | True | sha256=96a296d224f285c67bee93c30f8a309157f0daa35dc5b87e410b78630a09cfc7 le=0 | sha256=96a296d224f285c67bee93c30f8a309157f0daa35dc5b87e410b78630a09cfc7 le=0 |
| pre_init_lcg_low | True | sha256=47dc540c94ceb704a23875c11273e16bb0b8a87aed84de911f2133568115f254 le=1 | sha256=47dc540c94ceb704a23875c11273e16bb0b8a87aed84de911f2133568115f254 le=1 |
| post_init_lcg_low | False | sha256=cd73b7a7597fbec8f7558c9f94fdb0b147197157349d3248adf23a90789eea3a le=62057 | sha256=b51a54d66f11d09374cf2ae36ba396a5a67aa3bf5fac7df8eec245076375e384 le=6784 |
| pre_init_lcg_high | True | sha256=96a296d224f285c67bee93c30f8a309157f0daa35dc5b87e410b78630a09cfc7 le=0 | sha256=96a296d224f285c67bee93c30f8a309157f0daa35dc5b87e410b78630a09cfc7 le=0 |
| post_init_lcg_high | False | sha256=25cd035a19354fcbaf700cfbdae9a38ca08ca313aba961760a693101982a1259 le=44692 | sha256=7468ac1f23ecb252029985b8c4a339084641c5a1e214d1846c2bd5fd79233d87 le=40788 |
| init_regs | False | {'CS': 13340, 'IP': 4, 'DS': 22363, 'ES': 26333, 'SS': 26333, 'SP': 10194, 'BP': 10214, 'SI': 1, 'DI': 51806, 'AX': 32877, 'BX': 33, 'CX': 0, 'DX': 27426} | {'CS': 13340, 'IP': 4, 'DS': 22363, 'ES': 26333, 'SS': 26333, 'SP': 10194, 'BP': 10214, 'SI': 1, 'DI': 51806, 'AX': 32884, 'BX': 40, 'CX': 0, 'DX': 27426} |
| post_regs | False | {'CS': 11204, 'IP': 483, 'DS': 22363, 'ES': 26333, 'SS': 26333, 'SP': 10198, 'BP': 10214, 'SI': 1, 'DI': 51806, 'AX': 1, 'BX': 336, 'CX': 28752, 'DX': 44692} | {'CS': 11204, 'IP': 483, 'DS': 22363, 'ES': 26333, 'SS': 26333, 'SP': 10198, 'BP': 10214, 'SI': 1, 'DI': 51806, 'AX': 1, 'BX': 336, 'CX': 32206, 'DX': 40788} |

## Notes
- pre_init r250 word diff count: 0
- post_init r250 word diff count: 248
- run1 r250 pre==post: False
- run2 r250 pre==post: False
