// Private-key RSA modular exponentiation, written the way a competent HLS user
// would write it: natural nested loops, with the pipeline pragma on the inner
// limb loops instead of on the exponent loop, and one shared Montgomery
// multiplier rather than a copy per call site.
//
// This is the strongest behavioral competitor in the study, and the one the
// comparison should actually turn on. The two other behavioral variants test
// what happens when the tool is asked for II=1 on the outer loop -- it either
// builds a wide parallel multiplier array (rsa_behavioral.cpp) or queues on a
// port it cannot partition away (rsa_behavioral_mem.cpp). Neither is what an
// experienced user would write. This one is.
//
// The question it asks is therefore the sharp one: does describing the design
// as explicit sequential transitions beat good HLS practice, or only naive HLS
// practice?
#include "rsa_common.h"

// One Montgomery multiply, CIOS form. INLINE off so that all five call sites
// share a single instance, which is the whole point of writing it this way.
static void montmul_slots(limb_t W[WMEM], int sa, int sb, int sdst,
                          const limb_t n[NLIMBS], limb_t n0inv)
{
#pragma HLS INLINE off
    limb_t t[TLIMBS];
#pragma HLS ARRAY_PARTITION variable=t complete
INIT:
    for (int k = 0; k < TLIMBS; k++) {
#pragma HLS UNROLL
        t[k] = 0;
    }

OUTER:
    for (int i = 0; i < NLIMBS; i++) {
        limb_t  bi = W[sb * NLIMBS + i];
        dlimb_t C  = 0;

        // The carry is a true loop-carried dependence through a multiply and an
        // add, so whatever II the tool achieves here is the cost of the
        // recurrence rather than of any port.
    MULPASS:
        for (int j = 0; j < NLIMBS; j++) {
#pragma HLS PIPELINE II=1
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

        limb_t m = (limb_t)((dlimb_t)t[0] * (dlimb_t)n0inv);
        C = 0;
    REDPASS:
        for (int j = 0; j < NLIMBS; j++) {
#pragma HLS PIPELINE II=1
            dlimb_t p = (dlimb_t)m * (dlimb_t)n[j] + (dlimb_t)t[j] + C;
            if (j != 0) t[j - 1] = (limb_t)p;
            C = p >> LIMB_BITS;
        }
        {
            dlimb_t q     = (dlimb_t)t[NLIMBS] + C;
            t[NLIMBS - 1] = (limb_t)q;
            t[NLIMBS]     = (limb_t)((dlimb_t)t[NLIMBS + 1] + (q >> LIMB_BITS));
        }
    }

    limb_t u[NLIMBS];
#pragma HLS ARRAY_PARTITION variable=u complete
    ap_uint<1> borrow = 0;
SUBTRACT:
    for (int j = 0; j < NLIMBS; j++) {
#pragma HLS PIPELINE II=1
        dlimb_t s = (dlimb_t)t[j] - (dlimb_t)n[j] - (dlimb_t)borrow;
        u[j] = (limb_t)s;
        borrow = ((dlimb_t)t[j] < (dlimb_t)n[j] + (dlimb_t)borrow) ? 1 : 0;
    }
    bool ge = (t[NLIMBS] != 0) || (borrow == 0);

WRITEBACK:
    for (int j = 0; j < NLIMBS; j++) {
#pragma HLS PIPELINE II=1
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
#pragma HLS INTERFACE bram port=W storage_type=ram_1p
#ifdef BANK_W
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

    montmul_slots(W, S_ONE,  S_R2, S_R0, nn, n0inv);
    montmul_slots(W, S_BASE, S_R2, S_R1, nn, n0inv);

    // No pipeline pragma here: the exponent loop is left sequential, which is
    // what makes the inner loops the thing being scheduled.
EXP_LOOP:
    for (int i = KEY_BITS - 1; i >= 0; i--) {
        ap_uint<1> bit = (ap_uint<1>)((dd[i / LIMB_BITS] >> (i % LIMB_BITS)) & 1);
        int sa  = bit ? S_R1 : S_R0;
        int sb  = bit ? S_R0 : S_R1;
        int sd0 = bit ? S_R0 : S_R1;

        montmul_slots(W, sa, sb, sd0, nn, n0inv);   // the product
        montmul_slots(W, sa, sa, sa,  nn, n0inv);   // the squaring
    }

    montmul_slots(W, S_R0, S_ONE, S_R0, nn, n0inv);

STORE:
    for (int j = 0; j < NLIMBS; j++) {
#pragma HLS PIPELINE II=1
        result[j] = W[S_R0 * NLIMBS + j];
    }
}
