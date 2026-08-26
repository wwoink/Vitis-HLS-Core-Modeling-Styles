/* Minimal <alloca.h> for the freestanding benchmark build.
   dhrystone allocates its string buffers on the stack via alloca. */
#ifndef BM_ALLOCA_H
#define BM_ALLOCA_H
#define alloca(size) __builtin_alloca(size)
#endif
