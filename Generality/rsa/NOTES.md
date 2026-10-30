# RSA study — running notes

Written as the data arrives, so predictions are on record before the runs that
test them finish. Dates are 2026-10-30 unless stated.

## What is being compared

Four descriptions of the same private-key modular exponentiation (Montgomery
ladder over CIOS Montgomery multiplication), all verified against the same
Python-generated encrypt-then-decrypt vector:

| source | what it is |
|---|---|
| `rsa_behavioral.cpp` | one exponent bit per iteration, `PIPELINE II=1` on the exponent loop, operands in registers |
| `rsa_behavioral_mem.cpp` | same, but all big-integer state in one single-port external BRAM |
| `rsa_behavioral_inner.cpp` | **the real competitor**: natural nested loops, `PIPELINE II=1` on the inner limb loops, exponent loop left sequential, one shared Montgomery multiplier |
| `rsa_explicit.cpp` / `rsa_explicit_mem.cpp` | our method: one flat loop, one limb product per modeled transition |

`behavioral_inner` is what a competent HLS user would actually write. The other
two behavioral variants test what the tool does when asked for `II=1` on the
outer loop, which no experienced user would ask for here.

## Two pragmas that do not do what they say

Both are worth reporting; both cost hours to discover.

1. **`ALLOCATION operation instances=mul limit=1` is silently ignored** when
   `PIPELINE II=1` is also requested. No warning, no error, no diagnostic in the
   log. Measured: `behavioral_L8` 966 DSP without it, `behavioral_L8_bank_mlimit`
   960 DSP with it — a 0.6% difference where a 1-multiplier design was asked
   for. The tool meets the II and replicates the operator.

2. **`BIND_STORAGE type=ram_1p` on a local array is overridden** by the same
   pipeline request. The log says it outright:
   `INFO: [HLS 214-270] Inferring pragma 'array_partition type=complete dim=1'
   for array 'W' due to pipeline pragma`, followed by
   `WARNING: [SYN 201-303] Cannot apply memory assignment of 'RAM_1P' on 'W_7',
   which is not an array.` The memory is dissolved into registers to make II=1
   reachable.

Consequence for the method: **a structural limit can only be stated as an
interface port.** That is why the cache study's `2L+3` law appeared at all — its
backing store was an external port. Anything local, the tool is free to
dissolve. This is a real constraint on how these experiments can be built.

## Confirmed: the explicit transition count

Predicted before synthesis, from `MM_STEPS` in `rsa_common.h`:
`2*(2L^2 + 3L + 2)` cycles per exponent bit at II=1.

| L | predicted | measured | error |
|---|---|---|---|
| 2 | 32 | 33.1 | 3% |
| 4 | 92 | 93.3 | 1.4% |
| 8 | 308 | 310.0 | 0.6% |

II = 1 held in every explicit configuration at every key size and clock target.

## Confirmed: a port-bound law, but linear not quadratic

`behavioral_mem` initiation interval against limb count:

| L | II | 9L+3 |
|---|---|---|
| 2 | 21 | 21 |
| 4 | 39 | 39 |
| 8 | 75 | 75 |

Exact three-point fit, same *form* as the cache study's `2L+3`.

**The quadratic prediction in SPEC.md was wrong.** It assumed the `L^2` operand
reads in the multiply pass would each cost a port access. They do not: within
one Montgomery multiply the operand slot is not written until the write-back, so
the `L` operand limbs are loop-invariant across the outer pass and the tool
reads each one once. Real traffic is `~3L` per multiply, not `L^2 + 2L`, and the
law is linear. Recorded as a refutation rather than quietly corrected.

## Confirmed: banking collapses it, and converges exactly

`behavioral_mem_L8_bank` (one port per limb) lands on **II=1, 966 DSP,
107 ns estimated period, 397 cycles** — *identical* to `behavioral_L8`, the
register-file variant. Two different routes to the collapsible configuration
produce the same hardware. Good consistency check on the mechanism.

The cost of collapsing: DSP 94 -> 966 (10.3x) and estimated period
4.66 ns -> 107 ns (23x). The tool buys II=1 with a combinational blob it cannot
clock.

