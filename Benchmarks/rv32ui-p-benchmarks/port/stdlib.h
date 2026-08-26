/* Minimal <stdlib.h> for the freestanding benchmark build. */
#ifndef BM_STDLIB_H
#define BM_STDLIB_H
#include <stddef.h>
void exit(int code) __attribute__((noreturn));
#endif
