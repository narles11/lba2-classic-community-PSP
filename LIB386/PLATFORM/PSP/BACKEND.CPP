#include <PLATFORM/PLATFORM.H>
#include <SYSTEM/LOG.H>
#include "../HOST_OS.H"

#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <pspctrl.h>
#include <pspdisplay.h>
#include <pspdmac.h>
#include <pspge.h>
#include <pspgu.h>
#include <pspkernel.h>
#include <psppower.h>

extern "C" void PspReadPad(SceCtrlData *pad);
extern "C" bool g_pspVsync; /* off only while the timing test measures */
extern "C" bool PspTakeQuit(void);
extern "C" const char *PspAbout(void);
extern "C" void PspTextScreen(const char *title, const char *text);
/* How long the GE took, for the timing report; the game does not wait for it. */
extern "C" {
volatile unsigned g_pspGeTime = 0, g_pspGeCount = 0;
extern unsigned g_pspCardTime, g_pspCardReads;
/* A 320x200 movie picture to show instead of the game's frame, with the frame's palette;
   NULL when none plays. */
const uint8_t *g_pspMovie = NULL;
}

namespace {
bool s_initialized = false;
bool s_fullscreen = false;
uint32_t s_width = 0, s_height = 0;
bool s_created = false;
bool s_guReady = false;
unsigned int __attribute__((aligned(64))) s_list[2048];
uint32_t __attribute__((aligned(64))) s_clut[256];
SceCtrlData s_pad;
int s_padHandle; /* its address is the one pad's identity */
uint8_t s_keyboard[PLATFORM_SCANCODE_COUNT] = {};

/* The scene being entered, until its first frame is shown; -1 otherwise. A frame shown
   before it is loaded still belongs to the scene left. */
int s_scene = -1;
bool s_sceneLoaded = false;
unsigned s_sceneStart, s_sceneCardTime, s_sceneCardReads;

bool Fail(const char *message) { return HostOs_Fail("%s", message); }
bool Ready() { return true; }
void Noop() {}
void AppMetadata(const char *, const char *, const char *) {}
void LogOutput(PlatformLogFn, void *) {}

const char *PlatformName() { return "PSP"; }

bool WindowInit(const char *title) {
    if (title == NULL)
        return Fail("PSP presentation requires a title");
    s_initialized = true;
    Log_Info("%s", PspAbout());
    return true;
}
const int BUFFER_BYTES = 512 * 272 * 2;
const int BUFFERS = 3;
/* The frame the GE reads sits after the screen buffers, in the memory it reads fastest. */
const int FRAME_OFFSET = BUFFERS * BUFFER_BYTES;
const uint32_t FRAME_MAX = 848 * 480;
const uint32_t MOVIE_WIDTH = 320, MOVIE_HEIGHT = 200;

/* One buffer is on screen, one may wait for the next refresh, and one is drawn into. The
   finish and refresh interrupts move a buffer along, so the game never waits for either. */
volatile int s_shown = 1, s_waiting = -1, s_drawing = 0;
volatile unsigned s_started = 0;
volatile bool s_busy = false;
bool s_vsync = true;

void *BufferOffset(int index) { return (void *)(uintptr_t)(index * BUFFER_BYTES); }

void OnFinish(int) {
    s_waiting = s_drawing;
    s_busy = false;
    g_pspGeTime += sceKernelGetSystemTimeLow() - s_started;
    ++g_pspGeCount;
}
void OnRefresh(int, void *) {
    const int next = s_waiting;
    if (next < 0)
        return;
    sceDisplaySetFrameBuf((uint8_t *)sceGeEdramGetAddr() + next * BUFFER_BYTES, 512,
                          PSP_DISPLAY_PIXEL_FORMAT_565, PSP_DISPLAY_SETBUF_IMMEDIATE);
    s_shown = next;
    s_waiting = -1;
}
int FreeBuffer() {
    const int state = sceKernelCpuSuspendIntr();
    int index = 0;
    while (index == s_shown || index == s_waiting)
        ++index;
    sceKernelCpuResumeIntr(state);
    return index;
}

void StartGraphics() {
    if (s_guReady)
        return;
    sceGuInit();
    sceGuStart(GU_DIRECT, s_list);
    sceGuDrawBuffer(GU_PSM_5650, BufferOffset(0), 512);
    sceGuDispBuffer(480, 272, BufferOffset(1), 512);
    sceGuOffset(2048 - 240, 2048 - 136);
    sceGuViewport(2048, 2048, 480, 272);
    sceGuScissor(0, 0, 480, 272);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuClearColor(0);
    sceGuClear(GU_COLOR_BUFFER_BIT);
    sceGuFinish();
    sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);
    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);
    s_shown = 1;
    s_waiting = -1;
    sceGuSetCallback(GU_CALLBACK_FINISH, OnFinish);
    sceKernelRegisterSubIntrHandler(PSP_VBLANK_INT, 0, (void *)OnRefresh, NULL);
    sceKernelEnableSubIntr(PSP_VBLANK_INT, 0);
    s_guReady = true;
}

