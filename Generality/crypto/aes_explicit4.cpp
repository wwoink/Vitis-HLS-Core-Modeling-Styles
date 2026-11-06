// AES-128 as synchronous sequential processes -- ten transitions per block,
// with the two merges placed on the cheapest round instead of the dearest.
//
// aes_explicit3.cpp reaches ten transitions by folding the load into round 1
// and the store into round 10. That is the right transition count and the
// wrong placement. A pipelined loop is costed by its heaviest transition, and
// round 1 is already the longest path in the cipher: SubBytes -> MixColumns ->
// AddRoundKey. Prepending the initial AddRoundKey to it lengthens the
// transition that sets the clock, while round 10 -- which omits MixColumns and
// is the shortest round -- stays under-used.
//
// So rotate the load to the far end of the block. One transition does round
// 10, the store, and the *next* block's load; rounds 1..9 are pure cipher
// rounds and all nine are identical. The extra XOR layer now lands behind
// SubBytes -> AddRoundKey, with MixColumns' delay as the slack it spends.
// Block 0 is loaded in a prologue outside the modeled loop.
//
// A second consequence, specific to CBC: the chaining value is produced and
// consumed inside one transition, so it is no longer architectural state.
// aes_explicit.cpp through aes_explicit3.cpp all hold a `prev` register for it;
// this version has none. The recurrence did not go away -- it was absorbed into
// the transition that was already carrying the state it feeds.
//
//   transitions per block: 10 (as aes_explicit3.cpp), heavy transitions: 1 (was 2)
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
    ap_uint<32> blk   = 0;        // block being processed
    ap_uint<8>  round = 1;        // 1..10, one cipher round each

    // ---- prologue: load block 0 (IV = 0, so no chaining term) ----
    for (int i = 0; i < 16; i++) {
#pragma HLS UNROLL
        rk[i] = key[i];
        s[i]  = (byte_t)(in[0].b[i] ^ key[i]);
    }

STEP_LOOP:
    for (int c = 0; c < MAX_STEPS; c++) {
#pragma HLS PIPELINE II=1
        if (blk >= (ap_uint<32>)n) continue;

        if (round < NROUNDS) {
            // Rounds 1..9: pure cipher rounds, all nine identical.
            aes_key_next(rk, (int)round);
            aes_round(s, rk, false);
            round++;
        } else {
            // Round 10, the store, and the next block's load, in one
            // transition. NBLOCKS is a power of two, so the wrap costs a mask
            // rather than a comparator; the wrapped read on the last block is
            // discarded by the guard above.
            aes_key_next(rk, NROUNDS);
            aes_round(s, rk, true);               // s is now the ciphertext
            ap_uint<32> nxt = (blk + 1) & (NBLOCKS - 1);
            for (int i = 0; i < 16; i++) {
#pragma HLS UNROLL
                byte_t ct = s[i];
                out[blk].b[i] = ct;
#ifdef CBC_MODE
                s[i] = (byte_t)(in[nxt].b[i] ^ ct ^ key[i]);
#else
                s[i] = (byte_t)(in[nxt].b[i] ^ key[i]);
#endif
                rk[i] = key[i];
            }
            blk++;
            round = 1;
        }
    }
}
