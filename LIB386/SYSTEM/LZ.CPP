#include <SYSTEM/LZ.H>
#include <stdio.h>
#include <stdlib.h>
#include <SYSTEM/DEBUG_TRACES.H>

void ExpandLZ(void *Dst, void *Src, U32 DecompSize, U32 MinBloc) {
    LIB386_TRACE_CPP("ExpandLZ", "1", "Dst=%p Src=%p Size=%u MinBloc=%u", Dst, Src, DecompSize, MinBloc);
    U8 *dst = (U8 *)Dst;
    U8 *src = (U8 *)Src;
    U8 *end = dst + DecompSize;
    /* The most one flag byte can expand to: with more room than this left, no
       copy can pass the end. */
    const U32 most = 8 * (0x0f + MinBloc);

    while (dst < end) {
        U32 flag = *src++;
        const bool roomy = (U32)(end - dst) >= most;

        for (int i = 0; i < 8; i++, flag >>= 1) {
            if (flag & 1) {
                // Literal byte
                *dst++ = *src++;
            } else {
                // Back-reference. Byte by byte: it may reach into its own output.
                const U32 token = src[0] | ((U32)src[1] << 8);
                U32 length = (token & 0x0f) + MinBloc;
                const U8 *from = dst - (token >> 4) - 1;
                src += 2;

                if (!roomy && length > (U32)(end - dst))
                    length = (U32)(end - dst);
                for (; length >= 4; length -= 4) {
                    dst[0] = from[0];
                    dst[1] = from[1];
                    dst[2] = from[2];
                    dst[3] = from[3];
                    dst += 4;
                    from += 4;
                }
                for (; length != 0; length--)
                    *dst++ = *from++;
            }
            if (!roomy && dst >= end)
                break;
        }
    }
}
