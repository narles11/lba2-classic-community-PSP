#include <POLYGON/POLYFILT.H>

#include <stdlib.h>
#include <string.h>

S32 PolyTexFilter = POLY_TEX_FILTER_OFF;
U8 PolyBlendLUT[3][65536];

static U8 s_palette[768];
static S32 s_paletteValid = 0;
static S32 s_tablesBuilt = 0;

#ifdef PSP
/* The palette before this one and its tables. Going in and out of a house swaps
   the same two palettes, and tables take this processor a third of a second. */
static U8 s_lastPalette[768];
static S32 s_lastBuilt = 0;
static U8 s_lastLUT[3][65536];

static void SwapBytes(U8 *a, U8 *b, S32 size) {
    U8 hold[768];
    for (S32 at = 0; at < size; at += 768) {
        const S32 n = size - at < 768 ? size - at : 768;
        memcpy(hold, a + at, n);
        memcpy(a + at, b + at, n);
        memcpy(b + at, hold, n);
    }
}
#endif

/* Self-contained nearest-palette-entry search. SOURCES/FUNC.CPP has an
   equivalent (SearchBoundColRGB) but LIB386 must not depend upward on
   SOURCES.

   The tables need some 98000 searches. The colour cube is cut into cells of 16 a
   side, and each search looks only at the entries that can be nearest to some
   colour of its cell, listed the first time the cell is asked for. In a list the
   lower index comes first, and wins a tie. */
#define CELL_BITS 4
#define CELL_SIDE (1 << CELL_BITS)
#define CELL_COUNT ((256 / CELL_SIDE) * (256 / CELL_SIDE) * (256 / CELL_SIDE))
#define CELL_ROOM 32768

static U16 s_cellFirst[CELL_COUNT]; /* in s_cellEntries */
static U16 s_cellSize[CELL_COUNT];  /* 0 is not listed yet */
static U8 s_cellEntries[CELL_ROOM];
static S32 s_cellUsed;

/* The nearest and the furthest a component can be from any value in a cell. */
static S32 AxisNear(S32 v, S32 lo) {
    const S32 d = v < lo ? lo - v : (v > lo + CELL_SIDE - 1 ? v - (lo + CELL_SIDE - 1) : 0);
    return d * d;
}
static S32 AxisFar(S32 v, S32 lo) {
    const S32 below = v - lo;
    const S32 above = lo + CELL_SIDE - 1 - v;
    const S32 d = below > above ? below : above;
    return d * d;
}

static void ListCell(S32 cell, S32 r, S32 g, S32 b, const U8 *pal768) {
    S32 closest[256];
    S32 reach = 0x7FFFFFFF;
    S32 i, size = 0;

    r &= ~(CELL_SIDE - 1);
    g &= ~(CELL_SIDE - 1);
    b &= ~(CELL_SIDE - 1);
    for (i = 0; i < 256; i++) {
        const U8 *p = pal768 + i * 3;
        const S32 furthest = AxisFar(p[0], r) + AxisFar(p[1], g) + AxisFar(p[2], b);
        closest[i] = AxisNear(p[0], r) + AxisNear(p[1], g) + AxisNear(p[2], b);
        if (furthest < reach)
            reach = furthest;
    }
    /* No room for every entry: start again, the lists are only kept for speed. */
    if (s_cellUsed + 256 > CELL_ROOM) {
        memset(s_cellSize, 0, sizeof(s_cellSize));
        s_cellUsed = 0;
    }
    s_cellFirst[cell] = (U16)s_cellUsed;
    for (i = 0; i < 256; i++) {
        if (closest[i] <= reach)
            s_cellEntries[s_cellUsed + size++] = (U8)i;
    }
    s_cellSize[cell] = (U16)size;
    s_cellUsed += size;
}

