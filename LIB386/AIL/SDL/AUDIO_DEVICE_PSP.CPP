/* The AIL output transport on the PSP's own audio library, for a build without SDL.

   One thread, above the game's priority, mixes every stream into one hardware
   channel at 44100 Hz, the rate the hardware runs at. A stream's bytes, whether
   pushed (AILAudio_Put) or pulled (its callback), wait in a ring until the mixer
   converts their format and rate in whole numbers: the processor has no 64-bit
   floating point and few cycles to spare.

   Also here: InitAIL, and the host services SDK.H declares for this build. */

#include "AUDIO_DEVICE.H"
#include "WAV_DECODE.H"

#include <AIL/COMMON.H>
#include <PLATFORM/PLATFORM.H>

#include <pspaudio.h>
#include <pspkernel.h>
#include <pspsdk.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The scheduler is strict: a thread that stays below the game's own priority (32)
   never runs while the game has work. Lower numbers go first. */
#define MIXER_PRIORITY 0x12
#define WORKER_PRIORITY 0x18
/* A stream decodes music on this stack; the Vorbis decoder takes its scratch there. */
#define WORKER_STACK (64 * 1024)

#define OUTPUT_RATE 44100
#define OUTPUT_FRAMES 1024 // 23 ms, and a multiple of 64 as the hardware asks
#define RING_MIN 16384

/* Processor time used, in microseconds, for the test build's report. */
extern "C" {
volatile U32 g_pspAudioMixUs = 0;   // mixing thread
volatile U32 g_pspAudioMixPeak = 0; // its longest buffer
volatile U32 g_pspAudioLate = 0;    // buffers that took longer than they last
U32 PspAudioWorkerUs(void);         // music threads, finished and running
}

/* ── Host services ─────────────────────────────────────────────────────── */

namespace {
char s_error[256];
} // namespace

void AIL_Log(const char *fmt, ...) {
    char line[1024];
    va_list args;
    va_start(args, fmt);
    vsnprintf(line, sizeof(line), fmt, args);
    va_end(args);
    Platform_Log(PLATFORM_LOG_INFO, "%s", line);
}

bool AIL_SetError(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vsnprintf(s_error, sizeof(s_error), fmt, args);
    va_end(args);
    return false;
}

const char *AIL_GetError(void) { return s_error; }

struct AILThread {
    SceUID id;
    AILThreadFunction fn;
    void *data;
};

namespace {
volatile U32 s_workerUs = 0; // finished threads
volatile SceUID s_worker = -1;

U32 ThreadTimeUs(SceUID id) {
    SceKernelThreadRunStatus status;
    memset(&status, 0, sizeof(status));
    status.size = sizeof(status);
    if (sceKernelReferThreadRunStatus(id, &status) < 0)
        return 0;
    return status.runClocks.low;
}

int WorkerMain(SceSize, void *param) {
    AILThread *thread = *(AILThread **)param;
    pspSdkDisableFPUExceptions(); // each thread starts with them on
    s_worker = sceKernelGetThreadId();
    const int result = thread->fn(thread->data);
    s_workerUs += ThreadTimeUs(s_worker);
    s_worker = -1;
    return result;
}
} // namespace

U32 PspAudioWorkerUs(void) { return s_workerUs + (s_worker >= 0 ? ThreadTimeUs(s_worker) : 0); }

AILThread *AIL_CreateThread(AILThreadFunction fn, const char *name, void *data) {
    AILThread *thread = (AILThread *)calloc(1, sizeof(*thread));
    if (!thread) {
        AIL_SetError("Unable to allocate a thread");
        return NULL;
    }
    thread->fn = fn;
    thread->data = data;
    thread->id = sceKernelCreateThread(name, WorkerMain, WORKER_PRIORITY, WORKER_STACK, PSP_THREAD_ATTR_USER, NULL);
    if (thread->id < 0 || sceKernelStartThread(thread->id, sizeof(thread), &thread) < 0) {
        AIL_SetError("sceKernelCreateThread failed (0x%08x)", (unsigned)thread->id);
        if (thread->id >= 0)
            sceKernelDeleteThread(thread->id);
        free(thread);
        return NULL;
    }
    return thread;
}

void AIL_WaitThread(AILThread *thread) {
    if (!thread)
        return;
    sceKernelWaitThreadEnd(thread->id, NULL);
    sceKernelDeleteThread(thread->id);
    free(thread);
}

