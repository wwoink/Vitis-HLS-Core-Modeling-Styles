# Archived results

Superseded measurements, kept because they document the design progression.
**The sources these were measured on are no longer in this repository** —
they were the AXI/DRAM memory back ends and the pre-improvement versions of
both cores, removed when the on-chip designs replaced them.

All figures below are C/RTL co-simulation, measured with the **stock**
riscv-tests binaries (the UART-dependent builds described in the README).
They are therefore not comparable with the current numbers, which use the
relinked benchmarks: different workload, different instruction counts.

---

## Results

### `Pipelined_Style_Core/src/core.cpp` — AXI/DRAM memory back end (instruction line buffer + write-back data cache)

| Benchmark | Start Clock | End Clock | Total Cycles | # Instructions | Stall  | RTL CPI     | CLK       |
|-----------|-------------|-----------|---------------|-----------------|--------|-------------|-----------|
| QSORT     | 39          | 5013509   | 5013470       | 233942          | 102013 | 21.43039728 | 273.97MHz |
| TOWERS    | 39          | 290145    | 290106        | 11938           | 2676   | 24.30105545 | 273.97MHz |
| MEMCPY    | 39          | 746602    | 746563        | 37074           | 4629   | 20.13710417 | 273.97MHz |
| MULTIPLY  | 39          | 926685    | 926646        | 60594           | 8584   | 15.29270225 | 273.97MHz |
| RSORT     | 39          | 8441249   | 8441210       | 372918          | 21706  | 22.635566   | 273.97MHz |
| DHRYSTONE | 39          | 5167805   | 5167766       | 231368          | 45786  | 22.33569897 | 273.97MHz |
| VVADD     | 39          | 256473    | 256434        | 11072           | 2048   | 23.16058526 | 273.97MHz |
| MEDIAN    | 39          | 359330    | 359291        | 15427           | 4095   | 23.28975173 | 273.97MHz |

### `Pipelined_Style_Core/src/onchip_core.cpp` — on-chip memory only

| Benchmark | Start Clock | End Clock | Total Cycles | # Instructions | Stall  | RTL CPI     | CLK       |
|-----------|-------------|-----------|---------------|-----------------|--------|-------------|-----------|
| QSORT     | 39          | 1679854   | 1679815       | 233942          | 102013 | 7.180476357 | 303.34MHz |
| TOWERS    | 39          | 73149     | 73110         | 11938           | 2676   | 6.124141397 | 303.34MHz |
| MEMCPY    | 39          | 208594    | 208555        | 37074           | 4629   | 5.62537088  | 303.34MHz |
| MULTIPLY  | 39          | 345969    | 345930        | 60594           | 8584   | 5.708981087 | 303.34MHz |
| RSORT     | 39          | 1973199   | 1973160       | 372918          | 21706  | 5.291136907 | 303.34MHz |
| DHRYSTONE | 39          | 1385849   | 1385810       | 231368          | 45786  | 5.989635559 | 303.34MHz |
| VVADD     | 39          | 65679     | 65640         | 11072           | 2048   | 5.928468208 | 303.34MHz |
| MEDIAN    | 39          | 97509     | 97470         | 15427           | 4095   | 6.318143515 | 303.34MHz |

Both tables are the same pipelined design (`Pipelined_Style_Core`), differing only in memory back end: `core.cpp` targets external AXI/DRAM with a cache, `onchip_core.cpp` targets fixed-latency on-chip block RAM. This matches the two interchangeable memory back ends described in the paper (Section V-C).

### `Algorithmic_Style_Core/src/core.cpp` — non-pipelined implementation, inline off

| Benchmark | Start Clock | End Clock | Total Cycles | # Instructions | RTL CPI     | CLK       |
|-----------|-------------|-----------|---------------|-----------------|-------------|-----------|
| QSORT     | 39          | 13081012  | 13080973      | 233751          | 55.96114241 | 211.79MHz |
| TOWERS    | 39          | 693033    | 692994        | 11943           | 58.02511932 | 211.79MHz |
| MEMCPY    | 39          | 2097499   | 2097460       | 37094           | 56.54445463 | 211.79MHz |
| MULTIPLY  | 39          | 3338221   | 3338182       | 60550           | 55.13099917 | 211.79MHz |
| RSORT     | 39          | 21210939  | 21210900      | 372955          | 56.87254495 | 211.79MHz |
| DHRYSTONE | 39          | 13133861  | 13133822      | 231394          | 56.75956161 | 211.79MHz |
| VVADD     | 39          | 618602    | 618563        | 11018           | 56.14113269 | 211.79MHz |
| MEDIAN    | 39          | 861001    | 860962        | 15382           | 55.97204525 | 211.79MHz |

These numbers confirm what Section IV-B of the paper predicts: with no explicit pipeline structure in the source, the scheduler falls back to the conservative case on nearly every register-file access, landing around 55–58 cycles per instruction versus the pipelined core's ~5–24 (see tables above, depending on memory back end).

### `Algorithmic_Style_Core/src/core.cpp` — non-pipelined implementation, inline on

