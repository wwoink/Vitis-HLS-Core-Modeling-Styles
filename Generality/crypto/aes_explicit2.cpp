// AES-128 as synchronous sequential processes -- eleven transitions per block.
//
// aes_explicit.cpp spends twelve transitions on a block, of which only ten are
// rounds: a separate round==0 transition loads the block and does the initial
// AddRoundKey, and a separate round==11 transition stores the result. Both are
// architectural overhead, not cipher work.
//
// This version folds the load into the round-1 transition. The initial
// AddRoundKey is a 3-input XOR on the round's input, which costs one XOR layer
// in front of the first S-box rather than a transition of its own. The store
// keeps its own transition here, so `prev` is still written by a transition
// that does nothing else -- see aes_explicit3.cpp for the version that merges
// that one too.
//
//   transitions per block: 11 (was 12)
#include "aes_common.h"

#define TRANSITIONS (NROUNDS + 1)
#define MAX_STEPS   (NBLOCKS * TRANSITIONS)

void aes_step(const Block in[NBLOCKS], Block out[NBLOCKS],
              const byte_t key[16], int n)
{
#pragma HLS INTERFACE s_axilite port=in bundle=control
#pragma HLS INTERFACE s_axilite port=out bundle=control
#pragma HLS INTERFACE s_axilite port=key bundle=control
#pragma HLS INTERFACE s_axilite port=n bundle=control
#pragma HLS INTERFACE s_axilite port=return bundle=control

    // ---- persistent state ----
    byte_t s[16], rk[16];
#pragma HLS ARRAY_PARTITION variable=s complete
#pragma HLS ARRAY_PARTITION variable=rk complete
    byte_t prev[16];
#pragma HLS ARRAY_PARTITION variable=prev complete
    for (int i = 0; i < 16; i++) prev[i] = 0;   // IV = 0
    ap_uint<32> blk   = 0;        // block being processed
    ap_uint<8>  round = 1;        // 1..10 = rounds, 11 = store
    for (int i = 0; i < 16; i++) { s[i] = 0; rk[i] = 0; }

STEP_LOOP:
    for (int c = 0; c < MAX_STEPS; c++) {
#pragma HLS PIPELINE II=1
        if (blk >= (ap_uint<32>)n) continue;

        if (round == 1) {
            // Load, initial AddRoundKey and round 1, in one transition.
            for (int i = 0; i < 16; i++) {
#pragma HLS UNROLL
                rk[i] = key[i];
#ifdef CBC_MODE
                s[i]  = (byte_t)(in[blk].b[i] ^ prev[i] ^ key[i]);
#else
                s[i]  = (byte_t)(in[blk].b[i] ^ key[i]);
#endif
            }
            aes_key_next(rk, 1);
            aes_round(s, rk, false);        // NROUNDS > 1, so never the last
            round = 2;
        } else if (round <= NROUNDS) {
            aes_key_next(rk, (int)round);
            aes_round(s, rk, round == NROUNDS);
            round++;
        } else {
            for (int i = 0; i < 16; i++) {
#pragma HLS UNROLL
                out[blk].b[i] = s[i];
#ifdef CBC_MODE
                prev[i] = s[i];
#endif
            }
            blk++;
            round = 1;
        }
    }
}
