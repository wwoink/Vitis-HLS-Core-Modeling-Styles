// AES-128 as synchronous sequential processes: one round per modeled iteration.
//
// The round state and the key schedule are persistent architectural state, and
// each iteration consumes the value established at the previous boundary. The
// cipher does the same work; what changes is that a modeled transition now
// contains one round instead of ten, so the recurrence is one round deep.
//
// The architectural price is the familiar one: a block now takes twelve
// transitions instead of one: a load, ten rounds, and a store.
#include "aes_common.h"

#define MAX_STEPS (NBLOCKS * (NROUNDS + 2))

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
    ap_uint<8>  round = 0;        // 0 = load, 1..10 = rounds, 11 = store
    for (int i = 0; i < 16; i++) { s[i] = 0; rk[i] = 0; }

STEP_LOOP:
    for (int c = 0; c < MAX_STEPS; c++) {
#pragma HLS PIPELINE II=1
        if (blk >= (ap_uint<32>)n) continue;

        if (round == 0) {
            for (int i = 0; i < 16; i++) {
#pragma HLS UNROLL
                rk[i] = key[i];
#ifdef CBC_MODE
                s[i]  = (byte_t)(in[blk].b[i] ^ prev[i] ^ key[i]);
#else
                s[i]  = (byte_t)(in[blk].b[i] ^ key[i]);
#endif
            }
            round = 1;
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
            round = 0;
        }
    }
}