/* A kernel id is never zero for a live object, so it travels in the pointer. */
AILSemaphore *AIL_CreateSemaphore(U32 initial) {
    const SceUID id = sceKernelCreateSema("ail", 0, (int)initial, 0x7fff, NULL);
    if (id < 0) {
        AIL_SetError("sceKernelCreateSema failed (0x%08x)", (unsigned)id);
        return NULL;
    }
    return (AILSemaphore *)id;
}

void AIL_DestroySemaphore(AILSemaphore *semaphore) {
    if (semaphore)
        sceKernelDeleteSema((SceUID)semaphore);
}

int AIL_WaitSemaphoreTimeout(AILSemaphore *semaphore, int timeoutMs) {
    SceUInt timeout = (SceUInt)timeoutMs * 1000;
    const int result = sceKernelWaitSema((SceUID)semaphore, 1, timeoutMs < 0 ? NULL : &timeout);
    if (result >= 0)
        return 0;
    if (result == (int)SCE_KERNEL_ERROR_WAIT_TIMEOUT)
        return 1;
    AIL_SetError("sceKernelWaitSema failed (0x%08x)", (unsigned)result);
    return -1;
}

bool AIL_SignalSemaphore(AILSemaphore *semaphore) { return sceKernelSignalSema((SceUID)semaphore, 1) >= 0; }

U64 AIL_Ticks() { return g_platform.system.ticks_ms(); }

/* ── Streams ───────────────────────────────────────────────────────────── */

struct AILAudioStream {
    SceLwMutexWorkarea lock;
    AILAudioCallback callback;
    void *userdata;
    AILAudioSpec spec;
    int frameBytes;
    U32 step;     // source frames per output frame, 16.16
    U32 fraction; // position between the ring's first two frames, 16 bits
    int gain;     // 256 is unchanged
    bool running;
    bool flushed;
    /* Bytes waiting: `queued` from `head`, wrapping at `capacity`, a power of two
       and so a multiple of every frame size here. */
    U8 *ring;
    int head, queued, capacity;
    AILAudioStream *next;
};