## The feasibility cliff

`behavioral` (register-file), 32-bit limbs:

| L | key bits | DSP | est. period |
|---|---|---|---|
| 2 | 64 | 78 | 28.1 ns |
| 4 | 128 | 262 | 54.5 ns |
| 8 | 256 | 966 | 107.0 ns |

DSP grows as roughly `L^1.8`, period as roughly `L`. The device has 1824 DSPs,
so this description **exceeds the part at L=16 (512-bit keys)** and would need
of order 60,000 DSPs at the 2048-bit key size anyone actually uses. Clock
target made no difference: 2.5 ns, 4 ns and 6 ns targets all produced a
107-109 ns estimate.

## The result that matters, and it is not flattering

Against `behavioral_inner` — the version a competent user writes — at L=8:

| | cycles/Montgomery multiply | total cycles | DSP |
|---|---|---|---|
| `behavioral_inner` | 296 | 153,526 | 7 |
| `explicit_mem` | 170 | 87,618 | 11 |

1.74x on time at essentially equal area. The mechanism is specific and
measurable: HLS pipelines each inner limb pass at II=1 but must **fill and drain
on every pass boundary**, because the reduction factor `m` depends on the final
carry of the multiply pass. Roughly 9 cycles lost per pass, two passes per outer
iteration. The explicit machine is one flat loop and never drains.

**That overhead is `O(L)` on `O(L^2)` work, so the advantage should shrink as L
grows.** Hand-estimated: 1.74x at L=8, ~1.2x at L=16, ~1.05x at L=64. If that
holds, explicit modeling buys almost nothing for RSA at realistic key sizes, and
RSA is a weak showcase for the method.

This is what the rule predicts. The work inside an exponent bit is a regular,
pipelineable limb loop the tool schedules well, so by the rule the method should
not pay — and it does not pay much. The rule survives; the example is poor.

## The drain account, verified arithmetically at L=8

Not inferred — read straight out of the loop table and checked against the
totals.

`behavioral_inner_L8`, one outer pass of the Montgomery multiply:

| region | cycles | trip | II | depth |
|---|---|---|---|---|
| MULPASS | 13 | 8 | 1 | 5 |
| REDPASS | 12 | 8 | 1 | 4 |
| `OUTER` iteration latency | **34** | | | |

Both limb passes pipeline at II=1, so the tool is scheduling them as well as it
can. But each region costs its depth on entry and exit: 13 cycles to push 8
products through a depth-5 pipeline, 12 to push 8 through a depth-4 one. Of the
34 cycles in an outer pass, **16 are limb products and 18 are fill, drain and
region entry.**

The whole latency reconciles: 34 x 8 = 272 for `OUTER`, plus 10 for SUBTRACT and
10 for WRITEBACK and 4 of function overhead = 296 per multiply; `EXP_LOOP`
iteration latency 596 = 2 x 296 + 4; 256 x 596 = 152,576, plus load, store and
the three domain conversions = 153,526. Every number checks.

The explicit machine spends `2L+3` = 19 cycles on the same outer pass: 16
products and 3 cycles of overhead. It never drains because there are no regions
to drain — it is one flat loop at II=1.

### A closed-form prediction, and it is testable

Both overheads are *constant per outer pass*, and there are L outer passes:

- `behavioral_inner`: `L(2L + 18) + 24` = `2L^2 + 18L + 24`
- `explicit_mem`: `L(2L + 3) + 2L + 2` = `2L^2 + 5L + 2`

So the ratio is predicted, with no free parameters:

| L | key bits | predicted ratio |
|---|---|---|
| 8 | 256 | 1.74 (measured 1.74) |
| 16 | 512 | **1.39** |
| 32 | 1024 | **1.20** |
| 64 | 2048 | **1.10** |

The `O(L)` advantage is being amortized against `O(L^2)` work, so it decays.
The one way it could fail to decay is if the pipeline depths themselves grow
with L — wider operand multiplexers are deeper — which would hold the ratio up.
That is exactly what the L=16 and L=32 runs will show.

## Measured: the convergence happens, and a second effect decides it

