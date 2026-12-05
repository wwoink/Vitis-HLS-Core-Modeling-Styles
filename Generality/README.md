# Generality — does the method work away from a processor?

The paper's central claim is methodological: **state the architectural structure
explicitly in C++ rather than hoping the scheduler infers it.** The RISC-V cores
are the main evidence, but a reader is entitled to ask whether the result is
about the method or just about processors. These two designs answer that, and
they do not both answer it favourably.

Each design is written **twice** — once behaviourally, once as explicit
synchronous processes with one flat `II = 1` loop — and the two are measured
against each other with the same testbench and the same part
(`xcku5p-ffvb676-2-e`).

| Directory | Design | Verdict for the method |
|---|---|---|
| `crypto/` | AES-128 encryption, ECB and CBC | **Splits on the recurrence.** A clear win on CBC; on ECB a loss while the description stays folded, and parity once it does not. |
| `rsa/` | RSA private-key modular exponentiation (Montgomery ladder over CIOS) | **A loss**, and the rule predicted it. |

## The rule these produced

> Explicit modeling pays **in proportion to how often the schedule is forced to
> drain.**

Each pipelineable region costs its depth on entry and exit. Collapsing
everything into one flat `II = 1` loop removes that drain cost — so the win is
`O(1)` per region, and it vanishes when there is a lot of work between drains.
This is the sharpened form; an earlier phrasing ("work the scheduler cannot
collapse or overlap") explains the same data less precisely.

That rule is falsifiable, and it has been tested in both directions. It survived
being refuted once: a prediction that burst work would raise the behavioural
arbiter's `II` was wrong — it raised the critical path instead — and correcting
it produced the port-bound experiment. It then made a *correct negative*
prediction about RSA before the RSA runs happened.

## AES-128 encryption

**Encryption only**, in both modes: the sources carry the forward S-box, an
`xtime` that multiplies by 2, and a key schedule that ascends from round key
*r*−1 to *r*. There is no inverse S-box, no ×9/×11/×13/×14 for InvMixColumns
and no reverse key schedule.

That is deliberate, and it is worth stating why, because CBC carries the result
below. **CBC decryption has no serial recurrence**: `P_i = D(C_i) XOR C_{i-1}`
depends on the previous *ciphertext* block, which is already in memory, not on
the previous block's result. So a behavioural CBC *decryption* would pipeline at
`II = 1` and the explicit description would have nothing to win. CBC
*encryption* is serial by construction -- no description of it can be
parallelised, and it is the direction that cannot be avoided in use.

This does not narrow the claim, because the **ECB column is already that
control**: it is the no-recurrence case, and there the behavioural arm wins
outright and is only matched at `explicit5`. CBC decryption would land in the
same regime. Both halves of the rule are therefore measured here -- recurrence
present, the method pays; recurrence absent, it does not.

256 blocks, one key schedule. **Seven descriptions of the same cipher**, each
including `aes_common.h`, so `aes_round()` and `aes_key_next()` are shared and
the only variable between them is where the cycle boundary falls and how much
state crosses it.

| source | transitions per block | what changed |
|---|---|---|
| `aes_behavioral.cpp` | — | one block per iteration, ten rounds unrolled inside it |
| `aes_explicit.cpp` | 12 | the folded baseline: a load transition, ten rounds, a store transition |
| `aes_explicit2.cpp` | 11 | load folded into round 1 |
| `aes_explicit3.cpp` | 10 | store folded into round 10 as well |
| `aes_explicit4.cpp` | 10 | the same two folds rotated onto round 10, the cheapest round |
| `aes_explicit5.cpp` | 1 | eleven blocks in flight — the pipelined point (ECB only) |
| `aes_explicit5u.cpp` | 1 | as above, key-schedule prologue unrolled: it buys 15 cycles for 650 LUT |

All numbers below are **post-route** (`AreaReport` and `CP_ROUTE` from
`export_impl.xml`), at a 2.5 ns target with timing met in every configuration.
Cycles are whole-function latency, so each variant is charged its own prologue
and pipeline drain. Every variant passes FIPS-197 Appendix C.1 **and** reproduces
the behavioural all-block checksum in its mode.

| ECB | II | cycles | CP (ns) | LUT | FF | time |
|---|---|---:|---:|---:|---:|---:|
| behavioural | 1 | **297** | **2.180** | 4,359 | 4,565 | **647 ns** |
| explicit | 1 | 3,093 | 2.267 | 3,764 | **1,262** | 7,012 ns |
| explicit2 | 1 | 2,838 | 2.253 | 2,977 | 1,459 | 6,394 ns |
| explicit3 | 1 | 2,582 | 2.200 | 3,056 | 1,490 | 5,680 ns |
| explicit4 | 1 | 2,581 | 2.293 | **2,805** | 1,484 | 5,918 ns |
| explicit5 | 1 | 342 | 2.228 | 4,359 | 3,913 | 762 ns |
| explicit5u | 1 | 327 | 2.258 | 5,009 | 3,490 | 738 ns |

| CBC | II | cycles | CP (ns) | LUT | FF | time |
|---|---|---:|---:|---:|---:|---:|
| behavioural | **10** | 2,582 | 2.408 | 4,497 | 1,909 | 6,217 ns |
| explicit | 1 | 3,092 | **2.178** | **2,616** | **1,200** | 6,734 ns |
| explicit2 | 1 | 2,837 | 2.228 | 3,030 | 1,547 | 6,321 ns |
| explicit3 | 1 | 2,581 | 2.215 | 3,263 | 1,741 | **5,717 ns** |
| explicit4 | 1 | 2,581 | 2.259 | 2,874 | 1,495 | 5,830 ns |

**Read the II row, not the cycle row.** Adding CBC chaining collapses the
behavioural cipher's `II` from 1 to 10, because `prev[16]` — the only array it
declares outside the loop — is written at the end of one iteration and read at
the start of the next, with the whole ten-round chain between them. It costs the
explicit design **nothing**: `II = 1` in both modes, 3,093 → 3,092 cycles,
because that design never relied on inter-block overlap.

Three results worth stating precisely:

- **CBC is the win, and at ten transitions it wins both axes.** `explicit3` is
  0.92× the behavioural time and 0.73× its area simultaneously; `explicit4`
  trades a little time for more area and takes the best area-delay product,
  0.60× behavioural. The twelve-transition baseline is the smallest design
  outright at 2,616 LUT. That the style offers a *dial* across that range is
  itself the argument for it — the behavioural version has no equivalent knob,
  because its `II` is whatever the recurrence dictates.
- **The folded ECB loss measured a choice, not a ceiling.** It is a loss of
  10.8× only while the description holds one block of round state.
  `aes_explicit5.cpp` holds eleven, advancing a ten-stage pipeline every
  transition, and lands at **exactly equal LUT count** (4,359 both sides) with
  14% fewer flip-flops and a clock 2.2% slower — reducing the gap to 1.18× on
  this 256-block run and ~1.02× asymptotically, since both arms are `II = 1`.
  Call that parity, not a win; its value is in what it rules out.
- **The behavioural arm is not naive about folding.** Between ECB and CBC its
  own BRAM falls 101 → 6 and its flip-flops 4,565 → 1,909, because at `II = 10`
  only one round is live per cycle. The distinction is that the explicit
  description folds at a granularity the designer chooses while keeping
  `II = 1`, not that the tool fails to fold.

**On area estimates.** The HLS estimates that an earlier revision of this file
quoted were wrong by about 2.5× and, four separate times in this study, named
the wrong resource or reversed a post-route ordering. The most recent instance:
unrolling the key-schedule prologue was predicted to cost 80 extra BRAM18s and
post-route cost 650 LUTs and two BRAMs instead. Only post-route numbers appear
above. [`results.csv`](results.csv) carries both families side by side, in
columns named `est_*` and `pr_*`, so the gap can be inspected rather than taken
on trust; quote the `pr_*` columns.

`explicit5u` is kept because the trade it measures is a real one and not
obviously bad in advance: unrolling the prologue removes 15 of the 30 cycles the
key schedule costs, which is 3.1% of whole-function time, and pays 14.9% more
LUTs for it — 11.4% worse on area-delay product. It is a loss on the axis this
study cares about, not on every axis.

**BRAM is deliberately omitted from the tables.** Allocation across these builds
ranges from 2 to 101 for designs that all read one 256-byte substitution table,
and the variation among the explicit variants is not yet explained. The one
BRAM figure that *is* understood is behavioural ECB's 101: ten unrolled rounds ×
16 bytes = 160 concurrent S-box reads ÷ 2 ports per BRAM18.

The clock sweeps (`_ck2p5` … `_ck8`) exist because the schedule depends on the
target. Both ends of the behavioural ECB sweep are now placed and routed, and
the target turns out to move three resources at once with the source, `II` and
cycle count essentially fixed (297 vs 286 cycles):

| behavioural ECB | depth | LUT | FF | BRAM | routed CP |
|---|---:|---:|---:|---:|---:|
| 5 ns target | 13 | 8,369 | 2,962 | 26 | 2.818 ns |
| 2.5 ns target | 24 | **4,359** | 4,565 | 101 | 2.180 ns |

Tightening the target costs 1,603 flip-flops, which is the "clock target is an
area knob" effect the cores show -- a deeper schedule duplicates more live
values. But it also **halves the LUTs**, because the tool moves the S-box tables
out of fabric and into block RAM (26 → 101 BRAM18). The knob is not single-axis:
in a design with lookup tables it also governs storage binding.

This is the clearest instance of why only post-route numbers appear here. The
estimates put LUT at 9,257 (5 ns) and 10,761 (2.5 ns) -- *rising* as the target
tightens, the opposite of the measured direction -- and report 212 BRAM at both
targets, modelling none of the rebinding that drives the result.

## RSA

Private-key modular exponentiation: Montgomery ladder over Montgomery CIOS
multiplication, 32-bit limbs, key sizes 64–2048 bits, no CRT.
[`rsa/SPEC.md`](rsa/SPEC.md) is the locked specification, written before any
code, including its registered predictions — **one of which the measurements
refuted.** [`rsa/NOTES.md`](rsa/NOTES.md) is the full record and
[`rsa/results_rsa.csv`](rsa/results_rsa.csv) the data, 55 configurations.

**The result is negative, and it belongs in the paper as a negative result.**
Against `rsa_behavioral_inner.cpp` — the version a competent HLS user actually
writes, with the inner limb loops pipelined and the exponent loop left
sequential, sharing one Montgomery multiplier — explicit modeling wins at 64 and
128-bit keys and **loses from 256 bits up**. Placed and routed at 2048 bits, the
real key size:

| | cycles/op | post-route | LUT | time per exponentiation |
|---|---|---|---:|---:|
| `rsa_behavioral_inner.cpp` | more | 3.591 ns, timing **met**, 278.5 MHz | 8,353 | **139.6 ms** |
| `rsa_explicit_mem.cpp` | fewer | 6.368 ns, timing **not met**, 157.0 MHz | 8,141 | 222.2 ms |

HLS wins by **1.59×** at the same area. All three explicit variants were taken to
2048 bits and none wins; the best of them ties on time at **4.65× the LUTs**. The
verdict does not depend on which implementation is quoted.

**Why, in one sentence.** A single-multiplier CIOS modexp cannot average below
one cycle per limb product. At 2048 bits the behavioural baseline already wastes
only 15.7% of its cycles and the explicit design 3.9% — the method schedules
almost perfectly, but there was only 11% left to win. At 256 bits there was 57%
and it took most of it. This is exactly what the drain rule predicts: lots of
regular work between drains, so little drain cost to remove.

**Do not claim a feasibility cliff.** The two explicit-style RSA variants that
ask Vitis for `II = 1` on the *exponent* loop fall apart spectacularly, but
that is a mistake in how they were written, not a property of the description
style — `behavioral_inner` is an ordinary implementable 2048-bit core at 7 DSPs.

Four things from this study are quotable on their own, and are in `NOTES.md`:
the two pragmas that are silently ineffective (`ALLOCATION operation` under
`PIPELINE II=1`, and `BIND_STORAGE` on a local array), the `9L+3` port-bound
law, and the closed-form cycle-ratio model that holds to 2.2% with no fitted
parameters.

## Running it

```bash
./run.sh crypto explicit_cbc csim        # C simulation
./run.sh crypto explicit_cbc csynth      # C synthesis: II, latency, area estimate
./run.sh rsa    explicit_mem_L8  both
./run.sh crypto explicit_cbc impl        # place and route (slow)
```

The variant name is the config file: `syn_<variant>.cfg` in the design
directory. List them with `ls crypto/syn_*.cfg` or `ls rsa/syn_*.cfg`. Variants
are selected entirely by `-D` flags in those configs (`CBC_MODE`, `KEY_BITS`,
`LIMB_BITS`, `BANK_W`, `MULT_LIMIT`, …), so one source serves every row.

Set `VITIS_BIN` if Vitis is not at `C:/Xilinx/2025.1/Vitis/bin`.

`collect.py` writes `results.csv` from every `build_*` directory;
`rsa/collect_rsa.py` writes `rsa/results_rsa.csv`. Both report latency twice —
`loop_cycles` for the main loop alone and `func_cycles` for the whole function,
which is what the tables above quote, since it charges each variant for its own
prologue and drain. `collect.py` picks that main loop **by name**: the first
loop row in a synthesis report is often a prologue, and for `explicit5` it is
`KEY_SCHEDULE`, whose `II` of 10 would otherwise be published as that design's
initiation interval. The RSA configs are
generated — run `py -3 rsa/gen_cfgs.py` and `py -3 rsa/gen_cfgs_mem.py` to
rewrite them rather than editing 67 files by hand.

**Check `II` by loop name**, never by position: the first `Final II` line in a
synthesis log is usually a reset or load loop, not the design's main loop.
`run.sh` already prints them by name.

Before synthesising anything, the RSA phase machines can be checked in Python —
`py -3 rsa/check_model.py` and `rsa/check_mem_model.py` mirror both state
machines and verify the transition counts at six key sizes and three limb
widths. Both models were validated that way before a single synthesis run, and
the in-place slot aliasing was proved safe the same way.
