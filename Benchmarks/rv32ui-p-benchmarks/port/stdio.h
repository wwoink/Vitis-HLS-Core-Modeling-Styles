/* Minimal <stdio.h>: printf is a no-op stub in bm_runtime.c. Benchmark output
   is not needed -- main() returns verify()'s result, which becomes the exit
   code in tohost. */
#ifndef BM_STDIO_H
#define BM_STDIO_H
int printf(const char *fmt, ...);
#endif