Cycles per exponentiation, `behavioral_inner` against `explicit_mem` (both with
the same external single-port working memory, 4 ns target):

| L | key bits | inner cycles | explicit cycles | cycle ratio | predicted |
|---|---|---|---|---|---|
| 2 | 64 | 7,618 | 2,652 | 2.87 | — |
| 4 | 128 | 30,594 | 14,030 | 2.18 | — |
| 8 | 256 | 153,526 | 87,618 | 1.75 | 1.74 |
| 16 | 512 | 864,838 | 577,226* | 1.50 | 1.39 |

(*register-file explicit; the port-bound L=16 run was still going.)

The decay is real and close to the closed-form prediction. Measured Montgomery
multiply latency for `behavioral_inner` — 56, 116, 296, 840, 2696 for
L = 2, 4, 8, 16, 32 — tracks `2L^2 + 18L + 24` to within 2% from L=8 up.

**But the cycle count is not what decides this.** The estimated clock period:

| L | `behavioral_inner` | `explicit_mem` |
|---|---|---|
| 2 | 2.94 ns | 5.94 ns |
| 4 | 3.05 ns | 5.90 ns |
| 8 | 3.25 ns | 6.05 ns |
| 16 | 3.02 ns | — |
| 32 | 3.32 ns | — |

Both are flat in L, but the explicit machine sits at **6.05 ns against 3.25 ns**
— a 1.86x clock penalty that does not decay. It is not a scheduling choice:
2.5 ns, 4 ns and 6 ns targets all produce 6.05 ns, so that is the design's
floor. The cause is visible in the report as `sparsemux` structures — one wide
phase multiplexer over dynamically indexed register arrays. HLS's regional
pipelining instead builds narrow, deep pipelines, and those clock fast.

Net, at L=8, 256-bit keys:

| | cycles | period | time | LUT | FF | DSP | LUT.us |
|---|---|---|---|---|---|---|---|
| `behavioral_inner` | 153,526 | 3.249 ns | **498.8 us** | 3,232 | 3,611 | 7 | **1.61M** |
| `explicit_mem` | 87,618 | 6.050 ns | 530.1 us | 3,789 | 2,590 | 11 | 2.01M |

**Good HLS practice wins**, on wall-clock time and on area-delay product, and the
margin widens with L (on LUT-microseconds: 1.25x at L=8, 2.4x at L=16 against
the register-file explicit variant, which is the fastest explicit version).

### Fairness check on that table

The `explicit` register-file variant is quicker in raw time at L=8 (305 us) but
it keeps all the big-integer state internally, so its 6,538 LUTs include storage
that `behavioral_inner` and `explicit_mem` push out to an external port. Only
`behavioral_inner` vs `explicit_mem` is matched on storage, and that is the pair
quoted above. Neither implementation is hand-tuned; both are straightforward.

The one thing most likely to move the result is the explicit machine's 6.05 ns
path. If the phase multiplexer and the dynamically indexed accumulator can be
restructured, the conclusion would need revisiting — that is the honest caveat,
and it is the same class of win the core_v2 refactor found elsewhere.

## Why the explicit machine cannot be clocked faster — four attempts

The 6.05 ns path is the single number that decides the comparison, so it was
worth attacking. It did not yield, and the reason is structural.

Reported critical path of the default `explicit_mem`:
`'mul' ('mfac') -> 'mul' ('mul_ln167')`, 5.157 ns — the reduction factor is
computed by one multiply and consumed by another on the next transition.

| attempt | where the reduction factor is computed | est. period |
|---|---|---|
| default | `PH_MULC`, one transition before its first use | **6.05 ns** |
| 1 | `PH_MUL` at `j_in == 1` | 10.21 ns |
| 2 | `PH_MUL` at `j_in == NLIMBS-1` | 10.21 ns |
| 3 | `PH_MUL`, reading a latched copy of `t[0]` | 10.10 ns |

Every attempt to buy slack made it worse, and the path moved rather than
shortening: after attempt 3 it reads
`'load' W -> 'mul' ('mul_ln184')`, 10.1 ns — the working-memory read in `PH_MUL`
chained all the way into the reduction pass's product.

