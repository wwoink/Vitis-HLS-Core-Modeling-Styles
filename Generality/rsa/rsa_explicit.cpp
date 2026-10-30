// Private-key RSA modular exponentiation as synchronous sequential processes:
// one limb product per modeled transition.
//
// The ladder registers, the CIOS accumulator, the limb indices and the carry are
// persistent architectural state, and each transition consumes the value
// established at the previous boundary. The exponentiation does the same work;
// what changes is that a modeled transition now contains one limb product
// instead of 4*NLIMBS^2 of them, so the recurrence is one product deep and the
// single multiplier is busy every cycle instead of being time-shared across a
// schedule that has to be unrolled first.
//
// The architectural price is the familiar one: an exponent bit now takes
// 2*(2*NLIMBS^2 + 3*NLIMBS + 2) transitions instead of one.
#include "rsa_common.h"

// Phases of one Montgomery multiply.
#define PH_ZERO  0   // clear the accumulator and select this operation's operands
#define PH_MUL   1   // t[j] += a[j]*b[i] + carry
#define PH_MULC  2   // fold the carry into the high limbs, pick the reduction factor
#define PH_RED   3   // t[j-1] = t[j] + m*n[j] + carry
#define PH_REDC  4   // fold the carry, advance the outer index
#define PH_SUB   5   // u = t - n, one limb per transition
#define PH_SEL   6   // commit the result, advance to the next operation
#define PH_DONE  7

// Stages of the whole exponentiation.
#define ST_IN0   0   // R0 = R mod n
#define ST_IN1   1   // R1 = base * R mod n
#define ST_LAD   2   // the ladder, two multiplies per exponent bit
#define ST_OUT   3   // leave the Montgomery domain

