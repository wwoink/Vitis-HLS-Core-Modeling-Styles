/* Minimal <assert.h> for the freestanding benchmark build.
   A failed assertion cannot be printed, so it ends the run with a distinct
   exit code (254) that the run scripts report. */
#ifndef BM_ASSERT_H
#define BM_ASSERT_H
void exit(int code) __attribute__((noreturn));
#define assert(x) do { if (!(x)) exit(254); } while (0)
#endif
