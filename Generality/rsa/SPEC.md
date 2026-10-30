# RSA modular exponentiation — design spec

Decided 2026-10-27 with advisor. This is the fifth design in the generality
study (after the cache, AES, and the two arbiters) and the first one chosen
*after* the rule existed, so it is a prediction rather than a fit.

## The rule being tested

Explicit modeling pays when the work an iteration is forced to contain is work
the scheduler **cannot collapse or overlap** — because a port serializes it or a
recurrence orders it. It costs when the scheduler could have parallelized that
work.

RSA is the first design that contains *both* mechanisms at once:

- **A recurrence**, like AES-CBC: the exponentiation chain is strictly ordered.
  Step *i* cannot begin until step *i-1*'s modular product exists.
- **Port serialization**, like the cache and the burst arbiter: word-serial
  Montgomery multiplication issues L² limb products that all contend for the
  same multiplier.

That is why it was chosen over the OpenTitan i2c block. See "Honest weaknesses"
at the bottom.

## Locked decisions

| # | Decision | Choice | Reasoning |
|---|----------|--------|-----------|
| 1 | Operation | **Private-key modexp**, `m^d mod n` | Public ops use e=65537 — only ~17 squarings, too short to have a recurrence worth measuring. The private exponent is full length. |
| 2 | Scope | **Modexp only**; keys are inputs | Key generation needs primality testing, which is a different and much larger problem that would dominate the work without testing the claim. |
| 3 | Reduction | **Montgomery, CIOS form** | Canonical hardware choice, immediately recognizable to a reviewer, and *word-serial* — so it maps naturally onto "one word step per modeled transition", which is the granularity the method argues about. Interleaved shift-subtract is bit-serial and too slow to be a credible baseline; Barrett needs a wide multiply that muddies the resource story. |
| 4 | Exponentiation | **Montgomery ladder**, MSB→LSB | Constant-time, which is the defensible choice for a security block, and it does *fixed work per exponent bit*. Plain square-and-multiply's work depends on the exponent's bit pattern, which would give data-dependent cycle counts and force a sensitivity sweep like the cache's miss rate. The ladder removes that variable. |
| 5 | Limb width | **32-bit** (`LIMB_BITS`, parameterized) | Conventional and keeps the source readable. DSP usage is reported rather than hand-packed. 16- or 17-bit limbs map more neatly onto the DSP48E2's 27×18 multiplier — revisit only if the DSP mapping comes out badly. |
| 6 | Key sizes | **512 / 1024 / 2048**, 2048 as headline | 2048 is today's real-world minimum. The sweep is the scaling law (below). |
| 7 | CRT | **Not in the first pass** | Non-CRT is a single long dependent chain — the pure recurrence case where the method should win. CRT is deferred as a contrast experiment, not abandoned. |
| 8 | Multiplier resources | **Parameterized count** (`MULTS`) | This is the port-bound knob that produced the arbiter's 2.0× → 6.5× sign flip. |

## Predictions, registered before building

Recording these now so the result is falsifiable rather than fitted.

With L = `KEY_BITS / LIMB_BITS` limbs, CIOS performs roughly L² + L limb
products per modular multiply, and with one multiplier they are all forced to
queue.

1. **Behavioral II grows quadratically in L. Ours stays flat at 1.** If it
   holds, this is a stronger result than the cache's linear `2L+3`, because a
   quadratic coefficient is much harder to hit by accident.
2. **Giving the design L multipliers, or banking the operand arrays, collapses
   the law** — the same way `WIDE_MEM` erased `2L+3` on the cache. This is the
   sign-flip test, and it is the one that would most cleanly confirm the rule's
   "cannot collapse" clause.
3. *(Deferred, CRT)* CRT splits the work into two independent half-size
   exponentiations, giving the scheduler genuine parallelism. The rule predicts
   that narrows or reverses our advantage — structurally the same experiment as
   AES ECB-versus-CBC, inside a single design.

### Honest caveat on the key-size sweep

Increasing `KEY_BITS` scales **two** things at once: the ladder depth (number of
exponent bits) and the per-multiply work (L²). The sweep is the natural headline
number, but it is not a controlled experiment on its own.