void Destroy() {
    s_created = false;
    s_width = s_height = 0;
}
void WindowEnd() {
    Destroy();
    if (s_guReady) {
        sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);
        sceKernelDisableSubIntr(PSP_VBLANK_INT, 0);
        sceKernelReleaseSubIntrHandler(PSP_VBLANK_INT, 0);
        sceGuSetCallback(GU_CALLBACK_FINISH, NULL);
        sceGuDisplay(GU_FALSE);
        sceGuTerm();
        s_guReady = false;
    }
    s_initialized = false;
    s_fullscreen = false;
}
bool Initialized() { return s_initialized; }
bool Resize(uint32_t width, uint32_t height, bool) {
    if (!s_initialized || width == 0 || height == 0 || width > 1024 || height > 512)
        return Fail("Invalid PSP presentation dimensions or lifecycle");
    s_width = width;
    s_height = height;
    s_created = true;
    return true;
}
bool Create(uint32_t width, uint32_t height, bool fullscreen) {
    if (s_created)
        return Fail("PSP presentation surface already exists");
    if (!Resize(width, height, false))
        return false;
    StartGraphics();
    s_fullscreen = fullscreen;
    return true;
}
bool Size(int32_t *width, int32_t *height) {
    if (!s_created || width == NULL || height == NULL)
        return Fail("PSP presentation surface is unavailable");
    *width = (int32_t)s_width;
    *height = (int32_t)s_height;
    return true;
}
/* The largest frame Present shrinks onto the 480x272 screen, and its shape: the engine
   offers the player what fits a display, and starts in the widest. */
bool DisplaySize(uint32_t *width, uint32_t *height) {
    *width = 848;
    *height = 480;
    return true;
}
void Coordinates(int32_t x, int32_t y, int32_t *sx, int32_t *sy) {
    if (!sx || !sy) {
        Fail("Invalid PSP presentation coordinate outputs");
        return;
    }
    *sx = s_width ? (x < 0 ? 0 : x >= (int32_t)s_width ? (int32_t)s_width - 1
                                                       : x)
                  : x;
    *sy = s_height ? (y < 0 ? 0 : y >= (int32_t)s_height ? (int32_t)s_height - 1
                                                         : y)
                   : y;
}
void Fullscreen(bool enabled) { s_fullscreen = enabled; }
bool RequestedFullscreen() { return s_fullscreen; }
bool ActualFullscreen() { return false; }
void DeviceMode(bool) {}
bool PresentFilter(PlatformPresentFilter) { return true; }

struct Vertex {
    float u, v;
    float x, y, z;
};

/* The GE's texture cache holds a narrow strip of a plain bitmap, and a wide sprite
   refills it on every line. The widest strip up to 60 texels that covers whole screen
   pixels, so none starts between two: 60 in a 640x480 frame (34 pixels), 53 in an
   848x480 one (30 pixels). */
uint32_t StripWidth(float scale) {
    for (uint32_t width = 60; width >= 32; --width) {
        const float pixels = (float)width * scale;
        const float off = pixels - (float)(int)(pixels + 0.5f);
        if (off > -0.01f && off < 0.01f)
            return width;
    }
    return 60;
}

