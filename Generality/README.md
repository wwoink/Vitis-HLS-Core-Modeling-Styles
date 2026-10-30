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
| `crypto/` | AES-128, ECB and CBC | **Splits on the recurrence.** A clear loss on ECB, a clear win on CBC. |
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

## AES-128

256 blocks, one key schedule, measured on `BLOCK_LOOP` (behavioural) and
`STEP_LOOP` (explicit, 12 steps per block).

| | behavioural | explicit | |
|---|---:|---:|---|
| **ECB** — II | 1 | 1 | |
| ECB — cycles | **267** | 3,074 | behavioural **11.5× fewer** |
| ECB — LUT / FF / BRAM | 9,257 / 2,264 / 212 | **2,616 / 1,134 / 26** | explicit 3.5× / 2.0× / 8.2× smaller |
| **CBC** — II | **10** | **1** | |
| CBC — cycles | 2,562 | 3,073 | behavioural 1.2× fewer |
| CBC — LUT / FF / BRAM | 9,133 / 1,656 / 36 | **2,794 / 1,039 / 26** | explicit 3.3× smaller |

**These are HLS estimates, not post-route measurements.** Treat them as ordering
hints only — elsewhere in this project an HLS area estimate reversed a post-route
ordering, not merely its magnitude. Only the cycle counts and the II values are
exact.

**Read the II row, not the cycle row.** Adding CBC chaining costs the
behavioural cipher a factor of **9.22×** in cycles (267 → 2,562) and its `II`
collapses from 1 to 10, because the recurrence makes the scheduler serialise what
it had been overlapping across blocks. It costs the explicit design **nothing**:
3,074 → 3,073 cycles, `II = 1` throughout, because that design never relied on
inter-block overlap in the first place.

So AES is an honest split, and the paper should present it that way:

- **ECB is a loss for the method.** With no recurrence, the scheduler pipelines
  whole blocks and wins 11.5× on cycles. Writing it explicitly throws that away.
- **CBC is the win.** The explicit design is immune to the recurrence that costs
  the behavioural one an order of magnitude, and it is 3.3× smaller. Even where
  the behavioural version is still slightly ahead on raw cycles, it is far behind
  on area-delay product.

The clock sweeps (`_ck2p5` … `_ck8`) exist because the schedule depends on the
target: the behavioural ECB design trades flip-flops for depth as the target
tightens (2,264 FF at 5 ns up to 7,182 FF at 2.5 ns, with identical cycle
counts). That is the same "clock target is an area knob" effect the cores show.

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
`rsa/collect_rsa.py` writes `rsa/results_rsa.csv`. The RSA configs are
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