The controlled version holds the key at 2048 and varies `LIMB_BITS` over
16/32/64, giving L = 128/64/32 at constant ladder depth. That isolates the
per-multiply work. It is still not perfectly controlled — the limb width also
changes the multiplier's own width — and the writeup should say so rather than
claim more than it has.

Do both: key-size sweep for the headline, limb-width sweep as the check.

## The two descriptions

**Behavioral** (`rsa_behavioral.cpp`) — one exponent bit per loop iteration,
with the full CIOS nested loops written inside that iteration. This is the
honest "how you would naturally write it" version, matching how
`cache_behavioral.cpp` puts the whole miss sequence inside one request.

**Explicit** (`rsa_explicit.cpp`) — one CIOS word-step per modeled transition,
with the ladder registers, limb index, and carry as persistent state.

## Interface

Operands in BRAM arrays, result out. **No AXI** — we already know that path
drives the core to II=169 and it would confound the measurement. Precomputed
constants supplied as inputs rather than derived in hardware:

- `n` (modulus), `d` (private exponent)
- `r2 = R² mod n` — for conversion into the Montgomery domain
- `n0inv = -n⁻¹ mod 2^LIMB_BITS` — the CIOS per-step multiplier

All four come from the Python generator, which keeps the hardware to the part
that is actually being measured.

## Verification

Nearly free, which was the main practical advantage over i2c (where there is no
published vector and we would have had to build a bus model that stretches the
clock and contends for arbitration).

1. Generate vectors in Python with `pow(m, d, n)` for each key size, embed as
   test data.
2. Additionally check that encrypt-then-decrypt round-trips.

Self-checking in the same way AES was against FIPS-197.

## Simulation feasibility

Per exponent bit the ladder does 2 modular multiplies, each ~L² + L limb steps.

| Key bits | L  | Modmuls | Est. steps | C sim @ 370 Kc/s | RTL sim @ ~4.4 Kc/s |
|----------|----|---------|-----------|------------------|---------------------|
| 512      | 16 | 1,024   | ~0.28 M   | ~1 s             | ~1 min              |
| 1024     | 32 | 2,048   | ~2.2 M    | ~6 s             | ~8 min              |
| 2048     | 64 | 4,096   | ~17.0 M   | ~46 s            | ~64 min             |

So: **RTL-simulate 512 and 1024** to establish cycle accuracy, and use C
simulation plus synthesis for 2048. A full 2048-bit RTL run is about an hour —
affordable once, not affordable per iteration.

## Build flags

Following the existing study's convention (`bash run.sh <design> <variant>`):

- `-DKEY_BITS=512|1024|2048`
- `-DLIMB_BITS=16|32|64`
- `-DMULTS=1|...|L` — the port-bound knob
- `-DBANK_OPERANDS` — partitions the operand arrays, the `WIDE_MEM` analogue
- `-DCRT` — deferred

## Honest weaknesses to state in the writeup

- **RSA is not near-impossible with current HLS methods.** Montgomery modexp is
  well-trodden ground. The "cannot be modeled today" framing that i2c's clock
  stretching and arbitration loss would have supported does **not** apply here.
  Lean on the measurable scaling law instead of claiming design-class novelty.
- **It is crypto again, after AES.** The evidence is less independent than an
  external-protocol example would have been. Mitigated somewhat by RSA testing
  port serialization, which AES did not.
- Do **not** quote HLS area estimates. On the plain arbiter they said explicit
  cost 37% more LUTs; post-route it used fewer and clocked 21% faster — the
  ordering reversed. Report place-and-route numbers only.

## Build order

1. Python key/vector generator → header with `n`, `d`, `r2`, `n0inv`, test
   vectors, for each key size.
2. Behavioral version, C sim against the vectors at 512.
3. Explicit version, C sim, cross-check against behavioral.
4. Synthesis sweep over `KEY_BITS`, check prediction 1.
5. `MULTS` / `BANK_OPERANDS` sweep, check prediction 2.
6. Place and route for the headline configurations.
7. RTL co-simulation at 512 and 1024 for cycle accuracy.