**The cause is dynamic indexing across mutually exclusive phases.** `j_in` is a
runtime value, so Vitis cannot prove that the `t[j_in]` written in `PH_MUL` is
not the `t[j_in]` read in `PH_RED`, and it does not exploit the fact that the
two phases never execute in the same transition. It therefore builds one
combinational chain through both phases' arithmetic. Latching `t[0]` into its own
register (attempt 3) removes that one alias but not the general one.

This is a real cost of the flat-state-machine style under this tool, and it is
worth stating in the methodology: a single flat loop whose phases share a
dynamically indexed array gets scheduled as if all the phases were one, and the
critical path is their sum. Regional pipelining, which is what
`behavioral_inner` gets, builds narrow deep pipelines instead and clocks nearly
2x faster.

The default arrangement is the best of the four and is what the comparison
quotes. All four produce the correct plaintext.

## Prediction on record, before the data lands

If the pass-drain account above is the real mechanism, then the explicit
advantage should depend on **pipeline depth relative to work per pass**, not on
L alone. So:

> `W64` (512-bit key, 64-bit limbs, L=8) should show a **larger** explicit
> advantage than `L8` (256-bit key, 32-bit limbs, L=8), because a 64x64 limb
> multiplier is deeper and each pass boundary therefore costs more to drain,
> while the work per pass is the same 8 limbs.

Both configurations are queued. If `W64` instead matches `L8`, the drain account
is wrong and the gap is something else.

This also sharpens the rule into something more predictive than "work the
scheduler cannot collapse": **the method pays in proportion to how often the
schedule is forced to drain.** The cache (`2L+3`), AES-CBC (a drain per block)
and this result are all consistent with that reading.

### Confirmed

Ordered by limbs per pass, which is what the drain account says should matter:

| configuration | L | limb | inner cycles | explicit cycles | ratio |
|---|---|---|---|---|---|
| 256-bit, 64-bit limbs | 4 | **64** | 81,402 | 27,854 | **2.92** |
| 128-bit | 4 | 32 | 30,594 | 14,030 | 2.18 |
| 512-bit `W64` | 8 | **64** | 380,046 | 174,658 | **2.18** |
| 256-bit | 8 | 32 | 153,526 | 87,618 | 1.75 |
| 512-bit `W16` | 32 | **16** | 2,738,182 | 2,269,883 | 1.21 |
| 1024-bit | 32 | 32 | 5,533,798 | 4,532,922 | 1.22 |
| 2048-bit | 64 | 32 | 38,867,110 | 34,899,290 | 1.11 |

**The prediction held twice.** At fixed L=8, deepening the limb multiplier from
32 to 64 bits raised the advantage from 1.75 to 2.18. Pushing it further —
deepest multiplier with shortest passes, L=4 with 64-bit limbs — gave **2.92**,
the largest advantage anywhere in the study. And the two configurations with
similar depth-to-work ratios but different operand lengths (L=4/32-bit and
L=8/64-bit) land on the same 2.18.

The advantage tracks pipeline depth relative to work per pass, not L.
**The drain account holds**, and nothing else here explains that ordering.

## Correction: there is no feasibility cliff for the real competitor

Earlier in this file the DSP growth of `behavioral` was read as meaning the
natural description cannot be implemented at usable key sizes. That conclusion
does not survive `behavioral_inner`, and it should not be repeated.

`behavioral_inner` at **L=64, a real 2048-bit key**: 38,867,110 cycles,
3.382 ns estimated period, **6,709 LUT, 14,251 FF, 7 DSP**. It is a perfectly
ordinary, perfectly implementable RSA core — 296 MHz, 131 ms per private-key
operation. Resources are essentially flat from L=2 to L=64 (LUT 2,628 to 6,709,
DSP 7 throughout, period 2.74 to 3.81 ns).

The cliff is real only for the two formulations that ask for `II=1` on the
exponent loop, and asking for that is the mistake, not the description style.
Quoting the cliff against a competent baseline would be misleading.

## Place and route, first measured pair

`behavioral_inner_L8`: **Post-Route 3.284 ns, timing met, 1,586 LUT, 2,236 FF,
7 DSP, 9 BRAM** -> 304.5 MHz, 504.2 us per exponentiation, 799,661 LUT.us.

