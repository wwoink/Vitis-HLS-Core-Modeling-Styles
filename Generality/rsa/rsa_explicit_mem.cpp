// Private-key RSA modular exponentiation as synchronous sequential processes,
// with the big-integer state in a single-port working memory.
//
// The ladder slots, the CIOS accumulator, the limb indices and the carry are
// persistent architectural state, and each transition consumes the value
// established at the previous boundary. The exponentiation does the same work
// as rsa_behavioral_mem.cpp; what changes is that a modeled transition now
// contains at most one access to the working memory, so the port that forces
// the behavioral description to queue is never the thing that limits this one.
//
// The architectural price is the familiar one: an exponent bit now takes
// 2*(2*NLIMBS^2 + 5*NLIMBS + 2) transitions instead of one.
#include "rsa_common.h"

// Phases of one Montgomery multiply. At most one working-memory access happens
// in any of them: FETCHB and MUL each read one limb, WRITE writes one limb, and
// the rest touch only registers.
#define PH_ZERO    0   // clear the accumulator, select this operation's slots
#define PH_FETCHB  1   // latch b[i] for the whole inner pass
#define PH_MUL     2   // t[j] += a[j]*b[i] + carry
#define PH_MULC    3   // fold the carry, pick the reduction factor
#define PH_RED     4   // t[j-1] = t[j] + m*n[j] + carry
#define PH_REDC    5   // fold the carry, advance the outer index
#define PH_SUB     6   // u = t - n, one limb per transition
#define PH_WRITE   7   // write the chosen result back, one limb per transition
#define PH_SEL     8   // advance to the next operation
#define PH_DONE    9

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
              limb_t       result[NLIMBS],
              limb_t       W[WMEM])
{
    // The same external single-port block RAM the behavioral description uses.
    // This schedule makes at most one access to it per transition, so the port
    // is never the thing that limits the initiation interval.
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

    // ---- persistent state ----
    limb_t t[TLIMBS];       // CIOS accumulator
    limb_t u[NLIMBS];       // t - n, for the conditional subtraction
    limb_t nn[NLIMBS], dd[NLIMBS];
#pragma HLS ARRAY_PARTITION variable=t  complete
#pragma HLS ARRAY_PARTITION variable=u  complete
#pragma HLS ARRAY_PARTITION variable=nn complete
#pragma HLS ARRAY_PARTITION variable=dd complete

    limb_t     n0     = n0inv;
    limb_t     breg   = 0;      // b[i], latched for the inner pass
    limb_t     t0lat  = 0;      // t[0], latched out of the dynamic index
    limb_t     mfac   = 0;
    dlimb_t    C      = 0;
    ap_uint<1> borrow = 0;
    ap_uint<1> ge     = 0;
    ap_uint<1> half   = 0;      // which of the exponent bit's two multiplies
    ap_uint<1> bitval = 0;
    ap_uint<4> ph     = PH_ZERO;
    ap_uint<3> stage  = ST_IN0;
    int        sa     = 0;      // operand slot a
    int        sb     = 0;      // operand slot b
    int        sdst   = 0;      // destination slot
    int        i_out  = 0;
    int        j_in   = 0;
    int        ebit   = 0;

LOAD:
    for (int j = 0; j < NLIMBS; j++) {
#pragma HLS PIPELINE II=1
        nn[j] = modn[j];
        dd[j] = dexp[j];
        u[j]  = 0;
        W[S_R2   * NLIMBS + j] = r2[j];
        W[S_BASE * NLIMBS + j] = base[j];
        W[S_ONE  * NLIMBS + j] = (j == 0) ? (limb_t)1 : (limb_t)0;
        W[S_R0   * NLIMBS + j] = 0;
        W[S_R1   * NLIMBS + j] = 0;
    }
    for (int k = 0; k < TLIMBS; k++) {
#pragma HLS UNROLL
        t[k] = 0;
    }

STEP_LOOP:
    for (int c = 0; c < MAX_STEPS_MEM; c++) {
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

            // Select this operation's slots from committed state. The exponent
            // bit chooses addresses, not data, so the conditional swap of the
            // ladder registers costs nothing.
            if (stage == ST_IN0) {
                sa = S_ONE;  sb = S_R2; sdst = S_R0;
            } else if (stage == ST_IN1) {
                sa = S_BASE; sb = S_R2; sdst = S_R1;
            } else if (stage == ST_LAD) {
                if (half == 0) {
                    ap_uint<1> b = (ap_uint<1>)
                        ((dd[ebit / LIMB_BITS] >> (ebit % LIMB_BITS)) & 1);
                    bitval = b;
                    // the product: R1 = R0*R1, or R0 = R1*R0
                    sa   = b ? S_R1 : S_R0;
                    sb   = b ? S_R0 : S_R1;
                    sdst = b ? S_R0 : S_R1;
                } else {
                    // the squaring, in place over the operand slot
                    sa   = bitval ? S_R1 : S_R0;
                    sb   = sa;
                    sdst = sa;
                }
            } else {
                sa = S_R0; sb = S_ONE; sdst = S_R0;
            }
            ph = PH_FETCHB;

        } else if (ph == PH_FETCHB) {
            breg = W[sb * NLIMBS + i_out];
            j_in = 0;
            C    = 0;
            ph   = PH_MUL;

        } else if (ph == PH_MUL) {
            dlimb_t p = (dlimb_t)W[sa * NLIMBS + j_in] * (dlimb_t)breg
                      + (dlimb_t)t[j_in] + C;
            t[j_in] = (limb_t)p;
            C       = p >> LIMB_BITS;
#ifdef EARLY_MFAC
            // The reduction factor depends only on t[0], which the multiply
            // pass writes once at j_in == 0 and never touches again. Reading it
            // back out of t[] does not work, though: j_in is a runtime value,
            // so the tool cannot prove t[j_in] is not t[0] and conservatively
            // forwards this transition's product into the mfac multiply. That
            // chain measured 9.37 ns, worse than not moving the work at all.
            //
            // Latching t[0] into its own register makes the independence
            // static. mfac then reads a register, one transition later, and the
            // reduction pass that consumes it is NLIMBS-1 transitions away.
            if (j_in == 0) t0lat = (limb_t)p;
            if (j_in == 1) mfac  = (limb_t)((dlimb_t)t0lat * (dlimb_t)n0);
#endif
            if (j_in == NLIMBS - 1) ph = PH_MULC;
            else                    j_in = j_in + 1;

        } else if (ph == PH_MULC) {
            dlimb_t q     = (dlimb_t)t[NLIMBS] + C;
            t[NLIMBS]     = (limb_t)q;
            t[NLIMBS + 1] = (limb_t)(q >> LIMB_BITS);
#ifndef EARLY_MFAC
            mfac          = (limb_t)((dlimb_t)t[0] * (dlimb_t)n0);
#endif
            C             = 0;
            j_in          = 0;
            ph            = PH_RED;

        } else if (ph == PH_RED) {
            dlimb_t p = (dlimb_t)mfac * (dlimb_t)nn[j_in]
                      + (dlimb_t)t[j_in] + C;
            if (j_in != 0) t[j_in - 1] = (limb_t)p;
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
                ph    = PH_FETCHB;
            }

        } else if (ph == PH_SUB) {
            dlimb_t s = (dlimb_t)t[j_in] - (dlimb_t)nn[j_in] - (dlimb_t)borrow;
            u[j_in]   = (limb_t)s;
            ap_uint<1> bo = ((dlimb_t)t[j_in]
                             < (dlimb_t)nn[j_in] + (dlimb_t)borrow) ? 1 : 0;
            borrow = bo;
            if (j_in == NLIMBS - 1) {
                // A set high limb means the value already exceeds the modulus;
                // otherwise the subtraction only applies if it did not borrow.
                ge   = ((t[NLIMBS] != 0) || (bo == 0)) ? 1 : 0;
                j_in = 0;
                ph   = PH_WRITE;
            } else {
                j_in = j_in + 1;
            }

        } else if (ph == PH_WRITE) {
            W[sdst * NLIMBS + j_in] = ge ? u[j_in] : t[j_in];
            if (j_in == NLIMBS - 1) ph = PH_SEL;
            else                    j_in = j_in + 1;

        } else {    // PH_SEL
            if (stage == ST_IN0) {
                stage = ST_IN1;
                ph    = PH_ZERO;
            } else if (stage == ST_IN1) {
                stage = ST_LAD;
                ebit  = KEY_BITS - 1;
                half  = 0;
                ph    = PH_ZERO;
            } else if (stage == ST_LAD) {
                if (half == 0) {
                    half = 1;
                    ph   = PH_ZERO;
                } else {
                    if (ebit == 0) {
                        stage = ST_OUT;
                    } else {
                        ebit = ebit - 1;
                        half = 0;
                    }
                    ph = PH_ZERO;
                }
            } else {
                ph = PH_DONE;
            }
        }
    }

STORE:
    for (int j = 0; j < NLIMBS; j++) {
#pragma HLS PIPELINE II=1
        result[j] = W[S_R0 * NLIMBS + j];
    }
}
