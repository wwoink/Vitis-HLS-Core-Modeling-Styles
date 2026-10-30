/*
HTIF / console runtime for the Pipelined HLS RISC-V softcore.

This core's C-simulation / co-sim HTIF emulation (see core.cpp) only does two
things with the tohost word at 0x80001000:
  * an ODD write  -> stop the core; exit code = value >> 1
  * an EVEN write -> acknowledged by writing 1 to fromhost (0x80001040)
It does NOT interpret the syscall block an even write points to, so console
output cannot be streamed through HTIF. Instead, ee_printf() output is captured
into coremark_console[] here, and the testbench reads it back from memory after
the run via ElfFile::get_symbol_addr("coremark_console").
*/
#include <stdint.h>

/* --- tohost / fromhost, pinned into the .tohost section (see link.ld). ---
   aligned(64) puts tohost at 0x80001000 and fromhost at 0x80001040, matching
   the addresses the core hard-codes. */
volatile uint64_t tohost __attribute__((section(".tohost"), aligned(64)));
volatile uint64_t fromhost __attribute__((section(".tohost"), aligned(64)));

/* --- Captured console ---
   Symbols are read back by the testbench. coremark_console_len is the number
   of valid bytes; the buffer is NUL-terminated as a convenience. */
#define COREMARK_CONSOLE_SIZE 8192
volatile char         coremark_console[COREMARK_CONSOLE_SIZE];
volatile unsigned int coremark_console_len = 0;

/* --- Trap record ---
   Written by the _trap handler in crt0.S before it ends the run with exit code
   255. Initialised (not left in .bss) so a fault taken before the bss-zeroing
   loop finishes still leaves readable values. run_coremark*.tcl prints these
   when the exit code is 255. */
volatile unsigned int trap_mcause = 0xFFFFFFFFu;
volatile unsigned int trap_mepc   = 0xFFFFFFFFu;

void
coremark_putchar(char c)
{
    unsigned int i = coremark_console_len;
    if (i < (COREMARK_CONSOLE_SIZE - 1))
    {
        coremark_console[i]     = c;
        coremark_console[i + 1] = '\0';
        coremark_console_len    = i + 1;
    }
}

/* --- Freestanding libc helpers ---
   We link -nostdlib, but the compiler is still permitted to emit calls to
   memcpy/memset/memmove/memcmp (e.g. for struct copies or array init). Provide
   minimal implementations so those references resolve. */
void *
memcpy(void *dst, const void *src, unsigned int n)
{
    unsigned char       *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    while (n--)
        *d++ = *s++;
    return dst;
}

void *
memset(void *dst, int c, unsigned int n)
{
    unsigned char *d = (unsigned char *)dst;
    while (n--)
        *d++ = (unsigned char)c;
    return dst;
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

/* modf -- split x into integer (truncated toward zero) and fractional parts.
   Used only by cvt.c when formatting the %f score line; CoreMark's reported
   values are small, so the (long long) cast range is never an issue. */
double
modf(double x, double *iptr)
{
    double i = (double)(long long)x;
    *iptr    = i;
    return x - i;
}

/* Terminate the run. crt0 calls this with code 0 after main() returns.
   Writing an odd value to tohost makes the core stop; the testbench reports
   (code) = (tohost >> 1). */
void
coremark_exit(int code)
{
    tohost = ((uint64_t)(uint32_t)code << 1) | 1u;
    for (;;)
    {
        /* spin until the core halts the simulation */
    }
}