void rsa_step(const limb_t base[NLIMBS],
              const limb_t modn[NLIMBS],
              const limb_t r2  [NLIMBS],
              const limb_t dexp[NLIMBS],
              limb_t       n0inv,
              limb_t       result[NLIMBS])
{
    // The modulus is a single-port memory, exactly as in the behavioral
    // description. The schedule here needs one read of it per transition, so
    // the port is never the thing that limits the initiation interval.
#pragma HLS INTERFACE bram port=modn storage_type=ram_1p
#ifdef BANK_N
#pragma HLS ARRAY_PARTITION variable=modn complete dim=1
#endif
#pragma HLS INTERFACE s_axilite port=base   bundle=control
#pragma HLS INTERFACE s_axilite port=r2     bundle=control
#pragma HLS INTERFACE s_axilite port=dexp   bundle=control
#pragma HLS INTERFACE s_axilite port=n0inv  bundle=control
#pragma HLS INTERFACE s_axilite port=result bundle=control
#pragma HLS INTERFACE s_axilite port=return bundle=control
#ifdef MULT_LIMIT
#pragma HLS ALLOCATION operation instances=mul limit=MULTS
#endif

    // ---- persistent state ----
    limb_t t  [TLIMBS];     // CIOS accumulator
    limb_t u  [NLIMBS];     // t - n, for the conditional subtraction
    limb_t rr2[NLIMBS], dd[NLIMBS], bb[NLIMBS], one[NLIMBS];
    limb_t R0 [NLIMBS], R1 [NLIMBS], PP[NLIMBS], res[NLIMBS];
    limb_t opa[NLIMBS], opb[NLIMBS];
#pragma HLS ARRAY_PARTITION variable=t   complete
#pragma HLS ARRAY_PARTITION variable=u   complete
#pragma HLS ARRAY_PARTITION variable=rr2 complete
#pragma HLS ARRAY_PARTITION variable=dd  complete
#pragma HLS ARRAY_PARTITION variable=bb  complete
#pragma HLS ARRAY_PARTITION variable=one complete
#pragma HLS ARRAY_PARTITION variable=R0  complete
#pragma HLS ARRAY_PARTITION variable=R1  complete
#pragma HLS ARRAY_PARTITION variable=PP  complete
#pragma HLS ARRAY_PARTITION variable=res complete
#pragma HLS ARRAY_PARTITION variable=opa complete
#pragma HLS ARRAY_PARTITION variable=opb complete

    limb_t     n0     = n0inv;
    limb_t     mfac   = 0;
    dlimb_t    C      = 0;
    ap_uint<1> borrow = 0;
    ap_uint<1> half   = 0;      // which of the exponent bit's two multiplies
    ap_uint<1> bitval = 0;      // the exponent bit being processed
    ap_uint<3> ph     = PH_ZERO;
    ap_uint<3> stage  = ST_IN0;
    int        i_out  = 0;      // CIOS outer index
    int        j_in   = 0;      // CIOS inner index
    int        ebit   = 0;      // exponent bit position

LOAD:
    for (int j = 0; j < NLIMBS; j++) {
#pragma HLS PIPELINE II=1
        rr2[j] = r2[j];
        dd[j]  = dexp[j];
        bb[j]  = base[j];
        one[j] = (j == 0) ? (limb_t)1 : (limb_t)0;
        R0[j]  = 0;
        R1[j]  = 0;
        PP[j]  = 0;
        u[j]   = 0;
        res[j] = 0;
        opa[j] = 0;
        opb[j] = 0;
    }
    for (int k = 0; k < TLIMBS; k++) {
#pragma HLS UNROLL
        t[k] = 0;
    }

STEP_LOOP:
    for (int c = 0; c < MAX_STEPS; c++) {
#pragma HLS PIPELINE II=1
        if (ph == PH_DONE) continue;

        if (ph == PH_ZERO) {
            for (int k = 0; k < TLIMBS; k++) {
#pragma HLS UNROLL
                t[k] = 0;
            }
            i_out = 0;
            j_in  = 0;
            C     = 0;

            // Select this operation's operands from committed state. Doing it
            // here rather than at the end of the previous operation keeps every
            // read one transition behind the write that produced it.
            if (stage == ST_IN0) {
                for (int j = 0; j < NLIMBS; j++) {
#pragma HLS UNROLL
                    opa[j] = one[j];
                    opb[j] = rr2[j];
                }
            } else if (stage == ST_IN1) {
                for (int j = 0; j < NLIMBS; j++) {
#pragma HLS UNROLL
                    opa[j] = bb[j];
                    opb[j] = rr2[j];
                }
            } else if (stage == ST_LAD) {
                if (half == 0) {
                    ap_uint<1> b = (ap_uint<1>)
                        ((dd[ebit / LIMB_BITS] >> (ebit % LIMB_BITS)) & 1);
                    bitval = b;
                    // Conditional swap: the multiply takes both registers, the
                    // squaring takes the one the bit selected.
                    for (int j = 0; j < NLIMBS; j++) {
#pragma HLS UNROLL
                        opa[j] = b ? R1[j] : R0[j];
                        opb[j] = b ? R0[j] : R1[j];
                    }
                } else {
                    for (int j = 0; j < NLIMBS; j++) {
#pragma HLS UNROLL
                        limb_t a = bitval ? R1[j] : R0[j];
                        opa[j] = a;
                        opb[j] = a;
                    }
                }
            } else {
                for (int j = 0; j < NLIMBS; j++) {
#pragma HLS UNROLL
                    opa[j] = R0[j];
                    opb[j] = one[j];
                }
            }
            ph = PH_MUL;

        } else if (ph == PH_MUL) {
            dlimb_t p = (dlimb_t)opa[j_in] * (dlimb_t)opb[i_out]
                      + (dlimb_t)t[j_in] + C;
            t[j_in] = (limb_t)p;
            C       = p >> LIMB_BITS;
            if (j_in == NLIMBS - 1) ph = PH_MULC;
            else                    j_in = j_in + 1;

        } else if (ph == PH_MULC) {
            dlimb_t q     = (dlimb_t)t[NLIMBS] + C;
            t[NLIMBS]     = (limb_t)q;
            t[NLIMBS + 1] = (limb_t)(q >> LIMB_BITS);
            mfac          = (limb_t)((dlimb_t)t[0] * (dlimb_t)n0);
            C             = 0;
            j_in          = 0;
            ph            = PH_RED;

        } else if (ph == PH_RED) {
            dlimb_t p = (dlimb_t)mfac * (dlimb_t)modn[j_in]
                      + (dlimb_t)t[j_in] + C;
            if (j_in != 0) t[j_in - 1] = (limb_t)p;   // the j == 0 limb is zero
            C = p >> LIMB_BITS;
            if (j_in == NLIMBS - 1) ph = PH_REDC;
            else                    j_in = j_in + 1;

        } else if (ph == PH_REDC) {
            dlimb_t q     = (dlimb_t)t[NLIMBS] + C;
            t[NLIMBS - 1] = (limb_t)q;
            t[NLIMBS]     = (limb_t)((dlimb_t)t[NLIMBS + 1] + (q >> LIMB_BITS));
            if (i_out == NLIMBS - 1) {
                ph     = PH_SUB;
                j_in   = 0;
                borrow = 0;
            } else {
                i_out = i_out + 1;
                j_in  = 0;
                C     = 0;
                ph    = PH_MUL;
            }

        } else if (ph == PH_SUB) {
            limb_t  nj = modn[j_in];
            dlimb_t s  = (dlimb_t)t[j_in] - (dlimb_t)nj - (dlimb_t)borrow;
            u[j_in]    = (limb_t)s;
            borrow     = ((dlimb_t)t[j_in]
                          < (dlimb_t)nj + (dlimb_t)borrow) ? 1 : 0;
            if (j_in == NLIMBS - 1) ph = PH_SEL;
            else                    j_in = j_in + 1;

        } else {    // PH_SEL
            // A set high limb means the value already exceeds the modulus;
            // otherwise the subtraction only applies if it did not borrow out.
            bool ge = (t[NLIMBS] != 0) || (borrow == 0);

            if (stage == ST_IN0) {
                for (int j = 0; j < NLIMBS; j++) {
#pragma HLS UNROLL
                    R0[j] = ge ? u[j] : t[j];
                }
                stage = ST_IN1;
                ph    = PH_ZERO;

            } else if (stage == ST_IN1) {
                for (int j = 0; j < NLIMBS; j++) {
#pragma HLS UNROLL
                    R1[j] = ge ? u[j] : t[j];
                }
                stage = ST_LAD;
                ebit  = KEY_BITS - 1;
                half  = 0;
                ph    = PH_ZERO;

            } else if (stage == ST_LAD) {
                if (half == 0) {
                    for (int j = 0; j < NLIMBS; j++) {
#pragma HLS UNROLL
                        PP[j] = ge ? u[j] : t[j];
                    }
                    half = 1;
                    ph   = PH_ZERO;
                } else {
                    // Swap back: the bit decides which of the product and the
                    // square becomes which ladder register.
                    for (int j = 0; j < NLIMBS; j++) {
#pragma HLS UNROLL
                        limb_t qv = ge ? u[j] : t[j];
                        R0[j] = bitval ? PP[j] : qv;
                        R1[j] = bitval ? qv    : PP[j];
                    }
                    if (ebit == 0) {
                        stage = ST_OUT;
                    } else {
                        ebit = ebit - 1;
                        half = 0;
                    }
                    ph = PH_ZERO;
                }

            } else {
                for (int j = 0; j < NLIMBS; j++) {
#pragma HLS UNROLL
                    res[j] = ge ? u[j] : t[j];
                }
                ph = PH_DONE;
            }
        }
    }

STORE:
    for (int j = 0; j < NLIMBS; j++) {
#pragma HLS PIPELINE II=1
        result[j] = res[j];
    }
}
