#pragma once
/* PSP speed test: single precision, round to nearest. */
#include <SYSTEM/ADELINE_TYPES.H>
typedef float X87_REAL;
#define X87_REAL_MANT_DIG 24
static inline S32 X87Round(X87_REAL v) {
#ifdef __PSP__
    S32 r; float t;
    __asm__("round.w.s %1,%2\n\tmfc1 %0,%1" : "=r"(r), "=f"(t) : "f"(v));
    return r;
#else
    return (S32)__builtin_lrintf(v);
#endif
}
static inline S32 X87Fistp(X87_REAL v) { return X87Round(v); }
