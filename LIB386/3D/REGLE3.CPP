#include <3D/REGLE3.H>
#include <SYSTEM/DEBUG_TRACES.H>

/* value * step / steps, truncated. Most products fit 32 bits, where the PSP has a
   divide instruction; the 64-bit one is a library call. */
static inline S32 Scale(S32 value, S32 step, S32 steps) {
    const S64 product = (S64)value * step;
#ifdef __PSP__
    if (product == (S32)product)
        return (S32)product / steps;
#endif
    return (S32)(product / steps);
}

/*
 * Linear interpolation: Val1 + (Val2-Val1) * Step / NbSteps
 *
 * The ASM uses imul (32×32→64 signed) then idiv (64/32→32).
 * We match this with S64 intermediate to avoid 32-bit overflow.
 */
S32 RegleTrois(S32 Val1, S32 Val2, S32 NbSteps, S32 CurrentStep) {
    LIB386_TRACE_CPP("RegleTrois", "1", "V1=%d V2=%d NbStep=%d Step=%d", Val1, Val2, NbSteps, CurrentStep);
    S32 result;
    if (NbSteps <= 0)
        result = Val2;
    else
        result = Scale(Val2 - Val1, CurrentStep, NbSteps) + Val1;
    LIB386_TRACE_CPP("RegleTrois", "2", "return=%d", result);
    return result;
}

S32 BoundRegleTrois(S32 Val1, S32 Val2, S32 NbSteps, S32 CurrentStep) {
    LIB386_TRACE_CPP("BoundRegleTrois", "1", "V1=%d V2=%d NbStep=%d Step=%d", Val1, Val2, NbSteps, CurrentStep);
    S32 result;
    if (CurrentStep <= 0)
        result = Val1;
    else if (CurrentStep >= NbSteps)
        result = Val2;
    else
        result = Scale(Val2 - Val1, CurrentStep, NbSteps) + Val1;
    LIB386_TRACE_CPP("BoundRegleTrois", "2", "return=%d", result);
    return result;
}
