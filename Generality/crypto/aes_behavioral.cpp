// Behavioral AES-128: one block per loop iteration, all ten rounds inside it.
// The round chain and the key schedule are one dependent path through the
// iteration, which is the natural way to write the cipher.
#include "aes_common.h"

void aes_step(const Block in[NBLOCKS], Block out[NBLOCKS],
              const byte_t key[16], int n)
{
#pragma HLS INTERFACE s_axilite port=in bundle=control
#pragma HLS INTERFACE s_axilite port=out bundle=control
#pragma HLS INTERFACE s_axilite port=key bundle=control
#pragma HLS INTERFACE s_axilite port=n bundle=control
#pragma HLS INTERFACE s_axilite port=return bundle=control

    byte_t prev[16];
#pragma HLS ARRAY_PARTITION variable=prev complete
    for (int i = 0; i < 16; i++) prev[i] = 0;   // IV = 0

BLOCK_LOOP:
    for (int b = 0; b < NBLOCKS; b++) {
#pragma HLS PIPELINE II=1
        if (b >= n) continue;

        byte_t s[16], rk[16];
#pragma HLS ARRAY_PARTITION variable=s complete
#pragma HLS ARRAY_PARTITION variable=rk complete
        for (int i = 0; i < 16; i++) {
#pragma HLS UNROLL
            rk[i] = key[i];
#ifdef CBC_MODE
            s[i]  = (byte_t)(in[b].b[i] ^ prev[i] ^ key[i]);
#else
            s[i]  = (byte_t)(in[b].b[i] ^ key[i]);
#endif
        }
    ROUND_CHAIN:
        for (int r = 1; r <= NROUNDS; r++) {
#pragma HLS UNROLL
            aes_key_next(rk, r);
            aes_round(s, rk, r == NROUNDS);
        }
        for (int i = 0; i < 16; i++) {
#pragma HLS UNROLL
            out[b].b[i] = s[i];
        }
#ifdef CBC_MODE
        for (int i = 0; i < 16; i++) {
#pragma HLS UNROLL
            prev[i] = s[i];
        }
#endif
    }
}
