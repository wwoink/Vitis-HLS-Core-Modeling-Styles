// Behavioral description of private-key RSA modular exponentiation, with the
// big-integer state in a single-port working memory.
//
// This is the same natural description as rsa_behavioral.cpp -- one exponent bit
// per loop iteration, with both Montgomery multiplications written as nested
// loops inside that iteration -- but the operands are stored the way a real
// wide-operand datapath stores them, in one memory behind one port.
//
// That one change is the whole experiment. The iteration now contains
// 2*(NLIMBS^2 + 2*NLIMBS) accesses to a resource that can serve one per cycle,
// and the ladder state is rewritten every bit, so the tool cannot hoist it out
// of the loop. The reads have to queue, and the initiation interval the
// description achieves grows with the square of the operand length.
#include "rsa_common.h"

// One Montgomery multiply, CIOS form, reading slots sa and sb of the working
// memory and writing slot sdst. Every read of sa and sb happens before the
// write-back, so writing in place over an operand slot is safe.
static void montmul_slots(limb_t W[WMEM], int sa, int sb, int sdst,
                          const limb_t n[NLIMBS], limb_t n0inv)
{
#pragma HLS INLINE
    limb_t t[TLIMBS];
#pragma HLS ARRAY_PARTITION variable=t complete
    for (int k = 0; k < TLIMBS; k++) {
#pragma HLS UNROLL
        t[k] = 0;
    }

OUTER:
    for (int i = 0; i < NLIMBS; i++) {
#pragma HLS UNROLL
        limb_t  bi = W[sb * NLIMBS + i];
        dlimb_t C  = 0;

        // t += a * b[i] -- NLIMBS reads of the working memory per outer pass
    MULPASS:
        for (int j = 0; j < NLIMBS; j++) {
#pragma HLS UNROLL
            dlimb_t p = (dlimb_t)W[sa * NLIMBS + j] * (dlimb_t)bi
                      + (dlimb_t)t[j] + C;
            t[j] = (limb_t)p;
            C    = p >> LIMB_BITS;
        }
        {
            dlimb_t q     = (dlimb_t)t[NLIMBS] + C;
            t[NLIMBS]     = (limb_t)q;
            t[NLIMBS + 1] = (limb_t)(q >> LIMB_BITS);
        }

        // t = (t + m*n) / 2^LIMB_BITS, where m makes the low limb vanish.
        // The modulus is a local register bank, so this pass does not touch the
        // working memory and the measurement stays attributable to one resource.
        limb_t m = (limb_t)((dlimb_t)t[0] * (dlimb_t)n0inv);
        C = 0;
    REDPASS:
        for (int j = 0; j < NLIMBS; j++) {
#pragma HLS UNROLL
            dlimb_t p = (dlimb_t)m * (dlimb_t)n[j] + (dlimb_t)t[j] + C;
            if (j != 0) t[j - 1] = (limb_t)p;   // the j == 0 limb is zero
            C = p >> LIMB_BITS;
        }
        {
            dlimb_t q     = (dlimb_t)t[NLIMBS] + C;
            t[NLIMBS - 1] = (limb_t)q;
            t[NLIMBS]     = (limb_t)((dlimb_t)t[NLIMBS + 1] + (q >> LIMB_BITS));
        }
    }

    // The CIOS result is below 2n, so at most one subtraction is needed.
    limb_t u[NLIMBS];
#pragma HLS ARRAY_PARTITION variable=u complete
    ap_uint<1> borrow = 0;
SUBTRACT:
    for (int j = 0; j < NLIMBS; j++) {
#pragma HLS UNROLL
        dlimb_t s = (dlimb_t)t[j] - (dlimb_t)n[j] - (dlimb_t)borrow;
        u[j] = (limb_t)s;
        borrow = ((dlimb_t)t[j] < (dlimb_t)n[j] + (dlimb_t)borrow) ? 1 : 0;
    }
    bool ge = (t[NLIMBS] != 0) || (borrow == 0);

WRITEBACK:
    for (int j = 0; j < NLIMBS; j++) {
#pragma HLS UNROLL
        W[sdst * NLIMBS + j] = ge ? u[j] : t[j];
    }
}