Note the HLS estimate said 3,232 LUT and post-route is 1,586 — **2.0x
pessimistic**, in the same direction as the arbiter. The ratio is not stable
across designs, so the two descriptions must both be placed and routed before
any area claim is made.

## Final result, all key sizes

Matched storage (external single-port working memory), 4 ns target, HLS
estimates. `behavioral_inner` is the competent-practice baseline.

| L | key bits | inner cycles | explicit cycles | cycle ratio | inner | explicit | winner |
|---|---|---|---|---|---|---|---|
| 2 | 64 | 7,618 | 2,652 | 2.87 | 22.4 us | 15.7 us | method 1.42x |
| 4 | 128 | 30,594 | 14,030 | 2.18 | 93.4 us | 82.8 us | method 1.13x |
| 8 | 256 | 153,526 | 87,618 | 1.75 | 498.8 us | 530.1 us | HLS 1.06x |
| 16 | 512 | 864,838 | 610,154 | 1.42 | 2,609 us | 3,691 us | HLS 1.41x |
| 32 | 1024 | 5,533,798 | 4,532,922 | 1.22 | 18,356 us | 27,424 us | HLS 1.49x |
| 64 | **2048** | 38,867,110 | 34,899,290 | 1.11 | **131,449 us** | **211,141 us** | **HLS 1.61x** |

LUT at 2048 bits: 6,709 (inner) against 8,743 (explicit). Slower *and* larger.

The cycle-ratio decay matches the closed form with no fitted parameters:
predicted 1.74 / 1.39 / 1.20 / 1.10 against measured 1.75 / 1.42 / 1.22 / 1.11
at L = 8 / 16 / 32 / 64 — within 2.2% everywhere.

### All three explicit variants at 2048 bits — none wins

Quoting one explicit implementation would be a weak basis for a negative
result, so all three were taken to the real key size. HLS estimates, 4 ns.

| design | cycles | period | time | LUT | FF | DSP | LUT.us |
|---|---|---|---|---|---|---|---|
| `behavioral_inner` | 38,867,110 | 3.382 ns | **131.4 ms** | **6,709** | 14,251 | 7 | **8.8e8** |
| `explicit`, registers | 34,374,362 | 3.847 ns | 132.2 ms | 31,217 | 23,826 | 7 | 41.3e8 |
| `explicit_mem`, port-bound | 34,899,290 | 6.050 ns | 211.1 ms | 8,743 | 9,468 | 11 | 18.5e8 |

The method's best variant is a **dead heat on time** (132.2 vs 131.4 ms, a 0.6%
loss) and gets there with **4.65x the LUTs**. Its 11% cycle saving is spent
exactly on the slightly worse clock, and the registers that buy that clock are
what cost the area: two 2048-bit ladder slots plus the accumulator in
flip-flops behind dynamic multiplexers is 31,217 LUT, against 6,709 for a
design holding the same state in nine block RAMs.

Register-file explicit LUT growth: 6,538 / 9,639 / 16,866 / 31,217 at
L = 8 / 16 / 32 / 64 — roughly doubling per doubling of L.

**The verdict no longer depends on which implementation is quoted.**

### Neither description is a strawman

The single-multiplier bound answers the obvious objection. A CIOS modexp with
one multiplier issues `2L^2` limb products per modular multiply and cannot
average below one cycle each.

| L | key bits | products | `behavioral_inner` | `explicit_mem` |
|---|---|---|---|---|
| 8 | 256 | 65,920 | 2.329 | 1.329 |
| 16 | 512 | 525,824 | 1.645 | 1.160 |
| 32 | 1024 | 4,200,448 | 1.317 | 1.079 |
| 64 | **2048** | 33,579,008 | **1.157** | **1.039** |

At the real key size the baseline wastes 15.7% of its cycles and the explicit
machine wastes 3.9%. Both are near-optimal single-multiplier cores. **This is
the whole result in one table:** the method does schedule almost perfectly, and
it buys 11% because 11% is all that was left. At 256 bits there was 57% to win
and the method took most of it; at 2048 bits there is next to nothing.

