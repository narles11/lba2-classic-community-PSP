#include <SYSTEM/ADELINE_TYPES.H>

#include <malloc.h>
#include <pspkernel.h>
#include <psppower.h>
#include <pspctrl.h>
#include <pspdebug.h>
#include <pspdisplay.h>
#include <pspsdk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int Lba2Main(int argc, char *argv[]);

extern "C" bool g_pspVsync;

PSP_MODULE_INFO("LBA2ENG", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(PSP_THREAD_ATTR_USER | PSP_THREAD_ATTR_VFPU);
PSP_MAIN_THREAD_STACK_SIZE_KB(512);
/* The rest of the partition stays free for thread stacks and the system. */
PSP_HEAP_SIZE_KB(-3072);
PSP_HEAP_THRESHOLD_SIZE_KB(3072);

extern "C" size_t PspHeapSize(void) { return 36u << 20; }

/* Halves its way to the largest block the heap can still give. */
extern "C" size_t PspLargestFree(void) {
    size_t low = 0, high = 64u << 20;
    while (high - low > 4096) {
        const size_t size = (low + high) / 2;
        void *volatile block = malloc(size);
        if (block) {
            free(block);
            low = size;
        } else {
            high = size;
        }
    }
    return low;
}

namespace {
const char *const RESULTS = "engine-test.txt";
unsigned s_started = 0;
} // namespace

#ifdef USE_SOUND_PSP
extern "C" volatile U32 g_pspAudioMixUs, g_pspAudioMixPeak, g_pspAudioLate;
extern "C" U32 PspAudioWorkerUs(void);

/* What sound cost the processor since the program started. */
static void ReportSound() {
    const unsigned seconds = (sceKernelGetSystemTimeLow() - s_started) / 1000000;
    FILE *out = fopen(RESULTS, "a");
    if (!out)
        return;
    fprintf(out, "sound: %u s played, mixing %u us, music decoding %u us, longest mix %u us, late buffers %u\n",
            seconds, (unsigned)g_pspAudioMixUs, (unsigned)PspAudioWorkerUs(), (unsigned)g_pspAudioMixPeak,
            (unsigned)g_pspAudioLate);
    fclose(out);
}
#else
static void ReportSound() {}
#endif

namespace {
char s_line[1024];
char *s_args[48];
int s_exitCallback = -1;

/* HOME asks the game to quit, as closing a window does elsewhere, so that its settings are
   written. A game that is not listening, in the middle of a load, is stopped after a wait. */
const unsigned LEAVE_WAIT_US = 6000000;
volatile bool s_leave = false;

int ExitCallback(int, int, void *) {
    s_leave = true;
    sceKernelDelayThread(LEAVE_WAIT_US);
    sceKernelExitGame();
    return 0;
}
int CallbackThread(SceSize, void *) {
    const int id = sceKernelCreateCallback("exit", ExitCallback, NULL);
    s_exitCallback = id;
    sceKernelRegisterExitCallback(id);
    sceKernelSleepThreadCB();
    return 0;
}

bool s_timing = false;

/* The same loop on every run: it shows the clock the processor really has. */
unsigned TimedLoop() {
    const unsigned start = sceKernelGetSystemTimeLow();
    unsigned n = 2000000;
    __asm__ volatile(".set push\n.set noreorder\n1: bnez %0,1b\naddiu %0,%0,-1\n.set pop" : "+r"(n));
    return sceKernelGetSystemTimeLow() - start;
}

} // namespace

/* The one place buttons are read. PSP_FAKE_PAD plays pad.txt instead, for an emulator
   run with nobody at the controls: a line is a start and an end in milliseconds and the
   buttons held between them, in hexadecimal; 80000000 stops there and 40000000 is HOME. */
bool g_pspVsync = false;

/* True once, after HOME and the player's yes. */
extern "C" bool PspTakeQuit(void) {
    static bool taken = false;
    if (!s_leave || taken)
        return false;
    taken = true;
    return true;
}

extern "C" void PspReadPad(SceCtrlData *pad) {
    sceCtrlPeekBufferPositive(pad, 1);
#ifdef PSP_FAKE_PAD
    static unsigned script[256][3];
    static int count = -1;
    if (count < 0) {
        count = 0;
        if (FILE *file = fopen("pad.txt", "r")) {
            while (count < 256 && fscanf(file, "%u %u %x", &script[count][0], &script[count][1], &script[count][2]) == 3)
                count++;
            fclose(file);
        }
    }
    const unsigned now = (sceKernelGetSystemTimeLow() - s_started) / 1000;
    pad->Lx = pad->Ly = 128;
    pad->Buttons = 0;
    for (int i = 0; i < count; i++)
        if (now >= script[i][0] && now < script[i][1])
            pad->Buttons |= script[i][2];
    static bool left = false;
    if ((pad->Buttons & 0x40000000) && !left) {
        left = true;
        sceKernelNotifyCallback(s_exitCallback, 0);
    }
    if (pad->Buttons & 0x80000000) // holds the picture for a screenshot
        sceKernelSleepThread();
#endif
}

namespace {
unsigned WaitButton(unsigned wanted) {
    SceCtrlData pad;
    do {
        sceDisplayWaitVblankStart();
        PspReadPad(&pad);
    } while (pad.Buttons & wanted);
    do {
        sceDisplayWaitVblankStart();
        PspReadPad(&pad);
    } while (!(pad.Buttons & wanted));
    return pad.Buttons & wanted;
}

void Finished() {
    if (!s_timing || s_leave)
        return;
    pspDebugScreenInit();
    pspDebugScreenPrintf("\n\n  The timing test is finished.\n\n"
                         "  The results are in engine-test.txt, in this game's folder.\n\n"
                         "  Press X to leave.");
    WaitButton(PSP_CTRL_CROSS);
}

/* A PSP program gets no command line. args.txt beside it, one argument per line,
   is for testing in an emulator. Otherwise the game starts, or the test menu when R is
   held. */
int ReadArguments(char *program) {
    int count = 0;
    s_args[count++] = program;
    const char *name = "args.txt";
    FILE *file = fopen(name, "r");
    SceCtrlData pad;
    PspReadPad(&pad);
    if (!file && !(pad.Buttons & PSP_CTRL_RTRIGGER)) {
        g_pspVsync = true;
        name = "game.txt";
        file = fopen(name, "r");
    } else if (!file) {
        pspDebugScreenInit();
        pspDebugScreenPrintf("\n\n  LBA2 port, test 12: test menu\n\n\n"
                             "  X         Timing test (about 2 minutes, no buttons needed)\n\n"
                             "  Square    Walk around, widescreen\n\n"
                             "  Circle    Walk around, original 4:3 picture\n\n"
                             "  Triangle  Walk around, follow camera (slow)\n\n\n"
                             "  Walking has sound. The timing test has none.\n");
        const unsigned button = WaitButton(PSP_CTRL_CROSS | PSP_CTRL_SQUARE | PSP_CTRL_CIRCLE | PSP_CTRL_TRIANGLE);
        name = button & PSP_CTRL_CROSS ? "timing.txt" : button & PSP_CTRL_SQUARE ? "walk.txt"
                                                    : button & PSP_CTRL_CIRCLE   ? "walk43.txt"
                                                                                 : "follow.txt";
        g_pspVsync = !(button & PSP_CTRL_CROSS);
        s_timing = (button & PSP_CTRL_CROSS) != 0;
        pspDebugScreenPrintf("\n\n  Loading...");
        file = fopen(name, "r");
    }
    if (file) {
        const size_t size = fread(s_line, 1, sizeof(s_line) - 1, file);
        fclose(file);
        s_line[size] = '\0';
        for (char *p = strtok(s_line, "\r\n"); p && count < 47; p = strtok(NULL, "\r\n"))
            s_args[count++] = p;
    }
    if (FILE *out = fopen(RESULTS, s_timing ? "w" : "a")) {
        fprintf(out, "LBA2 port test 12, %s, built %s %s\nfirmware %08x, timed loop %u us, largest free block %u KB\n",
                name, __DATE__, __TIME__, sceKernelDevkitVersion(), TimedLoop(), (unsigned)(PspLargestFree() / 1024));
        fclose(out);
    }
    return count;
}
} // namespace

/* The toolkit's own exit() leaves at once. The engine writes its settings and closes its
   log in atexit handlers, so run them first, as every other system does. */
extern "C" void __call_exitprocs(int code, void *library);
extern "C" void _exit(int code) __attribute__((noreturn));
extern "C" void exit(int code) {
    __call_exitprocs(code, NULL);
    ReportSound();
    fflush(NULL);
    _exit(code);
}

int main(int, char *argv[]) {
    s_started = sceKernelGetSystemTimeLow();
    pspSdkDisableFPUExceptions();
    scePowerSetClockFrequency(333, 333, 166);
    const int thread = sceKernelCreateThread("callbacks", CallbackThread, 0x11, 0x4000, 0, NULL);
    if (thread >= 0)
        sceKernelStartThread(thread, 0, NULL);
    /* The current folder is where the program was started from. */
    if (argv[0] && strchr(argv[0], '/')) {
        char folder[256];
        snprintf(folder, sizeof(folder), "%s", argv[0]);
        *strrchr(folder, '/') = '\0';
        sceIoChdir(folder);
    }
    atexit(Finished);
    const int count = ReadArguments(argv[0]);
    const int result = Lba2Main(count, s_args);
    exit(result);
}
