#include <3D/LPROJ.H>

#include <3D/X87REAL.H>
#include <3D/CAMERA.H>
#include <3D/PROJREC.H>
#include <SVGA/SCREENXY.H>
#include <SYSTEM/DEBUG_TRACES.H>

/*
 * Batch perspective projection matching the ASM ProjectList3DF.
 */
void ProjectList3DF(TYPE_PT *Dst, TYPE_VT16 *Src, S32 NbPt,
                    S32 OrgX, S32 OrgY, S32 OrgZ) {
    LIB386_TRACE_CPP("ProjectList3DF", "1", "Dst=%p Src=%p n=%d", (void *)Dst, (void *)Src, NbPt);
    Projrec_ProjectList3D(NbPt, OrgX, OrgY, OrgZ);
#ifdef __PSP__
    /* As below, with the globals held in registers: the compiler has to assume that
       writing a point may change them. */
    const S32 nearClip = NearClip, xCentre = XCentre, yCentre = YCentre;
    const X87_REAL ratioX = (X87_REAL)FRatioX, ratioY = (X87_REAL)FRatioY;
    S32 xMin = ScreenXMin, xMax = ScreenXMax, yMin = ScreenYMin, yMax = ScreenYMax;
    S32 x = X0, y = Y0, z = Z0, xe = Xp, ye = Yp;
    for (S32 i = 0; i < NbPt; i++) {
        const S32 depth = OrgZ - (S32)Src[i].Z;
        if (depth < nearClip) {
            Dst[i].X = -32768;
            Dst[i].Y = -32768;
            continue;
        }
        x = (S32)Src[i].X - OrgX;
        y = (S32)Src[i].Y - OrgY;
        z = depth;
        const X87_REAL factor = ratioX / (X87_REAL)z;
        xe = (S32)X87Round((X87_REAL)x * factor);
        ye = (S32)X87Round((X87_REAL)y * factor * ratioY);
        const S32 screenX = xCentre + xe;
        const S32 screenY = yCentre + ye;
        if (screenX > 32767 || screenX < -32767 || screenY > 32767 || screenY < -32767) {
            Dst[i].X = -32768;
            Dst[i].Y = -32768;
            continue;
        }
        if (screenX < xMin)
            xMin = screenX;
        if (screenX > xMax)
            xMax = screenX;
        if (screenY < yMin)
            yMin = screenY;
        if (screenY > yMax)
            yMax = screenY;
        Dst[i].X = (S16)screenX;
        Dst[i].Y = (S16)screenY;
    }
    X0 = x;
    Y0 = y;
    Z0 = z;
    Xp = xe;
    Yp = ye;
    ScreenXMin = xMin;
    ScreenXMax = xMax;
    ScreenYMin = yMin;
    ScreenYMax = yMax;
    return;
#endif
    for (S32 i = 0; i < NbPt; i++) {
        S32 z = OrgZ - (S32)Src[i].Z;

        if (z < NearClip) {
            Dst[i].X = -32768;
            Dst[i].Y = -32768;
            continue;
        }

        S32 x = (S32)Src[i].X - OrgX;
        S32 y = (S32)Src[i].Y - OrgY;

        X0 = x;
        Y0 = y;
        Z0 = z;

        X87_REAL factor = (X87_REAL)FRatioX / (X87_REAL)z;

        S32 Xe = (S32)X87Round((X87_REAL)x * factor);
        S32 Ye = (S32)X87Round((X87_REAL)y * factor * (X87_REAL)FRatioY);

        Xp = Xe;
        Yp = Ye;

        S32 screenX = XCentre + Xe;
        S32 screenY = YCentre + Ye;

        if (screenX > 32767 || screenX < -32767 || screenY > 32767 || screenY < -32767) {
            Dst[i].X = -32768;
            Dst[i].Y = -32768;
            continue;
        }

        if (screenX < ScreenXMin)
            ScreenXMin = screenX;
        if (screenX > ScreenXMax)
            ScreenXMax = screenX;
        if (screenY < ScreenYMin)
            ScreenYMin = screenY;
        if (screenY > ScreenYMax)
            ScreenYMax = screenY;

        Dst[i].X = (S16)screenX;
        Dst[i].Y = (S16)screenY;
    }
}

Func_ProjectList *ProjectList3D = ProjectList3DF;
Func_ProjectList *ProjectList = ProjectList3DF;