### Why the clock penalty is not the deciding factor

Worth writing down, because it is what makes the verdict robust and it is the
reason the shift-register accumulator idea was dropped rather than pursued.

At 2048 bits the explicit machine saves **11% of the cycles**. So even if its
6.05 ns path were fixed all the way down to `behavioral_inner`'s 3.38 ns — a
better outcome than the untried redesign is likely to give — the method would
win by **1.11x**, 118.6 ms against 131.4 ms. That is inside the margin ordinary
design effort moves either implementation.

The limit is structural, not a critical path: drains are a vanishing fraction of
the work once L is large, and real RSA is firmly in that regime. Fixing the
clock turns a 1.61x loss into a 1.11x win. Neither number showcases anything.

## Place and route, measured

| design | key bits | post-route | timing | f | cycles | time | LUT | DSP | LUT.us |
|---|---|---|---|---|---|---|---|---|---|
| `behavioral_inner` | 128 | 3.598 ns | met | 277.9 MHz | 30,594 | 110.1 us | 1,109 | 7 | 122,101 |
| `behavioral_inner` | 256 | 3.284 ns | met | 304.5 MHz | 153,526 | 504.2 us | 1,586 | 7 | 799,661 |
| `explicit_mem` | 256 | 5.359 ns | NOT met | 186.6 MHz | 87,618 | **469.5 us** | 2,128 | 11 | 999,096 |
| `behavioral_inner` | 512 | 3.455 ns | met | 289.4 MHz | 864,838 | 2,988 us | 2,606 | 7 | 7,786,728 |
| `behavioral_inner` | 1024 | 3.437 ns | met | 291.0 MHz | 5,533,798 | 19,020 us | 4,682 | 7 | 89,050,235 |
| **`behavioral_inner`** | **2048** | **3.591 ns** | **met** | 278.5 MHz | 38,867,110 | **139,572 us** | 8,353 | 7 | 1.166e9 |
| **`explicit_mem`** | **2048** | **6.368 ns** | NOT met | 157.0 MHz | 34,899,290 | **222,239 us** | 8,141 | 11 | 1.809e9 |
| `behavioral_mem` | 256 | 5.979 ns | NOT met | 167.3 MHz | 19,404 | 116.0 us | 51,268 | 94 | 5,947,088 |

**The routed 2048-bit verdict: HLS wins 1.59x on time at the same area**
(139.6 vs 222.2 ms, 8,353 vs 8,141 LUT), and only the baseline closes timing.

### Place and route reversed the 256-bit ordering

On estimates `behavioral_inner` won on time by 1.06x (498.8 vs 530.1 us).
Routed, `explicit_mem` came in at **5.359 ns against the estimated 6.05**, and
the comparison flips: **469.5 vs 504.2 us, a 1.07x win for the method.**

**Estimates miss in both directions, by different amounts, within this one
study.** LUT: 3,232 estimated vs 1,586 routed (2.0x pessimistic) on
`behavioral_inner`; 85,706 vs 51,268 (1.7x) on `behavioral_mem`. Period: 4.657
estimated vs 5.979 routed on `behavioral_mem` (optimistic), 6.05 vs 5.359 on
`explicit_mem` (pessimistic). Nothing about area or frequency is quotable from
an HLS report, in either direction.

Two things survive the reversal: on area-delay product `behavioral_inner` is
still ahead at 256 bits (799,661 vs 999,096 LUT.us) and is the only one of the
pair that closes timing at 4 ns; and the 11% cycle ceiling at 2048 bits is a
cycle count, so no frequency result touches it. For the method to win at 2048
bits its explicit counterpart would have to route below 3.99 ns against
`behavioral_inner`'s 3.591 ns; it managed 5.359 ns at 256 bits.

## Still open

- L=16 and L=32 for `behavioral_inner` and `explicit_mem`, to test the
  convergence claim. This is the measurement the conclusion turns on.
- Place and route for the headline pairs. HLS estimates are not quotable: on the
  arbiter in this same study they reversed the LUT ordering between the two
  descriptions.
- `W16` / `W64` limb-width check at a fixed 512-bit key, which holds the ladder
  depth constant.