static U8 NearestIndex(S32 r, S32 g, S32 b, const U8 *pal768) {
    const S32 cell = ((((r >> CELL_BITS) << (8 - CELL_BITS)) | (g >> CELL_BITS)) << (8 - CELL_BITS)) | (b >> CELL_BITS);
    const U8 *entry, *end;
    S32 best = 0;
    S32 bestDist = 0x7FFFFFFF;

    if (s_cellSize[cell] == 0)
        ListCell(cell, r, g, b, pal768);
    entry = s_cellEntries + s_cellFirst[cell];
    end = entry + s_cellSize[cell];
    for (; entry < end; entry++) {
        const U8 *p = pal768 + *entry * 3;
        const S32 dr = p[0] - r;
        const S32 dg = p[1] - g;
        const S32 db = p[2] - b;
        const S32 d = dr * dr + dg * dg + db * db;
        if (d < bestDist) {
            bestDist = d;
            best = *entry;
        }
    }
    return (U8)best;
}

void Poly_BuildBlendLUT(const U8 *pal768) {
    if (pal768 == NULL)
        return;

    /* ChoicePalette runs on paths that do not necessarily change the palette
       (scene re-entry, resolution switch). Comparing 768 bytes is nothing
       against rebuilding three 64 KB tables, so only an actual colour change
       invalidates them. */
    if (s_paletteValid && memcmp(s_palette, pal768, sizeof(s_palette)) == 0)
        return;

#ifdef PSP
    /* Tables never built are not worth keeping: the last ones that were stay. */
    if (s_tablesBuilt || (s_lastBuilt && memcmp(s_lastPalette, pal768, sizeof(s_palette)) == 0)) {
        const S32 built = s_tablesBuilt;
        SwapBytes(s_palette, s_lastPalette, sizeof(s_palette));
        SwapBytes(PolyBlendLUT[0], s_lastLUT[0], sizeof(s_lastLUT));
        s_tablesBuilt = s_lastBuilt;
        s_lastBuilt = built;
        s_paletteValid = 1;
        if (s_tablesBuilt && memcmp(s_palette, pal768, sizeof(s_palette)) == 0)
            return;
    }
#endif
    memcpy(s_palette, pal768, sizeof(s_palette));
    s_paletteValid = 1;
    s_tablesBuilt = 0;
}

void Poly_EnsureBlendLUT(void) {
    const U8 *pal = s_palette;
    S32 a, b;

    if (PolyTexFilter == POLY_TEX_FILTER_OFF || s_tablesBuilt || !s_paletteValid)
        return;

    memset(s_cellSize, 0, sizeof(s_cellSize));
    s_cellUsed = 0;

    /* The diagonal is written first and never searched: a nearest-RGB lookup
       can return a different index that happens to share the colour, and an
       index that shifts under a no-op blend breaks palette effects keyed to
       index ranges. */
    for (a = 0; a < 256; a++) {
        PolyBlendLUT[0][(a << 8) | a] = (U8)a;
        PolyBlendLUT[1][(a << 8) | a] = (U8)a;
        PolyBlendLUT[2][(a << 8) | a] = (U8)a;
    }

    for (a = 0; a < 256; a++) {
        const S32 ar = pal[a * 3 + 0];
        const S32 ag = pal[a * 3 + 1];
        const S32 ab = pal[a * 3 + 2];
        for (b = a + 1; b < 256; b++) {
            const S32 br = pal[b * 3 + 0];
            const S32 bg = pal[b * 3 + 1];
            const S32 bb = pal[b * 3 + 2];

            /* 25% toward b and its mirror, which is 75% with the pair
               swapped; 50% is symmetric. */
            const U8 q25 = NearestIndex((ar * 3 + br) >> 2, (ag * 3 + bg) >> 2,
                                        (ab * 3 + bb) >> 2, pal);
            const U8 q50 = NearestIndex((ar + br) >> 1, (ag + bg) >> 1,
                                        (ab + bb) >> 1, pal);
            const U8 q75 = NearestIndex((ar + br * 3) >> 2, (ag + bg * 3) >> 2,
                                        (ab + bb * 3) >> 2, pal);

            PolyBlendLUT[0][(a << 8) | b] = q25;
            PolyBlendLUT[0][(b << 8) | a] = q75;
            PolyBlendLUT[1][(a << 8) | b] = q50;
            PolyBlendLUT[1][(b << 8) | a] = q50;
            PolyBlendLUT[2][(a << 8) | b] = q75;
            PolyBlendLUT[2][(b << 8) | a] = q25;
        }
    }

    s_tablesBuilt = 1;
}