namespace {
bool s_initialized = false;
volatile bool s_stopping = false;
int s_channel = -1;
SceUID s_mixer = -1;
/* Guards the list. Taken before a stream's own lock, never after it. */
SceLwMutexWorkarea s_listLock;
AILAudioStream *s_streams = NULL;

short s_output[2][OUTPUT_FRAMES * 2] __attribute__((aligned(64)));
int s_mix[OUTPUT_FRAMES * 2];

void Lock(SceLwMutexWorkarea *mutex) { sceKernelLockLwMutex(mutex, 1, NULL); }
void Unlock(SceLwMutexWorkarea *mutex) { sceKernelUnlockLwMutex(mutex, 1); }

inline void Load(const AILAudioStream *s, U32 at, int *left, int *right) {
    const U8 *p = s->ring + (at & (U32)(s->capacity - 1));
    if (s->spec.format == AIL_AUDIO_S16) {
        *left = ((const S16 *)p)[0];
        *right = s->spec.channels == 2 ? ((const S16 *)p)[1] : *left;
    } else {
        *left = (p[0] - 128) << 8;
        *right = s->spec.channels == 2 ? (p[1] - 128) << 8 : *left;
    }
}

/* Adds up to `frames` output frames of the stream, under its lock. */
void Mix(AILAudioStream *s, int *out, int frames) {
    int available = s->queued / s->frameBytes;
    const int gain = s->gain;
    U32 at = (U32)s->head;
    if (s->step == 0x10000 && s->spec.format == AIL_AUDIO_S16 && s->spec.channels == 2) {
        int count = (available < frames ? available : frames) * 2;
        s->queued -= count * 2;
        while (count > 0) {
            const int room = (s->capacity - s->head) / 2;
            const int run = count < room ? count : room;
            const S16 *p = (const S16 *)(s->ring + s->head);
            if (gain == 256) {
                for (int i = 0; i < run; ++i)
                    out[i] += p[i];
            } else {
                for (int i = 0; i < run; ++i)
                    out[i] += p[i] * gain >> 8;
            }
            out += run;
            count -= run;
            s->head = (s->head + run * 2) & (s->capacity - 1);
        }
        return;
    }
    /* Between two frames the second must be there; at the end of the track the
       last one stands for it. */
    const int keep = s->flushed ? 0 : 1;
    U32 fraction = s->fraction;
    while (frames > 0 && available > keep) {
        int l0, r0, l1, r1;
        Load(s, at, &l0, &r0);
        if (available > 1)
            Load(s, at + (U32)s->frameBytes, &l1, &r1);
        else
            l1 = l0, r1 = r0;
        l1 -= l0;
        r1 -= r0;
        /* 15 bits of fraction: a full-scale difference takes 17. */
        do {
            const int f = (int)(fraction >> 1);
            *out++ += (l0 + (l1 * f >> 15)) * gain >> 8;
            *out++ += (r0 + (r1 * f >> 15)) * gain >> 8;
            fraction += s->step;
            --frames;
        } while (fraction < 0x10000 && frames > 0);
        int whole = (int)(fraction >> 16);
        if (whole > available)
            whole = available;
        fraction &= 0xFFFF;
        at += (U32)(whole * s->frameBytes);
        available -= whole;
    }
    s->fraction = fraction;
    s->head = (int)(at & (U32)(s->capacity - 1));
    s->queued = available * s->frameBytes;
}

int MixerMain(SceSize, void *) {
    pspSdkDisableFPUExceptions();
    int buffer = 0;
    while (!s_stopping) {
        const U32 start = sceKernelGetSystemTimeLow();
        memset(s_mix, 0, sizeof(s_mix));
        bool any = false;
        Lock(&s_listLock);
        for (AILAudioStream *s = s_streams; s; s = s->next) {
            Lock(&s->lock);
            if (s->running) {
                const int want = (int)(((U64)OUTPUT_FRAMES * s->step >> 16) + 2) * s->frameBytes;
                if (s->callback && s->queued < want)
                    s->callback(s->userdata, s, want - s->queued, want);
                if (s->queued) {
                    any = true;
                    Mix(s, s_mix, OUTPUT_FRAMES);
                }
            }
            Unlock(&s->lock);
        }
        Unlock(&s_listLock);
        S16 *out = s_output[buffer];
        if (any) {
            for (int i = 0; i < OUTPUT_FRAMES * 2; ++i) {
                const int v = s_mix[i];
                out[i] = (S16)(v > 32767 ? 32767 : v < -32768 ? -32768
                                                              : v);
            }
        } else {
            memset(out, 0, sizeof(s_output[0]));
        }
        const U32 used = sceKernelGetSystemTimeLow() - start;
        g_pspAudioMixUs += used;
        if (used > g_pspAudioMixPeak)
            g_pspAudioMixPeak = used;
        if (used > OUTPUT_FRAMES * 1000u / (OUTPUT_RATE / 1000))
            ++g_pspAudioLate;
        sceAudioOutputBlocking(s_channel, PSP_AUDIO_VOLUME_MAX, out);
        buffer ^= 1;
    }
    return 0;
}

void ClearAIL(void) {
    if (!s_initialized)
        return;
    s_stopping = true;
    sceKernelWaitThreadEnd(s_mixer, NULL);
    sceKernelDeleteThread(s_mixer);
    while (sceAudioGetChannelRestLen(s_channel) > 0)
        sceKernelDelayThread(1000);
    sceAudioChRelease(s_channel);
    s_initialized = false;
}
} // namespace

bool AILAudio_Initialized(void) { return s_initialized; }

bool AIL_SetHeadless(void) { return true; }

void InitAIL() {
    if (s_initialized)
        return;
    sceKernelCreateLwMutex(&s_listLock, "ail list", PSP_LW_MUTEX_ATTR_RECURSIVE, 0, NULL);
    s_channel = sceAudioChReserve(PSP_AUDIO_NEXT_CHANNEL, OUTPUT_FRAMES, PSP_AUDIO_FORMAT_STEREO);
    if (s_channel < 0) {
        AIL_Log("PSP AIL: no audio channel (0x%08x)", (unsigned)s_channel);
        return;
    }
    s_mixer = sceKernelCreateThread("ail mixer", MixerMain, MIXER_PRIORITY, 32 * 1024, PSP_THREAD_ATTR_USER, NULL);
    if (s_mixer < 0 || sceKernelStartThread(s_mixer, 0, NULL) < 0) {
        AIL_Log("PSP AIL: no mixer thread (0x%08x)", (unsigned)s_mixer);
        sceAudioChRelease(s_channel);
        return;
    }
    s_initialized = true;
    /* After the handlers that stop the music, which are registered later. */
    atexit(ClearAIL);
}