void DrawStrip(const uint8_t *pixels, uint32_t pitch, uint32_t x0, uint32_t x1, uint32_t height,
               float left, float scaleX, float scaleY) {
    const uint32_t base = x0 & ~15u;
    sceGuTexImage(0, 512, 512, pitch, pixels + base);
    Vertex *v = (Vertex *)sceGuGetMemory(2 * sizeof(Vertex));
    v[0].u = (float)(x0 - base);
    v[0].v = 0.0f;
    v[0].x = left + (float)x0 * scaleX;
    v[0].y = 0.0f;
    v[0].z = 0.0f;
    v[1].u = (float)(x1 - base);
    v[1].v = (float)height;
    v[1].x = left + (float)x1 * scaleX;
    v[1].y = (float)height * scaleY;
    v[1].z = 0.0f;
    sceGuDrawArray(GU_SPRITES, GU_TEXTURE_32BITF | GU_VERTEX_32BITF | GU_TRANSFORM_2D, 2, 0, v);
}

void SetVSync(bool enabled) { s_vsync = enabled; }

/* A movie's picture into the GE's copy. The GE enlarges it, and blends the last column
   and row with what lies past them: the same again, not the next row or an old frame. */
void CopyMovie(uint8_t *copy, uint32_t pitch, const PlatformFrame *frame) {
    for (uint32_t y = 0; y <= frame->height; ++y) {
        const uint32_t from = y < frame->height ? y : y - 1;
        memcpy(copy, frame->pixels + from * frame->pitch, frame->width);
        copy[frame->width] = copy[frame->width - 1];
        copy += pitch;
    }
}

/* How long the player waited for a scene, and for the memory card in it. */
void ReportScene() {
    if (s_scene < 0 || !s_sceneLoaded)
        return;
    Log_Info("[LOAD] scene %d: %u ms, memory card %u ms in %u reads", s_scene,
             (sceKernelGetSystemTimeLow() - s_sceneStart) / 1000,
             (g_pspCardTime - s_sceneCardTime) / 1000, g_pspCardReads - s_sceneCardReads);
    s_scene = -1;
}

