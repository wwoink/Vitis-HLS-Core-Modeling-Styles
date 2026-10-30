/*
CoreMark port for the Pipelined HLS RISC-V softcore (rv32i, bare-metal).

Derived from the EEMBC barebones port (Apache-2.0, see LICENSE.md).
Timing uses the rdcycle CSR; console output is captured into an in-RAM
buffer (see htif.c) because the core's HTIF emulation does not stream
SYS_write through to a host console.
*/
#ifndef CORE_PORTME_H
#define CORE_PORTME_H

/************************/
/* Data types and settings */
/************************/

/* No FPU on this rv32i core, but CoreMark only uses floating point for the
   final score reporting (time_in_secs / CoreMark-per-MHz), never inside the
   timed loop. libgcc soft-double handles that, so we keep HAS_FLOAT=1 to get
   a proper "CoreMark 1.0 : x.xx" line in the captured output. */
#ifndef HAS_FLOAT
#define HAS_FLOAT 1
#endif

/* No <time.h> / clock(); we read the cycle counter directly. */
#ifndef HAS_TIME_H
#define HAS_TIME_H 0
#endif
#ifndef USE_CLOCK
#define USE_CLOCK 0
#endif

/* No newlib stdio / printf — CoreMark uses the bundled ee_printf instead. */
#ifndef HAS_STDIO
#define HAS_STDIO 0
#endif
#ifndef HAS_PRINTF
#define HAS_PRINTF 0
#endif

/* Core clock used to convert cycles -> seconds for the reported score.
   The default (100 MHz) matches the KCU116 design; override from the build
   with -DCORE_CLOCK_HZ=<freq> if your synthesized clock differs. The reported
   CoreMark/MHz is independent of this value (it cancels out), but the absolute
   "Iterations/Sec" line depends on it. */
#ifndef CORE_CLOCK_HZ
#define CORE_CLOCK_HZ 100000000UL
#endif
#define CLOCKS_PER_SEC CORE_CLOCK_HZ

#ifndef COMPILER_VERSION
#ifdef __GNUC__
#define COMPILER_VERSION "GCC" __VERSION__
#else
#define COMPILER_VERSION "Please put compiler version here (e.g. gcc 4.1)"
#endif
#endif
#ifndef COMPILER_FLAGS
#define COMPILER_FLAGS FLAGS_STR
#endif
#ifndef MEM_LOCATION
#define MEM_LOCATION "STACK"
#endif

/* Data Types (must match a 32-bit ILP32 target). */
typedef signed short   ee_s16;
typedef unsigned short ee_u16;
typedef signed int     ee_s32;
typedef double         ee_f32;
typedef unsigned char  ee_u8;
typedef unsigned int   ee_u32;
typedef ee_u32         ee_ptr_int;
typedef unsigned int   ee_size_t;
#define NULL ((void *)0)

#define align_mem(x) (void *)(4 + (((ee_ptr_int)(x)-1) & ~3))

/* Timing return type — cycle counts fit in 32 bits for the iteration counts
   we run here; widen to 64 only if you push iterations very high. */
#define CORETIMETYPE ee_u32
typedef ee_u32 CORE_TICKS;

/* Seeds are taken from compile-time volatiles, and ITERATIONS is fixed at
   build time (so there is no slow auto-calibration loop in simulation). */
#ifndef SEED_METHOD
#define SEED_METHOD SEED_VOLATILE
#endif

/* Data block lives on the stack (no malloc on this bare-metal target). */
#ifndef MEM_METHOD
#define MEM_METHOD MEM_STACK
#endif

/* Single context. */
#ifndef MULTITHREAD
#define MULTITHREAD 1
#define USE_PTHREAD 0
#define USE_FORK    0
#define USE_SOCKET  0
#endif

/* main() gets no argc/argv from crt0. */
#ifndef MAIN_HAS_NOARGC
#define MAIN_HAS_NOARGC 1
#endif

#ifndef MAIN_HAS_NORETURN
#define MAIN_HAS_NORETURN 0
#endif

extern ee_u32 default_num_contexts;

typedef struct CORE_PORTABLE_S
{
    ee_u8 portable_id;
} core_portable;

void portable_init(core_portable *p, int *argc, char *argv[]);
void portable_fini(core_portable *p);

#if !defined(PROFILE_RUN) && !defined(PERFORMANCE_RUN) \
    && !defined(VALIDATION_RUN)
#if (TOTAL_DATA_SIZE == 1200)
#define PROFILE_RUN 1
#elif (TOTAL_DATA_SIZE == 2000)
#define PERFORMANCE_RUN 1
#else
#define VALIDATION_RUN 1
#endif
#endif

int ee_printf(const char *fmt, ...);

#endif /* CORE_PORTME_H */
