/*
 * bm_runtime.c -- minimal runtime for the riscv-tests benchmarks.
 *
 * Replaces riscv-tests' common/syscalls.c, which drives a 16550 UART at
 * 0x10000000 and, failing that, falls back to HTIF syscalls that spin waiting
 * for a fromhost acknowledgement. Neither is available here, and printed output
 * is not needed: each benchmark's main() returns verify()'s result, so the exit
 * code in tohost is the pass/fail signal.
 *
 * setStats() still captures mcycle/minstret, but into globals the host reads
 * back over JTAG instead of printing them. That gives a per-benchmark
 * instruction count for free, which is the figure worth comparing between the
 * two cores -- cycles alone are not comparable, cycles per retired instruction
 * are.
 */
#include <stdint.h>
#include <stddef.h>

/* --- tohost / fromhost, pinned into .tohost (see link.ld) ---
   aligned(64) puts tohost at 0x80001000 and fromhost at 0x80001040, the
   addresses both cores hard-code. */
volatile uint64_t tohost   __attribute__((section(".tohost"), aligned(64)));
volatile uint64_t fromhost __attribute__((section(".tohost"), aligned(64)));

/* --- Counters captured by setStats() ---
   Read back over JTAG after the run. Initialised (not left in .bss) so a fault
   before the bss-zeroing loop finishes still leaves readable values. */
volatile uint32_t bm_cycles  = 0xFFFFFFFFu;   /* mcycle   delta across the region */
volatile uint32_t bm_instret = 0xFFFFFFFFu;   /* minstret delta across the region */

/* Whole-program retired count, latched at exit.
 *
 * bm_instret above covers ONLY the setStats(1)..setStats(0) kernel, but the
 * external hardware cycle counter runs from the first instruction fetch to the
 * tohost write -- the whole program, including startup and verify(). Dividing
 * one by the other mixes two different scopes and does not give CPI: on the
 * 2026-08-21 hardware run that made memcpy look like 5.30 CPI, when in truth
 * most of its runtime is the untimed verify() pass over 4000 elements.
 *
 * This is the denominator that matches the hardware counter. Keep both: the
 * kernel figure is the one to quote for the algorithm, the total is the one
 * that divides into measured cycles. */
volatile uint32_t bm_instret_total = 0xFFFFFFFFu;

/* Written by the _trap handler in crt0.S. */
volatile uint32_t trap_mcause = 0xFFFFFFFFu;
volatile uint32_t trap_mepc   = 0xFFFFFFFFu;

static uint32_t start_cycles, start_instret;

static inline uint32_t read_mcycle(void)
{
    uint32_t v;
    __asm__ volatile("csrr %0, mcycle" : "=r"(v));
    return v;
}

static inline uint32_t read_minstret(void)
{
    uint32_t v;
    __asm__ volatile("csrr %0, minstret" : "=r"(v));
    return v;
}

/* Called by every benchmark as setStats(1) ... setStats(0) around the timed
   region. On the HLS core mcycle counts modeled pipeline ticks rather than
   real clocks, so bm_cycles is only meaningful there as a relative figure --
   the real cycle count comes from the external hardware counter. minstret is
   exact on both. */
void
setStats(int enable)
{
    if (enable)
    {
        start_cycles  = read_mcycle();
        start_instret = read_minstret();
    }
    else
    {
        bm_cycles  = read_mcycle()   - start_cycles;
        bm_instret = read_minstret() - start_instret;
    }
}

/* Terminate the run. crt0 passes main()'s return value: 0 = all outputs
   matched, otherwise the 1-based index of the first mismatch. */
void __attribute__((noreturn))
bm_exit(int code)
{
    /* Latch the whole-program retired count before signalling completion, so
       it covers the same span as the external cycle counter. */
    bm_instret_total = read_minstret();
    tohost = ((uint64_t)(uint32_t)code << 1) | 1u;
    for (;;)
    {
        /* spin until the core halts */
    }
}

/* riscv-tests' util.h references exit() and printf() from macros that some
   benchmarks expand. Provide both so nothing pulls in newlib; printf is a
   deliberate no-op. */
void __attribute__((noreturn)) exit(int code) { bm_exit(code); }

int
printf(const char *fmt, ...)
{
    (void)fmt;
    return 0;
}

/* --- Memory routines, taken verbatim from riscv-tests benchmarks/common/
   syscalls.c (see Benchmarks/riscv-tests/LICENSE) ---
   These are not incidental: the memcpy benchmark exists specifically to measure
   this implementation, and dhrystone's workload is largely the str* functions.
   Substituting naive byte loops here would change what the benchmarks measure
   and make the numbers incomparable with any previously published run. */
void *
memcpy(void *dest, const void *src, size_t len)
{
    if ((((uintptr_t)dest | (uintptr_t)src | len) & (sizeof(uintptr_t) - 1)) == 0)
    {
        const uintptr_t *s   = src;
        uintptr_t       *d   = dest;
        uintptr_t       *end = dest + len;
        while (d + 8 < end)
        {
            uintptr_t reg[8] = {s[0], s[1], s[2], s[3], s[4], s[5], s[6], s[7]};
            d[0] = reg[0];
            d[1] = reg[1];
            d[2] = reg[2];
            d[3] = reg[3];
            d[4] = reg[4];
            d[5] = reg[5];
            d[6] = reg[6];
            d[7] = reg[7];
            d += 8;
            s += 8;
        }
        while (d < end)
            *d++ = *s++;
    }
    else
    {
        const char *s = src;
        char       *d = dest;
        while (d < (char *)(dest + len))
            *d++ = *s++;
    }
    return dest;
}

void *
memset(void *dest, int byte, size_t len)
{
    if ((((uintptr_t)dest | len) & (sizeof(uintptr_t) - 1)) == 0)
    {
        uintptr_t word = byte & 0xFF;
        word |= word << 8;
        word |= word << 16;

        uintptr_t *d = dest;
        while (d < (uintptr_t *)(dest + len))
            *d++ = word;
    }
    else
    {
        char *d = dest;
        while (d < (char *)(dest + len))
            *d++ = byte;
    }
    return dest;
}

void *
memmove(void *dst, const void *src, unsigned int n)
{
    unsigned char       *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    if (d < s)
    {
        while (n--)
            *d++ = *s++;
    }
    else
    {
        d += n;
        s += n;
        while (n--)
            *--d = *--s;
    }
    return dst;
}

int
memcmp(const void *a, const void *b, unsigned int n)
{
    const unsigned char *pa = (const unsigned char *)a;
    const unsigned char *pb = (const unsigned char *)b;
    while (n--)
    {
        if (*pa != *pb)
            return (int)*pa - (int)*pb;
        pa++;
        pb++;
    }
    return 0;
}

size_t
strlen(const char *s)
{
    const char *p = s;
    while (*p)
        p++;
    return (unsigned int)(p - s);
}

char *
strcpy(char *dst, const char *src)
{
    char *d = dst;
    while ((*d++ = *src++))
        ;
    return dst;
}

int
strcmp(const char *a, const char *b)
{
    while (*a && (*a == *b))
    {
        a++;
        b++;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}
