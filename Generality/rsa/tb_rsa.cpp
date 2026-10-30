// Shared testbench. Both RSA descriptions export the same rsa_step symbol, so
// this file is linked against whichever one is under test.
//
// Correctness is checked against an encrypt-then-decrypt round trip whose
// encryption was done in Python: the design is handed enc = msg^e mod n and
// must return msg. That makes the check independent of how the ladder is
// scheduled, how Montgomery reduction is staged, and how the conditional
// subtraction is resolved -- the only thing being compared is the arithmetic
// result.
//
// The testbench also prints the iteration accounting for both descriptions, so
// the synthesis report can be checked against a prediction that was recorded
// before synthesis ran rather than after.
#include <cstdio>
#include <cstring>
#include "rsa_common.h"
#include "rsa_keys.h"

#ifdef MEM_VARIANT
// The port-bound descriptions take their working memory as an external
// single-port block RAM, so the testbench owns the storage.
void rsa_step(const limb_t base[NLIMBS],
              const limb_t modn[NLIMBS],
              const limb_t r2  [NLIMBS],
              const limb_t dexp[NLIMBS],
              limb_t       n0inv,
              limb_t       result[NLIMBS],
              limb_t       W[WMEM]);
static limb_t work[WMEM];
#else
void rsa_step(const limb_t base[NLIMBS],
              const limb_t modn[NLIMBS],
              const limb_t r2  [NLIMBS],
              const limb_t dexp[NLIMBS],
              limb_t       n0inv,
              limb_t       result[NLIMBS]);
#endif

static limb_t base  [NLIMBS];
static limb_t modn  [NLIMBS];
static limb_t r2    [NLIMBS];
static limb_t dexp  [NLIMBS];
static limb_t result[NLIMBS];
static limb_t expect[NLIMBS];

static unsigned hexval(char c)
{
    if (c >= '0' && c <= '9') return (unsigned)(c - '0');
    if (c >= 'a' && c <= 'f') return (unsigned)(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return (unsigned)(c - 'A' + 10);
    return 0;
}

// Parse a big-endian hex string into little-endian limbs.
static void hex_to_limbs(const char *h, limb_t out[NLIMBS])
{
    for (int i = 0; i < NLIMBS; i++) out[i] = 0;
    int len = (int)strlen(h);
    for (int k = 0; k < len; k++) {
        unsigned nib = hexval(h[len - 1 - k]);
        for (int b = 0; b < 4; b++) {
            if (nib & (1u << b)) {
                int bp = k * 4 + b;
                if (bp < KEY_BITS) out[bp / LIMB_BITS][bp % LIMB_BITS] = 1;
            }
        }
    }
}

static limb_t hex_to_limb(const char *h)
{
    limb_t v = 0;
    int len = (int)strlen(h);
    for (int k = 0; k < len; k++) {
        unsigned nib = hexval(h[len - 1 - k]);
        for (int b = 0; b < 4; b++) {
            if (nib & (1u << b)) {
                int bp = k * 4 + b;
                if (bp < LIMB_BITS) v[bp] = 1;
            }
        }
    }
    return v;
}

static void print_limbs(const char *label, const limb_t v[NLIMBS])
{
    printf("  %-8s ", label);
    for (int i = NLIMBS - 1; i >= 0; i--)
        printf("%0*llx", LIMB_BITS / 4, (unsigned long long)v[i]);
    printf("\n");
}

int main()
{
    hex_to_limbs(RSA_ENC, base);
    hex_to_limbs(RSA_N,   modn);
    hex_to_limbs(RSA_R2,  r2);
    hex_to_limbs(RSA_D,   dexp);
    hex_to_limbs(RSA_MSG, expect);
    limb_t n0inv = hex_to_limb(RSA_N0INV);

    for (int i = 0; i < NLIMBS; i++) result[i] = 0;

#ifdef NOLIMIT
    const int mult_limit = 0;      // 0 = unconstrained
#else
    const int mult_limit = MULTS;
#endif
    printf("RSA %d bits, %d-bit limbs, NLIMBS %d, multiplier limit %d\n",
           KEY_BITS, LIMB_BITS, NLIMBS, mult_limit);

    // ---- iteration accounting, recorded before synthesis ----
    // Each Montgomery multiply issues NLIMBS^2 products in the multiply pass,
    // NLIMBS^2 in the reduction pass, and NLIMBS reduction factors.
    const long mm_products   = 2L * NLIMBS * NLIMBS + NLIMBS;
    const long beh_per_bit   = 2L * mm_products;         // products in one iteration
    const long exp_per_bit   = 2L * MM_STEPS;            // transitions per bit
    printf("accounting: behavioral 1 iteration per exponent bit, "
           "%ld limb products inside it\n", beh_per_bit);
    if (mult_limit > 0)
        printf("accounting: behavioral predicted II with %d multiplier(s) >= %ld\n",
               mult_limit, beh_per_bit / mult_limit);
    else
        printf("accounting: behavioral II unconstrained, "
               "%ld products may collapse in parallel\n", beh_per_bit);
#ifdef MEM_VARIANT
    // The working memory serves one access per cycle. The behavioral iteration
    // makes NLIMBS^2 operand reads, NLIMBS fetches of b[i] and NLIMBS
    // write-backs per Montgomery multiply, twice per exponent bit.
    const long mem_access = (long)NLIMBS * NLIMBS + 2L * NLIMBS;
    printf("accounting: behavioral %ld working-memory accesses per exponent "
           "bit on a single port, predicted II >= %ld\n",
           2L * mem_access, 2L * mem_access);
    printf("accounting: explicit %d transitions per Montgomery multiply, "
           "%ld per exponent bit, at most 1 memory access each, II = 1 "
           "expected\n", MM_STEPS_MEM, 2L * MM_STEPS_MEM);
    printf("accounting: explicit total transitions %ld over %d multiplies\n",
           (long)N_MM * (long)MM_STEPS_MEM, N_MM);
#else
    printf("accounting: explicit %d transitions per Montgomery multiply, "
           "%ld per exponent bit, II = 1 expected\n", MM_STEPS, exp_per_bit);
    printf("accounting: explicit total transitions %ld over %d multiplies\n",
           (long)N_MM * (long)MM_STEPS, N_MM);
#endif

#ifdef MEM_VARIANT
    for (int i = 0; i < WMEM; i++) work[i] = 0;
    rsa_step(base, modn, r2, dexp, n0inv, result, work);
#else
    rsa_step(base, modn, r2, dexp, n0inv, result);
#endif

    int errors = 0;
    for (int i = 0; i < NLIMBS; i++)
        if (result[i] != expect[i]) errors++;

    if (errors) {
        printf("  MISMATCH in %d of %d limbs\n", errors, NLIMBS);
        print_limbs("expected", expect);
        print_limbs("got",      result);
        printf("RSA FAIL\n");
        return 1;
    }

    print_limbs("plaintext", result);
    printf("round trip ok: enc^d mod n == msg over all %d limbs\n", NLIMBS);
    printf("RSA PASS\n");
    return 0;
}