void rsa_step(const limb_t base[NLIMBS],
              const limb_t modn[NLIMBS],
              const limb_t r2  [NLIMBS],
              const limb_t dexp[NLIMBS],
              limb_t       n0inv,
              limb_t       result[NLIMBS],
              limb_t       W[WMEM])
{
    // The working memory is an external single-port block RAM. It has to be a
    // port rather than a local array: asked for II=1 on a loop, Vitis infers
    // complete partitioning of any local array the loop touches and dissolves
    // the memory into registers, so a locally declared store cannot express
    // the structural limit at all. An interface port it cannot partition away.
#pragma HLS INTERFACE bram port=W storage_type=ram_1p
#ifdef BANK_W
    // Relaxation: one port per limb. The accesses no longer queue, so the tool
    // is free to collapse them in parallel. This is the WIDE_MEM experiment
    // from the cache study, and the rule says it should reverse the comparison.
#pragma HLS ARRAY_PARTITION variable=W complete dim=1
#endif
#pragma HLS INTERFACE s_axilite port=base   bundle=control
#pragma HLS INTERFACE s_axilite port=modn   bundle=control
#pragma HLS INTERFACE s_axilite port=r2     bundle=control
#pragma HLS INTERFACE s_axilite port=dexp   bundle=control
#pragma HLS INTERFACE s_axilite port=n0inv  bundle=control
#pragma HLS INTERFACE s_axilite port=result bundle=control
#pragma HLS INTERFACE s_axilite port=return bundle=control

    limb_t nn[NLIMBS], dd[NLIMBS];
#pragma HLS ARRAY_PARTITION variable=nn complete
#pragma HLS ARRAY_PARTITION variable=dd complete

LOAD:
    for (int j = 0; j < NLIMBS; j++) {
#pragma HLS PIPELINE II=1
        nn[j] = modn[j];
        dd[j] = dexp[j];
        W[S_R2   * NLIMBS + j] = r2[j];
        W[S_BASE * NLIMBS + j] = base[j];
        W[S_ONE  * NLIMBS + j] = (j == 0) ? (limb_t)1 : (limb_t)0;
        W[S_R0   * NLIMBS + j] = 0;
        W[S_R1   * NLIMBS + j] = 0;
    }

    // Enter the Montgomery domain: R0 = R mod n, R1 = base * R mod n.
    montmul_slots(W, S_ONE,  S_R2, S_R0, nn, n0inv);
    montmul_slots(W, S_BASE, S_R2, S_R1, nn, n0inv);

    // Montgomery ladder, most significant exponent bit first. The conditional
    // swap is expressed as slot selection rather than as a copy, so the bit
    // costs nothing but a different pair of addresses.
EXP_LOOP:
    for (int i = KEY_BITS - 1; i >= 0; i--) {
#pragma HLS PIPELINE II=1
        ap_uint<1> bit = (ap_uint<1>)((dd[i / LIMB_BITS] >> (i % LIMB_BITS)) & 1);
        int sa  = bit ? S_R1 : S_R0;
        int sb  = bit ? S_R0 : S_R1;
        int sd0 = bit ? S_R0 : S_R1;

        montmul_slots(W, sa, sb, sd0, nn, n0inv);   // the product
        montmul_slots(W, sa, sa, sa,  nn, n0inv);   // the squaring
    }

    // Leave the Montgomery domain.
    montmul_slots(W, S_R0, S_ONE, S_R0, nn, n0inv);

STORE:
    for (int j = 0; j < NLIMBS; j++) {
#pragma HLS PIPELINE II=1
        result[j] = W[S_R0 * NLIMBS + j];
    }
}