bool Present(const PlatformFrame *frame) {
    ReportScene();
    if (!frame || !s_created || frame->width != s_width || frame->height != s_height)
        return Fail("Indexed frame does not match PSP presentation surface");
    PlatformFrame movie;
    if (g_pspMovie) {
        movie = *frame;
        movie.pixels = g_pspMovie;
        movie.width = movie.pitch = MOVIE_WIDTH;
        movie.height = MOVIE_HEIGHT;
        frame = &movie;
    }
    const uint32_t pitch = g_pspMovie ? MOVIE_WIDTH + 16 : (frame->width + 15) & ~15u;
    if (pitch * frame->height > FRAME_MAX)
        return Fail("Frame is too large for the PSP presentation copy");

    /* The previous frame's list, palette and copy are the GE's until it finishes. */
    sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);
    while (s_busy)
        sceKernelDelayThread(50);
    /* One frame ahead of the screen is enough: this is what holds the game to 60. */
    while (g_pspVsync && s_vsync && s_waiting >= 0)
        sceDisplayWaitVblankStart();
    s_drawing = FreeBuffer();

    uint8_t *copy = (uint8_t *)sceGeEdramGetAddr() + FRAME_OFFSET;
    if (g_pspMovie) {
        CopyMovie(copy, pitch, frame);
    } else if (frame->pitch == pitch) {
        sceKernelDcacheWritebackAll();
        sceDmacMemcpy(copy, frame->pixels, pitch * frame->height);
    } else {
        for (uint32_t y = 0; y < frame->height; ++y)
            memcpy(copy + y * pitch, frame->pixels + y * frame->pitch, frame->width);
    }
    for (int i = 0; i < 256; ++i) {
        const uint8_t *rgb = frame->palette_rgb + i * 3;
        s_clut[i] = 0xFF000000u | ((uint32_t)rgb[2] << 16) | ((uint32_t)rgb[1] << 8) | rgb[0];
    }
    sceKernelDcacheWritebackAll();

    /* Keep 4:3 for a 640x480 frame and a movie its own shape; 848x480 and 480x272 fill
       the screen. */
    const float scaleY = 272.0f / (float)frame->height;
    float scaleX = scaleY;
    if ((float)frame->width * scaleX > 480.0f)
        scaleX = 480.0f / (float)frame->width;
    const float left = (float)(int)((480.0f - (float)frame->width * scaleX) * 0.5f);
    const int filter = frame->height == 272 ? GU_NEAREST : GU_LINEAR;

    s_started = sceKernelGetSystemTimeLow();
    s_busy = true;
    sceGuStart(GU_DIRECT, s_list);
    sceGuDrawBufferList(GU_PSM_5650, BufferOffset(s_drawing), 512);
    sceGuClear(GU_COLOR_BUFFER_BIT);
    sceGuClutMode(GU_PSM_8888, 0, 0xFF, 0);
    sceGuClutLoad(32, s_clut);
    sceGuTexMode(GU_PSM_T8, 0, 0, GU_FALSE);
    sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGB);
    sceGuTexFilter(filter, filter);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
    const uint32_t strip = StripWidth(scaleX);
    for (uint32_t x = 0; x < frame->width; x += strip) {
        const uint32_t end = x + strip < frame->width ? x + strip : frame->width;
        DrawStrip(copy, pitch, x, end, frame->height, left, scaleX, scaleY);
    }
    sceGuFinish();
    return true;
}
bool Poll(PlatformEvent *event) {
    if (!event)
        return Fail("PSP platform event output is missing");
    if (!PspTakeQuit())
        return false;
    memset(event, 0, sizeof(*event));
    event->type = PLATFORM_EVENT_QUIT;
    return true;
}
const uint8_t *Keyboard() { return s_keyboard; }
uint32_t Keycode(int32_t, uint16_t) {
    Fail("PSP platform has no keyboard layout");
    return 0;
}
/* The keyboard page asks for every key's name, so an empty one is no error to log. */
const char *KeyName(int32_t) { return ""; }
uint16_t Modifiers() { return 0; }
uint32_t *Gamepads(int32_t *count) {
    if (!count) {
        Fail("PSP platform gamepad count output is missing");
        return NULL;
    }
    uint32_t *ids = (uint32_t *)calloc(2, sizeof(uint32_t));
    if (!ids) {
        Fail("Unable to allocate the gamepad list");
        return NULL;
    }
    ids[0] = 1;
    *count = 1;
    return ids;
}
bool InitPads() {
    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
    return true;
}
PlatformGamepad *OpenPad(uint32_t) { return (PlatformGamepad *)&s_padHandle; }
void ClosePad(PlatformGamepad *) {}
const char *PadName(PlatformGamepad *) { return "PSP"; }
PlatformGamepadKind PadKind(PlatformGamepad *) { return PLATFORM_GAMEPAD_KIND_PLAYSTATION; }
bool PadButton(PlatformGamepad *, PlatformGamepadButton button) {
    uint32_t bit = 0;
    switch (button) {
    case PLATFORM_GAMEPAD_BUTTON_SOUTH: bit = PSP_CTRL_CROSS; break;
    case PLATFORM_GAMEPAD_BUTTON_EAST: bit = PSP_CTRL_CIRCLE; break;
    case PLATFORM_GAMEPAD_BUTTON_WEST: bit = PSP_CTRL_SQUARE; break;
    case PLATFORM_GAMEPAD_BUTTON_NORTH: bit = PSP_CTRL_TRIANGLE; break;
    case PLATFORM_GAMEPAD_BUTTON_BACK: bit = PSP_CTRL_SELECT; break;
    case PLATFORM_GAMEPAD_BUTTON_START: bit = PSP_CTRL_START; break;
    case PLATFORM_GAMEPAD_BUTTON_LEFT_SHOULDER: bit = PSP_CTRL_LTRIGGER; break;
    case PLATFORM_GAMEPAD_BUTTON_RIGHT_SHOULDER: bit = PSP_CTRL_RTRIGGER; break;
    default: return false;
    }
    return (s_pad.Buttons & bit) != 0;
}
/* The d-pad walks, as the nub does: the engine reads walking from the left stick, and
   gives a pad's d-pad to shortcuts a PSP has no buttons to spare for. */
