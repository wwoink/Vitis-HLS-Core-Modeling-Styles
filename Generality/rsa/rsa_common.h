// Shared definitions for the RSA generality study.
//
// One private-key modular exponentiation -- m^d mod n by Montgomery ladder over
// Montgomery CIOS multiplication -- is described twice:
//   rsa_behavioral.cpp  -- the natural sequential description. One exponent bit
//                          is consumed per loop iteration, and both modular
//                          multiplications for that bit happen inside that
//                          iteration.
//   rsa_explicit.cpp    -- the same exponentiation as synchronous sequential
//                          processes. The ladder registers, the CIOS accumulator
//                          and the limb indices are persistent state, and one
//                          limb product happens per modeled transition.
//
// Both are driven by the same key material and the same ciphertext, and both
// must return the original plaintext.
//
// The scarce resource is the multiplier, limited to MULTS instances. That is
// what makes this a port-serialization experiment rather than only a recurrence
// experiment: the behavioral description's iteration contains O(NLIMBS^2) limb
// products that cannot proceed in parallel when MULTS is small, which is the
// same mechanism as the cache's single backing-store port.
#ifndef RSA_COMMON_H
#define RSA_COMMON_H

#include <ap_int.h>

#ifndef KEY_BITS
#define KEY_BITS   256
#endif
#ifndef LIMB_BITS
#define LIMB_BITS   32
#endif
// Multiplier instances the design may use. 1 is the port-bound case. Defining
// NOLIMIT instead removes the constraint entirely and lets the tool collapse
// the limb products in parallel -- the WIDE_MEM analogue from the cache study.
#ifndef MULTS
#define MULTS        1
#endif

#define NLIMBS   (KEY_BITS / LIMB_BITS)   // limbs in an operand
#define TLIMBS   (NLIMBS + 2)             // CIOS accumulator is two limbs wider

typedef ap_uint<LIMB_BITS>       limb_t;
typedef ap_uint<2 * LIMB_BITS>   dlimb_t;   // holds a*b + t + c exactly

// Transitions the explicit machine takes for one Montgomery multiply:
//   1 zeroing, then NLIMBS outer passes of (NLIMBS multiply + 1 carry fold +
//   NLIMBS reduce + 1 carry fold), then NLIMBS subtract steps and 1 select.
#define MM_STEPS   (1 + NLIMBS * (2 * NLIMBS + 2) + NLIMBS + 1)

// Montgomery multiplies in a whole exponentiation: two to enter the Montgomery
// domain, two per exponent bit (the ladder is constant-time), one to leave it.
#define N_MM       (2 * KEY_BITS + 3)

#define MAX_STEPS  (N_MM * MM_STEPS + 8)

// ---------------------------------------------------------------------------
// Port-bound variant (rsa_*_mem.cpp).
//
// All big-integer state lives in one working memory with a single port, which
// is how a real wide-operand datapath stores it: at 2048 bits two ladder
// registers alone are 4096 bits of state behind a 64-to-1 read mux. Nothing is
// ever copied between slots -- the exponent bit chooses which slot each
// Montgomery multiply reads and which it writes -- so the ladder state is
// written every bit and the tool cannot hoist it out of the loop the way it
// hoists the loop-invariant modulus.
//
// The single port is a hard structural limit: unlike an operator allocation,
// the tool cannot satisfy an initiation-interval constraint by replicating it.
// ---------------------------------------------------------------------------
#define S_R0     0
#define S_R1     1
#define S_ONE    2
#define S_R2     3
#define S_BASE   4
#define NSLOTS   5
#define WMEM     (NSLOTS * NLIMBS)

// The single port forces two extra phases per Montgomery multiply compared with
// the register-file version: the operand limb b[i] is fetched once per outer
// pass, and the result is written back one limb per transition.
#define MM_STEPS_MEM   (1 + NLIMBS * (2 * NLIMBS + 3) + NLIMBS + NLIMBS + 1)
#define MAX_STEPS_MEM  (N_MM * MM_STEPS_MEM + 8)

#endif // RSA_COMMON_H
