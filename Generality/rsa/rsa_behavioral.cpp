// Behavioral description of private-key RSA modular exponentiation.
//
// This is the way the exponentiation is naturally written: one exponent bit is
// consumed per loop iteration, and the two Montgomery multiplications that bit
// requires are written as nested loops inside that same iteration. The
// description is correct and readable, and it is what a software model of the
// ladder looks like.
//
// The cost is that one modeled iteration now contains 2*NLIMBS^2 reads of the
// modulus, which is a single-port memory, so the schedule for an iteration has
// to queue all of them before the next bit can start.
//
// The modulus is the only operand held in a memory. Everything else is a local
// register bank, so the initiation interval this description achieves is
// attributable to one named resource rather than to the description as a whole.
#include "rsa_common.h"

// One Montgomery multiply, CIOS form: out = a * b * R^-1 mod n.
// Inlined so that n[] resolves to the modulus port itself rather than to a
// private copy, and so any operator allocation limit applies design-wide.
static void montmul(const limb_t a[NLIMBS], const limb_t b[NLIMBS],
                    const limb_t n[NLIMBS], limb_t n0inv,
                    limb_t out[NLIMBS])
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
        limb_t  bi = b[i];
        dlimb_t C  = 0;

        // t += a * b[i]
    MULPASS:
        for (int j = 0; j < NLIMBS; j++) {
#pragma HLS UNROLL
            dlimb_t p = (dlimb_t)a[j] * (dlimb_t)bi + (dlimb_t)t[j] + C;
            t[j] = (limb_t)p;
            C    = p >> LIMB_BITS;
        }
        {
            dlimb_t q     = (dlimb_t)t[NLIMBS] + C;
            t[NLIMBS]     = (limb_t)q;
            t[NLIMBS + 1] = (limb_t)(q >> LIMB_BITS);
        }

        // t = (t + m*n) / 2^LIMB_BITS, where m makes the low limb vanish.
        // This pass is where the modulus port is read NLIMBS times.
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
        limb_t  nj = n[j];
        dlimb_t s  = (dlimb_t)t[j] - (dlimb_t)nj - (dlimb_t)borrow;
        u[j] = (limb_t)s;
        borrow = ((dlimb_t)t[j] < (dlimb_t)nj + (dlimb_t)borrow) ? 1 : 0;
    }
    // A set high limb means the value already exceeds the modulus; otherwise the
    // subtraction only applies if it did not borrow out.
    bool ge = (t[NLIMBS] != 0) || (borrow == 0);
SELECT:
    for (int j = 0; j < NLIMBS; j++) {
#pragma HLS UNROLL
        out[j] = ge ? u[j] : t[j];
    }
}

void rsa_step(const limb_t base[NLIMBS],
              const limb_t modn[NLIMBS],
              const limb_t r2  [NLIMBS],
              const limb_t dexp[NLIMBS],
              limb_t       n0inv,
              limb_t       result[NLIMBS])
{
    // The modulus is a single-port memory. This is the one hard structural
    // limit in the design: unlike an operator allocation, the tool cannot
    // satisfy an II constraint by replicating it.
#pragma HLS INTERFACE bram port=modn storage_type=ram_1p
#ifdef BANK_N
    // Relaxation: give the modulus one port per limb. The reads no longer
    // queue, so the tool is free to collapse them in parallel. This is the
    // WIDE_MEM experiment from the cache study.
#pragma HLS ARRAY_PARTITION variable=modn complete dim=1
#endif
#pragma HLS INTERFACE s_axilite port=base   bundle=control
#pragma HLS INTERFACE s_axilite port=r2     bundle=control
#pragma HLS INTERFACE s_axilite port=dexp   bundle=control
#pragma HLS INTERFACE s_axilite port=n0inv  bundle=control
#pragma HLS INTERFACE s_axilite port=result bundle=control
#pragma HLS INTERFACE s_axilite port=return bundle=control
#ifdef MULT_LIMIT
    // Recorded for the report: this constraint is not honored when II=1 is
    // also requested. The tool meets the II and replicates the multiplier.
#pragma HLS ALLOCATION operation instances=mul limit=MULTS
#endif

    limb_t rr2[NLIMBS], dd[NLIMBS], bb[NLIMBS];
    limb_t one[NLIMBS], R0[NLIMBS], R1[NLIMBS];
#pragma HLS ARRAY_PARTITION variable=rr2 complete
#pragma HLS ARRAY_PARTITION variable=dd  complete
#pragma HLS ARRAY_PARTITION variable=bb  complete
#pragma HLS ARRAY_PARTITION variable=one complete
#pragma HLS ARRAY_PARTITION variable=R0  complete
#pragma HLS ARRAY_PARTITION variable=R1  complete

LOAD:
    for (int j = 0; j < NLIMBS; j++) {
#pragma HLS PIPELINE II=1
        rr2[j] = r2[j];
        dd[j]  = dexp[j];
        bb[j]  = base[j];
        one[j] = (j == 0) ? (limb_t)1 : (limb_t)0;
    }

    // Enter the Montgomery domain: R0 = R mod n, R1 = base * R mod n.
    montmul(one, rr2, modn, n0inv, R0);
    montmul(bb,  rr2, modn, n0inv, R1);

    // Montgomery ladder, most significant exponent bit first. Both branches do
    // one multiply and one squaring, so the work per bit does not depend on the
    // exponent. The branch is expressed as a conditional swap of the two ladder
    // registers rather than as control flow.
EXP_LOOP:
    for (int i = KEY_BITS - 1; i >= 0; i--) {
#pragma HLS PIPELINE II=1
        ap_uint<1> bit = (ap_uint<1>)((dd[i / LIMB_BITS] >> (i % LIMB_BITS)) & 1);

        limb_t A[NLIMBS], B[NLIMBS], P[NLIMBS], Q[NLIMBS];
#pragma HLS ARRAY_PARTITION variable=A complete
#pragma HLS ARRAY_PARTITION variable=B complete
#pragma HLS ARRAY_PARTITION variable=P complete
#pragma HLS ARRAY_PARTITION variable=Q complete
        for (int j = 0; j < NLIMBS; j++) {
#pragma HLS UNROLL
            A[j] = bit ? R1[j] : R0[j];
            B[j] = bit ? R0[j] : R1[j];
        }

        montmul(A, B, modn, n0inv, P);
        montmul(A, A, modn, n0inv, Q);

        for (int j = 0; j < NLIMBS; j++) {
#pragma HLS UNROLL
            R0[j] = bit ? P[j] : Q[j];
            R1[j] = bit ? Q[j] : P[j];
        }
    }

    // Leave the Montgomery domain.
    limb_t res[NLIMBS];
#pragma HLS ARRAY_PARTITION variable=res complete
    montmul(R0, one, modn, n0inv, res);

STORE:
    for (int j = 0; j < NLIMBS; j++) {
#pragma HLS PIPELINE II=1
        result[j] = res[j];
    }
}