AILAudioStream *AILAudio_Open(const AILAudioSpec *spec, AILAudioCallback callback, void *userdata) {
    if (!spec || spec->freq < 4000 || spec->freq > 96000 || spec->channels < 1 || spec->channels > 2 ||
        (spec->format != AIL_AUDIO_U8 && spec->format != AIL_AUDIO_S16)) {
        AIL_SetError("Invalid audio specification");
        return NULL;
    }
    if (!s_initialized) {
        AIL_SetError("Audio is not initialised");
        return NULL;
    }
    AILAudioStream *stream = (AILAudioStream *)calloc(1, sizeof(*stream));
    if (!stream) {
        AIL_SetError("Unable to allocate an audio stream");
        return NULL;
    }
    stream->callback = callback;
    stream->userdata = userdata;
    stream->spec = *spec;
    stream->frameBytes = AIL_AUDIO_BITSIZE(spec->format) / 8 * spec->channels;
    stream->step = (U32)(((U64)spec->freq << 16) / OUTPUT_RATE);
    stream->gain = 256;
    sceKernelCreateLwMutex(&stream->lock, "ail stream", PSP_LW_MUTEX_ATTR_RECURSIVE, 0, NULL);
    Lock(&s_listLock);
    stream->next = s_streams;
    s_streams = stream;
    Unlock(&s_listLock);
    return stream;
}

void AILAudio_Destroy(AILAudioStream *stream) {
    if (!stream)
        return;
    Lock(&s_listLock);
    AILAudioStream **link = &s_streams;
    while (*link && *link != stream)
        link = &(*link)->next;
    if (*link)
        *link = stream->next;
    Unlock(&s_listLock);
    sceKernelDeleteLwMutex(&stream->lock);
    free(stream->ring);
    free(stream);
}

void AILAudio_Lock(AILAudioStream *stream) { Lock(&stream->lock); }
void AILAudio_Unlock(AILAudioStream *stream) { Unlock(&stream->lock); }

bool AILAudio_Put(AILAudioStream *stream, const void *data, int bytes) {
    if (bytes <= 0)
        return bytes == 0;
    Lock(&stream->lock);
    if (stream->queued + bytes > stream->capacity) {
        int capacity = stream->capacity ? stream->capacity : RING_MIN;
        while (capacity < stream->queued + bytes)
            capacity *= 2;
        U8 *ring = (U8 *)malloc((size_t)capacity);
        if (!ring) {
            Unlock(&stream->lock);
            AIL_SetError("Unable to queue %d audio bytes", bytes);
            return false;
        }
        const int first = stream->capacity - stream->head < stream->queued ? stream->capacity - stream->head : stream->queued;
        if (stream->queued) {
            memcpy(ring, stream->ring + stream->head, (size_t)first);
            memcpy(ring + first, stream->ring, (size_t)(stream->queued - first));
        }
        free(stream->ring);
        stream->ring = ring;
        stream->capacity = capacity;
        stream->head = 0;
    }
    const int tail = (stream->head + stream->queued) & (stream->capacity - 1);
    const int first = stream->capacity - tail < bytes ? stream->capacity - tail : bytes;
    memcpy(stream->ring + tail, data, (size_t)first);
    memcpy(stream->ring, (const U8 *)data + first, (size_t)(bytes - first));
    stream->queued += bytes;
    stream->flushed = false;
    Unlock(&stream->lock);
    return true;
}

/* Lets the mixer play the last frame, which it otherwise keeps to blend with the
   one after it. */
bool AILAudio_Flush(AILAudioStream *stream) {
    Lock(&stream->lock);
    stream->flushed = true;
    Unlock(&stream->lock);
    return true;
}

int AILAudio_Queued(AILAudioStream *stream) {
    Lock(&stream->lock);
    const int bytes = stream->queued;
    Unlock(&stream->lock);
    return bytes;
}

bool AILAudio_Gain(AILAudioStream *stream, float gain) {
    if (!(gain >= 0.0f) || gain > 1.0f)
        return AIL_SetError("Invalid audio gain");
    stream->gain = (int)(gain * 256.0f + 0.5f);
    return true;
}

bool AILAudio_Resume(AILAudioStream *stream) {
    stream->running = true;
    return true;
}

bool AILAudio_Pause(AILAudioStream *stream) {
    stream->running = false;
    return true;
}

/* ── WAV ───────────────────────────────────────────────────────────────── */

bool AILAudio_LoadWAVMemory(const void *data, int bytes, AILAudioSpec *spec, U8 **pcm, U32 *pcmBytes) {
    return AILWav_DecodeMemory(data, bytes, spec, pcm, pcmBytes);
}

/* A whole track is larger than the memory left; music streams instead (WAV_STREAM.CPP). */
bool AILAudio_LoadWAV(const char *path, AILAudioSpec *, U8 **, U32 *) {
    return AIL_SetError("Loading %s whole is not supported on this build", path);
}
