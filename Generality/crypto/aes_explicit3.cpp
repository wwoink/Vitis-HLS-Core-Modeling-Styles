// AES-128 as synchronous sequential processes -- ten transitions per block,
// which is the floor: one transition per cipher round and no overhead.
//
// Both of aes_explicit.cpp's non-round transitions are folded away:
//   - the load and initial AddRoundKey join the round-1 transition, as in
//     aes_explicit2.cpp;
//   - the store joins the round-10 transition, since the state is final once
//     that round has been applied.
//
// The second merge is the one to watch. In CBC mode `prev` is now written at
// the end of a transition that also computes a full round, and it is read at
// the start of the next block's round-1 transition. The write therefore has to
// be scheduled early enough for an adjacent iteration to consume it, or the
// tool must raise the II. aes_explicit.cpp got this for free because its
// round==11 transition did nothing but copy.
//
//   transitions per block: 10 (was 12)
#include "aes_common.h"

#define TRANSITIONS NROUNDS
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
    ap_uint<8>  round = 1;        // 1..10, one cipher round each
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
        } else if (round < NROUNDS) {
            aes_key_next(rk, (int)round);
            aes_round(s, rk, false);
            round++;
        } else {
            // Final round and store, in one transition.
            aes_key_next(rk, NROUNDS);
            aes_round(s, rk, true);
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
