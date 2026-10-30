#ifndef CORE_V2_BRANCH_POLICY_H
#define CORE_V2_BRANCH_POLICY_H

#include <ap_int.h>
#include "config.h"

// ============================================================================
// Branch prediction policy (compile-time)
// ============================================================================
// Section of core.cpp (single translation unit) -- see core.cpp.
//
// PHASE 1: scaffolding only. The one policy that exists, CFG_BP_NONE, is the
// golden behaviour: the default next PC is always PC+4, and control transfers
// are resolved in ID one cycle later (control.h compute_id_redirect), killing
// the sequentially fetched instruction. No predictor state exists.
//
// PHASE 2 contract for a new policy CFG_BP_<NAME>:
//   * add `#elif CFG_BRANCH_PREDICTOR == CFG_BP_<NAME>` below and provide
//     bp_predict_next_pc() with this exact signature;
//   * any predictor state is a global (BRIEF constraint 5) declared in this
//     header under the same #elif;
//   * training happens at the ID-redirect point in core.cpp's INSTRUCTION_LOOP
//     (marked "PHASE-2 SEAM"), where the resolved outcome is known;
//   * bp_predict_next_pc() must remain `static inline` with `#pragma HLS
//     INLINE` -- it sits on the pc -> next_pc recurrence, and a function
//     boundary there adds a register to the loop-carried path (BRIEF 2);
//   * relax the static_assert in config.h for the new policy.
// The memory stage and the hazard unit must not be touched by a policy.

#if CFG_BRANCH_PREDICTOR == CFG_BP_NONE

// Golden: `ap_uint<32> next_pc = pc + 4;`  (line 1675)
// pc + 4 is a 33-bit ap_uint; assigning it to the 32-bit return truncates,
// exactly as the golden's assignment did.
static inline ap_uint<32> bp_predict_next_pc(ap_uint<32> current_pc) {
    #pragma HLS INLINE
    return current_pc + 4;
}

#else
#error "CFG_BRANCH_PREDICTOR: unknown policy (see config.h)"
#endif

#endif // CORE_V2_BRANCH_POLICY_H