int16_t PadAxis(PlatformGamepad *, PlatformGamepadAxis axis) {
    const uint32_t low = axis == PLATFORM_GAMEPAD_AXIS_LEFTX ? PSP_CTRL_LEFT : PSP_CTRL_UP;
    const uint32_t high = axis == PLATFORM_GAMEPAD_AXIS_LEFTX ? PSP_CTRL_RIGHT : PSP_CTRL_DOWN;
    if (axis != PLATFORM_GAMEPAD_AXIS_LEFTX && axis != PLATFORM_GAMEPAD_AXIS_LEFTY)
        return 0;
    if (s_pad.Buttons & low)
        return -32768;
    if (s_pad.Buttons & high)
        return 32767;
    if (axis == PLATFORM_GAMEPAD_AXIS_LEFTX)
        return (int16_t)(((int)s_pad.Lx - 128) * 256);
    if (axis == PLATFORM_GAMEPAD_AXIS_LEFTY)
        return (int16_t)(((int)s_pad.Ly - 128) * 256);
    return 0;
}
/* No button is pressed in the timing test, so nothing else keeps the console awake. */
void Pump() {
    scePowerTick(0);
    PspReadPad(&s_pad);
}
const char *Home() {
#ifdef _WIN32
    const char *path = getenv("USERPROFILE");
#else
    const char *path = getenv("HOME");
#endif
    if (!path || !*path) {
        Fail("Home directory is unavailable");
        return NULL;
    }
    return path;
}
char *Preferences(const char *, const char *) {
    const char *base = HostOs_BasePath();
    if (!base)
        return NULL;
    char path[1100];
    snprintf(path, sizeof(path), "%suser/", base);
    return HostOs_MakeDirectory(path) ? HostOs_Copy(path) : NULL;
}
bool Message(PlatformMessageKind, const char *title, const char *message) {
    if (!title || !message)
        return Fail("PSP message requires a title and a text");
    PspTextScreen(title, message);
    return true;
}
PlatformFolderDialog *BeginDialog(const char *) {
    Fail("PSP platform has no folder-dialog service");
    return NULL;
}
PlatformDialogResult PollDialog(PlatformFolderDialog *, const char **) {
    Fail("PSP platform has no folder-dialog service");
    return PLATFORM_DIALOG_ERROR;
}
void EndDialog(PlatformFolderDialog *dialog) {
    if (dialog)
        Fail("PSP platform cannot release a foreign folder dialog");
}
bool SetClipboard(const char *) { return Fail("PSP platform has no clipboard"); }
char *GetClipboard() {
    Fail("PSP platform has no clipboard");
    return NULL;
}

/* No OpenGL or GPU-device surface on this host: the window stays software. */
bool Surface(PlatformSurfaceKind kind) {
    return kind == PLATFORM_SURFACE_SOFTWARE ? true : Fail("PSP platform has no OpenGL or GPU-device surface");
}
PlatformSurfaceKind CurrentSurface() { return PLATFORM_SURFACE_SOFTWARE; }
bool DrawableSize(uint32_t *width, uint32_t *height) {
    int32_t w = 0, h = 0;
    if (width == NULL || height == NULL || !Size(&w, &h))
        return false;
    *width = (uint32_t)w;
    *height = (uint32_t)h;
    return true;
}
const struct GpuRendererBackend *NoGpuRenderer() { return NULL; }
bool NoGLContext() { return Fail("PSP platform has no OpenGL context"); }
bool NoHiddenWindow() { return Fail("PSP platform has no GPU renderer to run in a hidden window"); }
void NoGLAction() {}
void *NoGLProc(const char *) {
    Fail("PSP platform has no OpenGL context");
    return NULL;
}
bool NoGLInterval(int32_t) { return Fail("PSP platform has no OpenGL context"); }

