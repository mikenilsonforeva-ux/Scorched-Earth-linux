# Scorched Earth 1.5 - Runtime infrastructure (verified)

## Random number generation (R250)

All gameplay randomness goes through `FUN_3bf9_048b(n) = FUN_3bf9_0099() % n`. The generator is the classic **R250** lagged-Fibonacci XOR generator:

```
state[0..249] : 16-bit words at DGROUP:0xea12
index i       : DGROUP:0xec06 (0..249)
step:  j = (i + 103) % 250
       state[i] ^= state[j]
       out = state[i]        ; i = (i + 1) % 250
```

### Seeding (`FUN_3bf9_0004`)

The state is filled from Borland Turbo C `rand()`, which is a 16-bit LCG:

```
srand(s): _seed = s
rand():   _seed = _seed * 0x015A4E35 + 1 ; return (_seed >> 16) & 0x7fff
```

Seed procedure:
1. `srand(seed)`.
2. `state[i] = rand()` for i = 0..249.
3. For i = 0..249: if `rand() > 0x4000` then `state[i] |= 0x8000`.
4. For i = 0..15: `idx = i*11 + 3`; `state[idx] = (state[idx] & (0xFFFF>>i)) | (0x8000>>i)` (R250 tap priming).
5. `index = 0`.

The seed is `time(NULL)` (`FUN_1000_2150`) taken in game init `FUN_33a1_001d`, so sequences differ per run unless the port fixes the seed. A reference Python implementation:

```python
# Reference implementation of Scorched Earth 1.5's RNG (for the Linux port).
from ctypes import c_uint16, c_uint32

class BorlandRand:
    def __init__(self, seed=1):
        self.s = seed & 0xFFFFFFFF
    def rand(self):
        self.s = (self.s * 0x015A4E35 + 1) & 0xFFFFFFFF
        return (self.s >> 16) & 0x7FFF

class R250:
    """250 x 16-bit lagged-Fibonacci XOR generator, lag 103."""
    N, LAG = 250, 103
    def __init__(self, seed):
        cr = BorlandRand(seed)
        self.st = [0] * self.N
        for i in range(self.N):
            self.st[i] = cr.rand() & 0xFFFF
        for i in range(self.N):
            if cr.rand() > 0x4000:
                self.st[i] = (self.st[i] | 0x8000) & 0xFFFF
        mask, bit = 0xFFFF, 0x8000
        for i in range(16):
            idx = i * 11 + 3
            self.st[idx] = ((self.st[idx] & mask) | bit) & 0xFFFF
            mask = (mask >> 1) & 0xFFFF
            bit = (bit >> 1) & 0xFFFF
        self.i = 0
    def step(self):
        j = (self.i + self.LAG) % self.N
        v = (self.st[self.i] ^ self.st[j]) & 0xFFFF
        self.st[self.i] = v
        self.i = (self.i + 1) % self.N
        return v
    def rand(self, n):
        if n == 0:
            return 0
        return self.step() % n
```

`FUN_3bf9_00f7` is a no-output variant of the same step (warm-up).

## Core runtime hubs

| function | role |
|----------|------|
| `1000:a2ce` | Borland **stack-overflow guard** (INT 0x21 + abort). Called from every function prologue; ignore in the port. |
| `3bf9:048b` | `rand(n)` wrapper over R250 (`3bf9:0099`). |
| `1000:1f90` | `srand(seed)` for the Borland LCG. |
| `1000:1fa5` | Borland `rand()` (LCG step, 15-bit result). |
| `1000:1f14` | 32-bit multiply helper used by the LCG. |
| `1000:2150` | `time()` - RNG seed source. |
| `4ea1:028f` | store draw/text parameter into `DGROUP:0x6e2a`. |
| `5589:0684` | `dotext` - formatted text renderer (font table `DGROUP:0xf35a`, buffer `DGROUP:0xf2da`). |

> Confidence: the R250 recurrence, the seeding loop (including the `i*11+3` tap priming) and the Borland LCG multiplier `0x015A4E35` are read directly from machine instructions, so this is **confirmed**, not inferred.
