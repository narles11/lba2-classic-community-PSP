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
bool s_testing = false;
char s_gameDir[] = "--game-dir", s_dataFolder[] = "data";
unsigned s_started = 0;
/* The engine's memory plan needs PspHeapSize(); without the 64 MB mode, or on a 32 MB
   PSP-1000, far less is free. */
const size_t NEEDED_FREE = 36u << 20;
} // namespace

#ifdef USE_SOUND_PSP
extern "C" volatile U32 g_pspAudioMixUs, g_pspAudioMixPeak, g_pspAudioLate;
extern "C" U32 PspAudioWorkerUs(void);

/* What sound cost the processor since the program started. */
static void ReportSound() {
    if (!s_testing)
        return;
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
char s_about[160];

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
    } while ((pad.Buttons & wanted) && !s_leave);
    do {
        sceDisplayWaitVblankStart();
        PspReadPad(&pad);
    } while (!(pad.Buttons & wanted) && !s_leave);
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
   held and its files are installed; a release leaves them out. */
int ReadArguments(char *program) {
    int count = 0;
    s_args[count++] = program;
    const char *name = "args.txt";
    FILE *file = fopen(name, "r");
    SceCtrlData pad;
    PspReadPad(&pad);
    if (file)
        s_testing = true;
    else if ((pad.Buttons & PSP_CTRL_RTRIGGER) && (file = fopen("timing.txt", "r")) != NULL) {
        fclose(file);
        s_testing = true;
        pspDebugScreenInit();
        pspDebugScreenPrintf("\n\n  LBA2 port: test menu\n\n\n"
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
    } else {
        g_pspVsync = true;
        s_args[count++] = s_gameDir;
        s_args[count++] = s_dataFolder;
    }
    if (!s_testing)
        return count;
    if (FILE *out = fopen(RESULTS, s_timing ? "w" : "a")) {
        fprintf(out, "%s, %s, built %s %s\n", s_about, name, __DATE__, __TIME__);
        fclose(out);
    }
    return count;
}
} // namespace

/* What a bug report needs to say about the console, for the log. */
extern "C" const char *PspAbout(void) { return s_about; }

/* Plain text on a blank screen, for what must be said when the game cannot draw. It stays
   until Cross is pressed or HOME is answered. */
extern "C" void PspTextScreen(const char *title, const char *text) {
    pspDebugScreenInit();
    pspDebugScreenPrintf("\n\n  %s\n\n\n  ", title);
    for (; *text; text++) {
        pspDebugScreenPrintf(*text == '\n' ? "\n  " : "%c", *text);
    }
    pspDebugScreenPrintf("\n\n\n  Press X to leave.");
    WaitButton(PSP_CTRL_CROSS);
}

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
    const size_t largest = PspLargestFree();
    snprintf(s_about, sizeof(s_about), "PSP port %s, firmware %08x, timed loop %u us, largest free block %u KB",
             LBA2_PSP_VERSION, sceKernelDevkitVersion(), TimedLoop(), (unsigned)(largest / 1024));
    if (largest < NEEDED_FREE) {
        PspTextScreen("Not enough memory",
                      "This game needs a PSP with 64 MB of memory: a PSP-2000,\n"
                      "PSP-3000, PSP Go or PSP Street (E1000).\n"
                      "A PSP-1000 has only 32 MB.\n\n"
                      "If yours is not a PSP-1000, turn on the option for extra memory\n"
                      "in your custom firmware's settings and start the game again.");
        sceKernelExitGame();
        return 0;
    }
    const int count = ReadArguments(argv[0]);
    const int result = Lba2Main(count, s_args);
    exit(result);
}