PlatformInterface Interface() {
    PlatformInterface api = {};
    api.name = "psp";
    api.capabilities.keyboard = true; /* the harness presses its keys */
    api.system.set_app_metadata = AppMetadata;
    api.system.init = Ready;
    api.system.shutdown = WindowEnd;
    api.system.set_headless = Ready;
    api.system.set_hidden_window = NoHiddenWindow;
    api.system.get_error = HostOs_Error;
    api.system.clear_error = HostOs_ClearError;
    api.system.ticks_ms = HostOs_Ticks;
    api.system.delay_ms = HostOs_Delay;
    api.system.performance_counter = HostOs_Counter;
    api.system.performance_frequency = HostOs_Frequency;
    api.system.thread_id = HostOs_ThreadID;
    api.system.cpu_count = HostOs_CPUCount;
    api.system.ram_mb = HostOs_RAM;
    api.system.platform_name = PlatformName;
    api.system.set_log_output = LogOutput;
    api.events.init = Ready;
    api.events.shutdown = Noop;
    api.events.pump = Pump;
    api.events.poll = Poll;
    api.window.init = WindowInit;
    api.window.shutdown = WindowEnd;
    api.window.initialized = Initialized;
    api.window.create = Create;
    api.window.destroy = Destroy;
    api.window.resize = Resize;
    api.window.size = Size;
    api.window.display_size = DisplaySize;
    api.window.primary_display_size = DisplaySize;
    api.window.surface_coords = Coordinates;
    api.window.set_fullscreen = Fullscreen;
    api.window.get_fullscreen = RequestedFullscreen;
    api.window.is_fullscreen = ActualFullscreen;
    api.window.set_vsync = SetVSync;
    api.window.set_present_filter = PresentFilter;
    api.window.set_relative_mouse = DeviceMode;
    api.window.set_mouse_grab = DeviceMode;
    api.window.present = Present;
    api.window.set_surface = Surface;
    api.window.surface = CurrentSurface;
    api.window.drawable_size = DrawableSize;
    api.window.gpu_renderer = NoGpuRenderer;
    api.gl.create_context = NoGLContext;
    api.gl.destroy_context = NoGLAction;
    api.gl.make_current = NoGLContext;
    api.gl.proc_address = NoGLProc;
    api.gl.swap = NoGLAction;
    api.gl.set_swap_interval = NoGLInterval;
    api.input.keyboard_state = Keyboard;
    api.input.keycode = Keycode;
    api.input.scancode_name = KeyName;
    api.input.modifiers = Modifiers;
    api.input.text_input = DeviceMode;
    api.input.cursor_visible = DeviceMode;
    api.input.init_gamepads = InitPads;
    api.input.shutdown_gamepads = Noop;
    api.input.gamepads = Gamepads;
    api.input.open_gamepad = OpenPad;
    api.input.close_gamepad = ClosePad;
    api.input.gamepad_name = PadName;
    api.input.gamepad_kind = PadKind;
    api.input.gamepad_button = PadButton;
    api.input.gamepad_axis = PadAxis;
    api.host.base_path = HostOs_BasePath;
    api.host.current_directory = HostOs_CurrentDirectory;
    api.host.pref_path = Preferences;
    api.host.home_path = Home;
    api.host.create_directory = HostOs_MakeDirectory;
    api.host.remove_path = HostOs_Remove;
    api.host.message_box = Message;
    api.host.begin_folder_dialog = BeginDialog;
    api.host.poll_folder_dialog = PollDialog;
    api.host.end_folder_dialog = EndDialog;
    api.host.set_clipboard = SetClipboard;
    api.host.get_clipboard = GetClipboard;
    api.host.free_memory = free;
    return api;
}
} // namespace

extern "C" const PlatformInterface g_platform = Interface();

extern "C" void PspSceneStart(int scene) {
    s_scene = scene;
    s_sceneLoaded = false;
    s_sceneStart = sceKernelGetSystemTimeLow();
    s_sceneCardTime = g_pspCardTime;
    s_sceneCardReads = g_pspCardReads;
}
extern "C" void PspSceneLoaded(void) { s_sceneLoaded = true; }
