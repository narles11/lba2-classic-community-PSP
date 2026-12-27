
#include <3D/ROTRALIS.H>

#include <3D/X87REAL.H>
#include <stdint.h>
#include <SYSTEM/DEBUG_TRACES.H>

/*
 * Batch rotate+translate matching ASM RotTransListF.
 * X87_REAL + X87Round match the x87 chain and its fistp (3D/X87REAL.H).
 */
void RotTransListF(TYPE_MAT *Mat, TYPE_VT16 *Dst, TYPE_VT16 *Src,
                   S32 NbPoints) {
    LIB386_TRACE_CPP("RotTransListF", "1", "Mat=%p dst=%p src=%p n=%d", (void *)Mat, (void *)Dst, (void *)Src, NbPoints);
#ifdef __PSP__
    if (!((uintptr_t)Src & 3)) {
        /* Rows in C100, C110 and C120, each ending in its translation. */
        const float __attribute__((aligned(16))) rows[12] = {
            Mat->F.M11, Mat->F.M12, Mat->F.M13, Mat->F.TX, Mat->F.M21, Mat->F.M22,
            Mat->F.M23, Mat->F.TY, Mat->F.M31, Mat->F.M32, Mat->F.M33, Mat->F.TZ};
        __asm__ volatile("lv.q C100, 0(%0)\n"
                         "lv.q C110, 16(%0)\n"
                         "lv.q C120, 32(%0)\n"
                         : : "r"(rows), "m"(rows));
        for (S32 i = 0; i < NbPoints; i++) {
            S32 x, y, z;
            __asm__ volatile("lv.s S000, 0(%3)\n"
                             "lv.s S001, 4(%3)\n"
                             "vs2i.p C000, C000\n"
                             "vi2f.q C000, C000, 16\n"
                             "vone.s S003\n"
                             "vdot.q S010, C100, C000\n"
                             "vdot.q S011, C110, C000\n"
                             "vdot.q S012, C120, C000\n"
                             "vf2in.t C010, C010, 0\n"
                             "mfv %0, S010\n"
                             "mfv %1, S011\n"
                             "mfv %2, S012\n"
                             : "=r"(x), "=r"(y), "=r"(z)
                             : "r"(&Src[i]), "m"(Src[i]));
            Dst[i].X = (S16)x;
            Dst[i].Y = (S16)y;
            Dst[i].Z = (S16)z;
        }
        return;
    }
#endif
    for (S32 i = 0; i < NbPoints; i++) {
        X87_REAL x = (X87_REAL)Src[i].X;
        X87_REAL y = (X87_REAL)Src[i].Y;
        X87_REAL z = (X87_REAL)Src[i].Z;

        Dst[i].X = (S16)X87Round(x * Mat->F.M11 + y * Mat->F.M12 + z * Mat->F.M13 + (X87_REAL)Mat->F.TX);
        Dst[i].Y = (S16)X87Round(x * Mat->F.M21 + y * Mat->F.M22 + z * Mat->F.M23 + (X87_REAL)Mat->F.TY);
        Dst[i].Z = (S16)X87Round(x * Mat->F.M31 + y * Mat->F.M32 + z * Mat->F.M33 + (X87_REAL)Mat->F.TZ);
    }
}

// -----------------------------------------------------------------------------
Func_RotTransList *RotTransList = RotTransListF;
