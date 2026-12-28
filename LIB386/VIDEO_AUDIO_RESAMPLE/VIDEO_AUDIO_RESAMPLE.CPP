#include <AIL/VIDEO_AUDIO_RESAMPLE.H>

/* The interpolation's arithmetic. The PSP has no hardware double, and a film's
   audio is due every frame; float is within one step of the result. */
#ifdef PSP
typedef float T_RESAMPLE_REAL;
#else
typedef double T_RESAMPLE_REAL;
#endif

void ResampleAndAddToMix(unsigned long srcRate, unsigned long targetRate,
                         const void *srcPtr, unsigned long srcBytes,
                         void *mixPtr, unsigned long mixSamples, int is16) {
    if (srcRate == 0 || targetRate == 0 || mixSamples == 0)
        return;
    unsigned long srcSamples = srcBytes / (is16 ? 2u : 1u);
    if (srcSamples == 0)
        return;

    if (srcRate == targetRate) {
        unsigned long n = (srcSamples < mixSamples) ? srcSamples : mixSamples;
        if (is16) {
            const short *src = (const short *)srcPtr;
            short *mix = (short *)mixPtr;
            for (unsigned long j = 0; j < n; j++) {
                int s = (int)mix[j] + (int)src[j];
                if (s > 32767)
                    s = 32767;
                if (s < -32768)
                    s = -32768;
                mix[j] = (short)s;
            }
        } else {
            const U8 *src = (const U8 *)srcPtr;
            U8 *mix = (U8 *)mixPtr;
            for (unsigned long j = 0; j < n; j++) {
                int s = (int)(mix[j]) - 128 + (int)(src[j]) - 128;
                if (s > 127)
                    s = 127;
                if (s < -128)
                    s = -128;
                mix[j] = (U8)(s + 128);
            }
        }
        return;
    }

    /* A mono voice under stereo music, which is most of the intro: every second
       sample falls on a source one and the others midway between two, so whole
       numbers give what the interpolation below does. */
    if (is16 && mixSamples == srcSamples * 2) {
        const short *src = (const short *)srcPtr;
        short *mix = (short *)mixPtr;
        for (unsigned long k = 0; k < srcSamples; k++) {
            const int next = (k + 1 < srcSamples) ? src[k + 1] : src[k];
            const int sample[2] = {src[k], ((int)src[k] + next) / 2};
            for (int half = 0; half < 2; half++) {
                int s = (int)mix[k * 2 + half] + sample[half];
                if (s > 32767)
                    s = 32767;
                if (s < -32768)
                    s = -32768;
                mix[k * 2 + half] = (short)s;
            }
        }
        return;
    }

    /* Resample to exactly mixSamples with linear interpolation to reduce grain. */
    if (is16) {
        const short *src = (const short *)srcPtr;
        short *mix = (short *)mixPtr;
        for (unsigned long k = 0; k < mixSamples; k++) {
            T_RESAMPLE_REAL idx = (T_RESAMPLE_REAL)k * (T_RESAMPLE_REAL)srcSamples / (T_RESAMPLE_REAL)mixSamples;
            unsigned long idx0 = (unsigned long)idx;
            if (idx0 >= srcSamples)
                idx0 = srcSamples - 1;
            unsigned long idx1 = idx0 + 1;
            if (idx1 >= srcSamples)
                idx1 = srcSamples - 1;
            T_RESAMPLE_REAL frac = idx - (T_RESAMPLE_REAL)idx0;
            int sample = (int)(((T_RESAMPLE_REAL)1 - frac) * (T_RESAMPLE_REAL)src[idx0] + frac * (T_RESAMPLE_REAL)src[idx1]);
            int s = (int)mix[k] + sample;
            if (s > 32767)
                s = 32767;
            if (s < -32768)
                s = -32768;
            mix[k] = (short)s;
        }
    } else {
        const U8 *src = (const U8 *)srcPtr;
        U8 *mix = (U8 *)mixPtr;
        for (unsigned long k = 0; k < mixSamples; k++) {
            T_RESAMPLE_REAL idx = (T_RESAMPLE_REAL)k * (T_RESAMPLE_REAL)srcSamples / (T_RESAMPLE_REAL)mixSamples;
            unsigned long idx0 = (unsigned long)idx;
            if (idx0 >= srcSamples)
                idx0 = srcSamples - 1;
            unsigned long idx1 = idx0 + 1;
            if (idx1 >= srcSamples)
                idx1 = srcSamples - 1;
            T_RESAMPLE_REAL frac = idx - (T_RESAMPLE_REAL)idx0;
            int sample = (int)(((T_RESAMPLE_REAL)1 - frac) * ((int)(src[idx0]) - 128) + frac * ((int)(src[idx1]) - 128));
            int s = (int)(mix[k]) - 128 + sample;
            if (s > 127)
                s = 127;
            if (s < -128)
                s = -128;
            mix[k] = (U8)(s + 128);
        }
    }
}

unsigned long GetEffectiveTrackRate(int t, const unsigned long *a_r,
                                    const U8 *a_c, unsigned long targetRate) {
    unsigned long r = a_r[t];
    if (t >= 1 && t <= 3 && r == 22050 && (a_c[t] == 1) && targetRate == 22050)
        return 11025u;
    return r;
}
