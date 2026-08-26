/* Minimal <string.h> for the freestanding benchmark build.
   The implementations live in bm_runtime.c; this only supplies the
   declarations the riscv-tests sources expect. */
#ifndef BM_STRING_H
#define BM_STRING_H
#include <stddef.h>   /* GCC provides this even freestanding */
void *memcpy(void *dst, const void *src, size_t n);
void *memset(void *dst, int c, size_t n);
void *memmove(void *dst, const void *src, size_t n);
int   memcmp(const void *a, const void *b, size_t n);
size_t strlen(const char *s);
char *strcpy(char *dst, const char *src);
int   strcmp(const char *a, const char *b);
#endif
