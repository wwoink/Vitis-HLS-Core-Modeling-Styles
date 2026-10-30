#include <cstdio>
#include "aes_common.h"
void aes_step(const Block in[NBLOCKS], Block out[NBLOCKS], const byte_t key[16], int n);

static Block in[NBLOCKS], out[NBLOCKS];
static byte_t key[16];

int main() {
    // FIPS-197 C.1 vector
    const unsigned char K[16] = {0x00,0x01,0x02,0x03,0x04,0x05,0x06,0x07,
                                 0x08,0x09,0x0a,0x0b,0x0c,0x0d,0x0e,0x0f};
    const unsigned char P[16] = {0x00,0x11,0x22,0x33,0x44,0x55,0x66,0x77,
                                 0x88,0x99,0xaa,0xbb,0xcc,0xdd,0xee,0xff};
    const unsigned char C[16] = {0x69,0xc4,0xe0,0xd8,0x6a,0x7b,0x04,0x30,
                                 0xd8,0xcd,0xb7,0x80,0x70,0xb4,0xc5,0x5a};
    for (int i = 0; i < 16; i++) key[i] = K[i];
    const int N = 64;
    for (int b = 0; b < N; b++) {
        for (int i = 0; i < 16; i++) {
            unsigned v;
            if (b == 0) v = P[i];
            else        v = (unsigned)((P[i] + b) & 0xff);
            in[b].b[i] = (byte_t)v;
        }
    }

    aes_step(in, out, key, N);

    int bad = 0;
    for (int i = 0; i < 16; i++)
        if ((unsigned)out[0].b[i] != C[i]) bad++;
    printf("block0 =");
    for (int i = 0; i < 16; i++) printf(" %02x", (unsigned)out[0].b[i]);
    printf("\nexpect =");
    for (int i = 0; i < 16; i++) printf(" %02x", C[i]);
    // Order-sensitive checksum over every output block, so the two
    // implementations can be compared to each other in CBC mode, where block 0
    // alone does not exercise the chaining.
    unsigned sum = 0;
    for (int b = 0; b < N; b++)
        for (int i = 0; i < 16; i++)
            sum = sum * 16777619u + (unsigned)out[b].b[i];
    printf("\nblocks %d  all_block_checksum %08x\n", N, sum);
    if (bad == 0) { printf("AES PASS (FIPS-197 C.1)\n"); return 0; }
    printf("AES FAIL (%d bytes differ)\n", bad);
    return 1;
}
