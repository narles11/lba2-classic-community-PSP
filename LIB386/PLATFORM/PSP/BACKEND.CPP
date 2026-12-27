#include <PLATFORM/PLATFORM.H>
#include "../HOST_OS.H"

#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <pspctrl.h>
#include <pspdisplay.h>
#include <pspgu.h>
#include <pspkernel.h>
#include <psppower.h>

extern "C" void PspReadPad(SceCtrlData *pad);
extern "C" bool g_pspVsync; /* off only while the timing test measures */

namespace {
bool s_initialized = false;
bool s_fullscreen = false;
uint32_t s_width = 0, s_height = 0;
/* The GE reads the indexed frame itself, so nothing 640x480x4 is ever allocated. */
bool s_created = false;
bool s_guReady = false;
uint8_t *s_staging = NULL;
uint32_t s_stagingSize = 0;
unsigned int __attribute__((aligned(64))) s_list[2048];
uint32_t __attribute__((aligned(64))) s_clut[256];
SceCtrlData s_pad;
int s_padHandle; /* its address is the one pad's identity */
uint8_t s_keyboard[PLATFORM_SCANCODE_COUNT] = {};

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
    return true;
}
const int BUFFER_BYTES = 512 * 272 * 2;

void *BufferOffset(int index) { return (void *)(uintptr_t)(index * BUFFER_BYTES); }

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
    s_guReady = true;
}

void Destroy() {
    free(s_staging);
    s_staging = NULL;
    s_stagingSize = 0;
    s_created = false;
    s_width = s_height = 0;
}
void WindowEnd() {
    Destroy();
    if (s_guReady) {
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
bool DisplaySize(uint32_t *width, uint32_t *height) {
    *width = 480;
    *height = 272;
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

/* The GE takes textures up to 512 wide, so a 640-wide frame goes in two halves. */
void DrawPart(const uint8_t *pixels, uint32_t pitch, uint32_t x0, uint32_t x1, uint32_t height,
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

bool Present(const PlatformFrame *frame) {
    if (!frame || !s_created || frame->width != s_width || frame->height != s_height)
        return Fail("Indexed frame does not match PSP presentation surface");
    const uint8_t *pixels = frame->pixels;
    const uint32_t bytes = frame->pitch * frame->height;
    if (((uintptr_t)pixels & 15) || (frame->pitch & 15)) {
        const uint32_t pitch = (frame->width + 15) & ~15u;
        if (s_stagingSize < pitch * frame->height) {
            free(s_staging);
            s_stagingSize = pitch * frame->height;
            s_staging = (uint8_t *)memalign(64, s_stagingSize);
            if (!s_staging) {
                s_stagingSize = 0;
                return Fail("Unable to allocate the PSP presentation copy");
            }
        }
        for (uint32_t y = 0; y < frame->height; ++y)
            memcpy(s_staging + y * pitch, pixels + y * frame->pitch, frame->width);
        pixels = s_staging;
        sceKernelDcacheWritebackRange(pixels, pitch * frame->height);
    } else {
        sceKernelDcacheWritebackRange(pixels, bytes);
    }
    const uint32_t pitch = pixels == s_staging ? (frame->width + 15) & ~15u : frame->pitch;
    for (int i = 0; i < 256; ++i) {
        const uint8_t *rgb = frame->palette_rgb + i * 3;
        s_clut[i] = 0xFF000000u | ((uint32_t)rgb[2] << 16) | ((uint32_t)rgb[1] << 8) | rgb[0];
    }
    sceKernelDcacheWritebackRange(s_clut, sizeof(s_clut));

    /* Keep 4:3 for a 640x480 frame; a 480x272 one fills the screen. */
    const float scaleY = 272.0f / (float)frame->height;
    float scaleX = scaleY;
    if ((float)frame->width * scaleX > 480.0f)
        scaleX = 480.0f / (float)frame->width;
    const float left = (float)(int)((480.0f - (float)frame->width * scaleX) * 0.5f);
    const int filter = frame->height == 272 ? GU_NEAREST : GU_LINEAR;

    sceGuStart(GU_DIRECT, s_list);
    sceGuClear(GU_COLOR_BUFFER_BIT);
    sceGuClutMode(GU_PSM_8888, 0, 0xFF, 0);
    sceGuClutLoad(32, s_clut);
    sceGuTexMode(GU_PSM_T8, 0, 0, GU_FALSE);
    sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGB);
    sceGuTexFilter(filter, filter);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);
    const uint32_t half = frame->width > 512 ? (frame->width / 2) & ~15u : frame->width;
    DrawPart(pixels, pitch, 0, half, frame->height, left, scaleX, scaleY);
    if (half < frame->width)
        DrawPart(pixels, pitch, half, frame->width, frame->height, left, scaleX, scaleY);
    sceGuFinish();
    /* The game draws into this frame again as soon as we return. */
    sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);
    if (g_pspVsync)
        sceDisplayWaitVblankStart();
    sceGuSwapBuffers();
    return true;
}
bool Poll(PlatformEvent *event) {
    if (!event)
        Fail("PSP platform event output is missing");
    return false;
}
const uint8_t *Keyboard() { return s_keyboard; }
uint32_t Keycode(int32_t, uint16_t) {
    Fail("PSP platform has no keyboard layout");
    return 0;
}
const char *KeyName(int32_t) {
    Fail("PSP platform has no keyboard names");
    return "";
}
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
bool Message(PlatformMessageKind, const char *, const char *) {
    return false;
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
    api.window.set_vsync = DeviceMode;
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

