#pragma once
/* PSP speed test: single-precision setup, truncating conversion, no rounding-mode switches. */
#include <SYSTEM/ADELINE_TYPES.H>
typedef float POLY_REAL;
static inline S32 PolyFistp(POLY_REAL v) { return (S32)v; }
class PolyTruncateScope { public: PolyTruncateScope() {} ~PolyTruncateScope() {} };
