// AES-128 as synchronous sequential processes -- the fully pipelined point.
//
// aes_explicit.cpp through aes_explicit4.cpp all fold the cipher: one round
// datapath, reused ten times, with one block of round state crossing each
// transition boundary. That was a choice, not a limit. The folded point is what
// the method produces when you decide to hold one block; it is not what the
// method is capable of.
//
// This version makes the opposite choice with the same machinery. The state is
// ELEVEN blocks of round state rather than one -- st[r] holds the block that has
// had r rounds applied to it -- and one transition advances every stage at once.
// Ten round datapaths exist in parallel, ten blocks are in flight, and the
// design retires one block per cycle instead of one block per ten cycles.
//
// Nothing about the modeling style changed. There is still exactly one
// transition per cycle, the state is still named explicitly, and the transition
// is still written as a function of that state. If anything this is the more
// canonical synchronous sequential process: it is a shift register of round
// states, which is how a sub-pipelined AES core is written in RTL. What would
// depart from the method is obtaining this parallelism by unrolling a loop and
// letting the scheduler discover it -- which is precisely what the behavioral
// arm does.
//
// Two consequences of spreading the rounds out in space:
//
//   - The key schedule leaves the loop entirely. Every stage needs a different
//     but fixed round key, so all eleven are computed once in a prologue
//     instead of being carried forward through the transitions. One of the
//     cipher's two recurrences simply stops existing.
//
//   - The S-box is now read 160 times per cycle rather than 16, which is the
//     cost that bought behavioral ECB its 101 BRAMs. Expect this version to
//     pay the same price; a composite-field S-box is the standard fix and is
//     orthogonal to the modeling question.
//
// ECB only. CBC cannot fill a pipeline from a single stream, because block b+1's
// input is block b's output; the pipelined CBC design point needs ten
// interleaved independent streams and is a separate source file.
//
// THIS VARIANT differs from aes_explicit5.cpp in one pragma: the key-schedule
// prologue is unrolled. Measured, it is not worth it. The prologue drops from
// 32 cycles to 17, worth 3.1% of end-to-end time, and costs 650 LUTs (+14.9%)
// and 0.030 ns of clock, so area-delay is 11% worse. It also gives up the
// result that matters -- aes_explicit5.cpp matches behavioral ECB at exactly
// equal LUTs, and this does not. Kept as the measured negative.
//
// Worth recording: csynth predicted the cost would land in BRAM, 96 -> 176.
// Post-route it was 82 -> 84, and the cost landed in LUTs instead. Fourth time
// in this study that the estimates pointed at the wrong resource.
//
//   transitions per block: 1   (stages: 10, blocks in flight: 11)
#include "aes_common.h"

#ifdef CBC_MODE
#error "aes_explicit5.cpp is the ECB pipeline; a single CBC stream cannot fill it."
#endif

#define STAGES      NROUNDS                 // one cipher round per stage
#define FILL        (NROUNDS + 1)           // cycles from load to retire
#define MAX_STEPS   (NBLOCKS + FILL)        // enough to drain the pipeline

void aes_step(const Block in[NBLOCKS], Block out[NBLOCKS],
              const byte_t key[16], int n)
{
#pragma HLS INTERFACE s_axilite port=in bundle=control
#pragma HLS INTERFACE s_axilite port=out bundle=control
#pragma HLS INTERFACE s_axilite port=key bundle=control
#pragma HLS INTERFACE s_axilite port=n bundle=control
#pragma HLS INTERFACE s_axilite port=return bundle=control

    // ---- persistent state: the round state of every block in flight ----
    // st[r] has had r rounds applied; st[0] is the block after the initial
    // AddRoundKey, st[NROUNDS] is a finished ciphertext awaiting its store.
    byte_t st[NROUNDS + 1][16];
#pragma HLS ARRAY_PARTITION variable=st complete
    for (int r = 0; r <= NROUNDS; r++) {
#pragma HLS UNROLL
        for (int i = 0; i < 16; i++) {
#pragma HLS UNROLL
            st[r][i] = 0;
        }
    }

    // ---- prologue: the whole key schedule, once, outside the loop ----
    byte_t rks[NROUNDS + 1][16];
#pragma HLS ARRAY_PARTITION variable=rks complete
    byte_t kw[16];
#pragma HLS ARRAY_PARTITION variable=kw complete
    for (int i = 0; i < 16; i++) {
#pragma HLS UNROLL
        kw[i]     = key[i];
        rks[0][i] = key[i];
    }
    // Unrolled. The ten key_next steps are serially dependent, so unrolling
    // does not make this one cycle -- it hands the scheduler the whole chain to
    // retime freely instead of forcing a loop-carried II of 3. Worth watching:
    // ten S-box lookups in series is a long combinational path, and if the
    // scheduler lets it set the clock it will cost the whole design.
KEY_SCHEDULE:
    for (int r = 1; r <= NROUNDS; r++) {
#pragma HLS UNROLL
        aes_key_next(kw, r);
        for (int i = 0; i < 16; i++) {
#pragma HLS UNROLL
            rks[r][i] = kw[i];
        }
    }

STEP_LOOP:
    for (int c = 0; c < MAX_STEPS; c++) {
#pragma HLS PIPELINE II=1

        // ---- retire the oldest block, before its register is reused ----
        int ob = c - FILL;
        if (ob >= 0 && ob < n) {
            for (int i = 0; i < 16; i++) {
#pragma HLS UNROLL
                out[ob].b[i] = st[NROUNDS][i];
            }
        }

        // ---- advance every stage: st[r] <- round_r(st[r-1]) ----
        // Counting down means each stage reads the value its predecessor held
        // at the start of this transition, which is what a register bank does.
        for (int r = NROUNDS; r >= 1; r--) {
#pragma HLS UNROLL
            byte_t t[16];
#pragma HLS ARRAY_PARTITION variable=t complete
            for (int i = 0; i < 16; i++) {
#pragma HLS UNROLL
                t[i] = st[r - 1][i];
            }
            aes_round(t, rks[r], r == NROUNDS);   // round 10 omits MixColumns
            for (int i = 0; i < 16; i++) {
#pragma HLS UNROLL
                st[r][i] = t[i];
            }
        }

        // ---- admit the next block, with the initial AddRoundKey ----
        for (int i = 0; i < 16; i++) {
#pragma HLS UNROLL
            st[0][i] = (c < n) ? (byte_t)(in[c].b[i] ^ rks[0][i]) : (byte_t)0;
        }
    }
}
