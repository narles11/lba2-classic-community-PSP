extern "C++" {
/* One-pass Z-buffered triangles for the types that make up most of an outdoor picture.
   The edge walk, the slope setup and the pixel loop of a triangle run in one function with everything in locals. Each
   expression keeps the order and the truncations of the Calc_* and Filler_* functions it replaces, so the pixels are the same. */
enum TriKind { TRI_FLAT, TRI_GFOG, TRI_DFOG, TRI_DTAB, TRI_TFLAT, TRI_TGOUR, TRI_TGOUR_KEY };

static inline S32 Tri_SubPixel(U32 factor, S32 slope) { return (S32)(((S64)(S32)factor * slope) >> 16); }

/* An 8-bit rotate left by n modulo 8. */
static inline U32 Tri_Rol8(U32 v, U32 n) { return (((v << 8) | v) << (n & 7) >> 8) & 0xFF; }

template <int K>
__attribute__((noinline)) static void Tri_Draw(Struc_Point *p0, Struc_Point *p1, Struc_Point *p2) {
    constexpr bool TEX = K >= TRI_TFLAT;
    constexpr bool LIT = K != TRI_FLAT && K != TRI_TFLAT;
    constexpr bool DITHER = K == TRI_DFOG || K == TRI_DTAB;

    const S32 y0 = p0->Pt_YE, y1 = p1->Pt_YE, y2 = p2->Pt_YE;
    /* PtA is the highest point, the last one on a tie; the left edge walks forward from it and the right edge backward. */
    Struc_Point *A = p0, *B = p1, *C = p2;
    S32 top = y0;
    if (y1 <= top) { top = y1; A = p1; B = p2; C = p0; }
    if (y2 <= top) { top = y2; A = p2; B = p0; C = p1; }
    if (y0 == y1 && y1 == y2) return;

    const S32 yB = B->Pt_YE - A->Pt_YE, yC = C->Pt_YE - A->Pt_YE;
    const S32 den = yB * (C->Pt_XE - A->Pt_XE) - yC * (B->Pt_XE - A->Pt_XE);
    if (den == 0) return;
    const float YB = (float)yB, YC = (float)yC;
    const float inv = 256.0f / (float)den;
    const auto plane = [&](S32 b, S32 c) { return PolyFistp(((float)c * YB - (float)b * YC) * inv); };

    const S32 dZ = plane(B->Pt_ZO - A->Pt_ZO, C->Pt_ZO - A->Pt_ZO);
    S32 dU = 0, dV = 0, dL = 0;
    if constexpr (TEX) {
        dU = plane(B->Pt_MapU - A->Pt_MapU, C->Pt_MapU - A->Pt_MapU);
        dV = plane(B->Pt_MapV - A->Pt_MapV, C->Pt_MapV - A->Pt_MapV);
    }
    if constexpr (LIT) dL = plane(B->Pt_Light - A->Pt_Light, C->Pt_Light - A->Pt_Light);

    /* The original keeps a texture fraction and Z in one register: a falling Z leaks into the texture step. */
    S32 stepU = dU, stepV = dV;
    if (dZ < 0) {
        if constexpr (K == TRI_TFLAT) stepU = dU + 1;
        else if constexpr (TEX) stepV = (dV | 0xFF) + 1;
    }
    const S32 stepG = K == TRI_GFOG ? dL : dL >> 8;

    /* The four textured or lit lookups, once per triangle. */
    const U32 repU = RepMask & 0xFF, repV = RepMask & 0xFF00;
    const U8 *const map = PtrMap;
    const U8 *const clut = K == TRI_DTAB || K == TRI_TFLAT ? (const U8 *)Fill_Color.Ptr
                           : K == TRI_GFOG || K == TRI_DFOG ? Fill_Logical_Palette : PtrCLUTGouraud;
    const U8 flat = (U8)Fill_Color.Num;
    const U32 pitch = ScreenPitch;
    U8 *line = (U8 *)Log + PTR_TabOffLine[top];
    U16 *zline = PtrZBuffer + PTR_TabOffLine[top];

    Struc_Point *la = A, *lb = B, *ra = A, *rb = C;
    if (yB == 0) { la = B; lb = C; }
    if (yC == 0) { ra = C; rb = B; }

    U32 xl, xr, u = 0, v = 0, l = 0, z;
    S32 sl, sr, su = 0, sv = 0, sg = 0, sz;
    const auto left = [&](const Struc_Point *a, const Struc_Point *b) {
        const float i = 1.0f / (float)(b->Pt_YE - a->Pt_YE);
        sl = PolyFistp((float)((b->Pt_XE - a->Pt_XE) << 16) * i + 1.0f);
        sz = PolyFistp((float)((b->Pt_ZO - a->Pt_ZO) << 8) * i);
        xl = (a->Pt_XE << 16) + 0x8000;
        z = a->Pt_ZO << 8;
        if constexpr (TEX) {
            su = PolyFistp((float)((b->Pt_MapU - a->Pt_MapU) << 8) * i);
            sv = PolyFistp((float)((b->Pt_MapV - a->Pt_MapV) << 8) * i);
            u = a->Pt_MapU << 8;
            v = a->Pt_MapV << 8;
        }
        if constexpr (LIT) {
            sg = PolyFistp((float)((b->Pt_Light - a->Pt_Light) << 8) * i);
            l = (a->Pt_Light << 8) + 0x8000;
            if constexpr (K == TRI_GFOG || K == TRI_DFOG) l += Fill_Color.Num;
        }
    };
    const auto right = [&](const Struc_Point *a, const Struc_Point *b) {
        const float i = 1.0f / (float)(b->Pt_YE - a->Pt_YE);
        sr = PolyFistp((float)((b->Pt_XE - a->Pt_XE) << 16) * i + 1.0f);
        xr = (a->Pt_XE << 16) + 0x8000;
    };
    left(la, lb);
    right(ra, rb);

    S32 count = (lb->Pt_YE < rb->Pt_YE ? lb->Pt_YE : rb->Pt_YE) - top + 1;
    bool last = lb->Pt_YE == rb->Pt_YE;
    while (1) {
        do {
            const U32 x0 = xl >> 16, x1 = xr >> 16;
            if (x1 > x0) {
                U32 w = x1 - x0;
                U8 *d = line + x0;
                U16 *zb = zline + x0;
                U32 pz = z;
                if constexpr (DITHER) {
                    U32 g = l >> 8, c = (g & 0xFF) + g, idx = c & 0xFF00;
                    U32 err = c & 0xFF, n = w >> 1;
                    const auto pixel = [&](U32 o) {
                        const U32 q = (pz >> 8) & 0xFFFF;
                        if (zb[o] >= q) { zb[o] = (U16)q; d[o] = K == TRI_DTAB ? clut[idx] : clut[idx >> 8]; }
                    };
                    const auto step = [&]() { g += stepG; pz += dZ; c = err + g; idx = c & 0xFF00; err = c & 0xFF; };
                    if (n) {
                        if (w & 1) err = Tri_Rol8(err, n);
                        do {
                            pixel(0); step(); pixel(1); step();
                            err = Tri_Rol8(err, n);
                            d += 2; zb += 2;
                        } while (--n);
                    }
                    if (w & 1) pixel(0);
                } else {
                    U32 pu = u, pv = v, pg = l;
                    if (w > 16 && K != TRI_FLAT) {
                        const U32 f = (xl & 0xFFFF) ^ 0xFFFF;
                        if constexpr (LIT) pg += Tri_SubPixel(f, dL);
                        if constexpr (TEX) { pu += Tri_SubPixel(f, dU); pv += Tri_SubPixel(f, dV); }
                    }
                    if constexpr (LIT && TEX) pg >>= 8;
                    U8 *const e = d + w;
                    do {
                        const U32 q = (pz >> 8) & 0xFFFF;
                        if (*zb >= q) {
                            if constexpr (TEX) {
                                const U32 t = map[((pu >> 16) & repU) | ((pv >> 8) & repV)];
                                if (K != TRI_TGOUR_KEY || t) {
                                    *zb = (U16)q;
                                    *d = LIT ? clut[(pg & 0xFF00) | t] : clut[t];
                                }
                            } else {
                                *zb = (U16)q;
                                *d = LIT ? clut[(pg >> 16) & 0xFF] : flat;
                            }
                        }
                        pz += dZ;
                        if constexpr (TEX) { pu += stepU; pv += stepV; }
                        if constexpr (LIT) pg += stepG;
                        zb++;
                    } while (++d != e);
                }
            }
            line += pitch; zline += pitch;
            xl += sl; xr += sr; z += sz;
            if constexpr (TEX) { u += su; v += sv; }
            if constexpr (LIT) l += sg;
        } while (--count);

        if (last) break;
        /* The side that ended restarts at its own point, stepped once to the next line. */
        if (lb->Pt_YE < rb->Pt_YE) {
            count = rb->Pt_YE - lb->Pt_YE;
            if (count == 1) break;
            left(lb, rb);
            xl += sl; z += sz;
            if constexpr (TEX) { u += su; v += sv; }
            if constexpr (LIT) l += sg;
        } else {
            count = lb->Pt_YE - rb->Pt_YE;
            if (count == 1) break;
            right(rb, lb);
            xr += sr;
        }
        last = true;
    }
}

template <int K>
static void Tri_Fan(S32 n, Struc_Point *p) {
    if (K == TRI_DFOG || K == TRI_DTAB)
        for (S32 i = 0; i < n; i++) {
            const U32 l = p[i].Pt_Light;
            p[i].Pt_Light = l >= 14 * 256 ? 14 * 256 - 1 : l <= 255 ? 256 : l;
        }
    for (S32 i = 1; i < n - 1; i++) Tri_Draw<K>(p, p + i, p + i + 1);
    Fill_Patch = 0;
}

static inline bool Tri_Plain() {
    const U32 lo = RepMask & 0xFF, hi = (RepMask >> 8) & 0xFF;
    return !GfxDitherShading && PolyTexFilter == POLY_TEX_FILTER_OFF && !(lo & (lo + 1)) && !(hi & (hi + 1));
}

/* Draws an unclipped polygon if its type has a fast version. The slopes depend on the type and the pixels on the filler, so
   both must be the pair this file knows. */
static bool Tri_Fast(S32 n, Struc_Point *p) {
    const Fill_Filler_Func f = Fill_Filler;
    switch (Fill_Type) {
    case 0:
    case 1: if (f != Filler_FlatZBuf) return false; Tri_Fan<TRI_FLAT>(n, p); return true;
    case 4: if (f != Filler_GouraudFogZBuf) return false; Tri_Fan<TRI_GFOG>(n, p); return true;
    case 5: if (f != Filler_DitherFogZBuf) return false; Tri_Fan<TRI_DFOG>(n, p); return true;
    case 7: if (f != Filler_DitherTableZBuf) return false; Tri_Fan<TRI_DTAB>(n, p); return true;
    case 9: if (f != Filler_TextureFlatZBuf || !Tri_Plain()) return false; Tri_Fan<TRI_TFLAT>(n, p); return true;
    case 10: if (f != Filler_TextureGouraudZBuf || !Tri_Plain()) return false; Tri_Fan<TRI_TGOUR>(n, p); return true;
    case 14: if (f != Filler_TextureGouraudChromaKeyZBuf || !Tri_Plain()) return false; Tri_Fan<TRI_TGOUR_KEY>(n, p); return true;
    }
    return false;
}
}
