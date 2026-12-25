#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <switch.h>
#include <switch/nvidia/address_space.h>
#include <switch/nvidia/map.h>
#include <switch/runtime/nxlink.h>

#include "gpu.h"

static int g_vn_romfs_mounted = 0;

/* Redirect stdout/stderr to an `nxlink -s` host when one is listening. */
void userAppInit(void) {
    socketInitializeDefault();
    nxlinkStdio();
    hidInitializeTouchScreen();
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
}

void userAppExit(void) {
    socketExit();
    if (g_vn_romfs_mounted) {
        romfsExit();
        g_vn_romfs_mounted = 0;
    }
}
extern void __nx_win_exit(void);

void __appExit(void) {
    /* Same hook order as libnx's default __appExit (and krkr Switch):
       release the default NWindow / VI layer before the other services. */
    if (g_vn_romfs_mounted) {
        romfsExit();
        g_vn_romfs_mounted = 0;
    }
    __nx_win_exit();
    fsdevUnmountAll();
    fsExit();
    timeExit();
    hidExit();
    appletExit();
    smExit();
    socketExit();
}

/* Return to the vnrun frontend after the game exits: hbmenu's loader chain-
   loads whatever envSetNextLoad() names once the current NRO ends. */
static int vn_file_is_regular(const char *p) {
    struct stat st;
    return p && p[0] && stat(p, &st) == 0 && S_ISREG(st.st_mode);
}
static void vn_switch_return_to_frontend(const char *self_path) {
    if (!envHasNextLoad()) return;
    char dir[640];
    dir[0] = 0;
    if (self_path && self_path[0]) {
        const char *slash = strrchr(self_path, '/');
        if (slash) {
            size_t n = (size_t)(slash - self_path);
            if (n >= sizeof(dir)) n = sizeof(dir) - 1;
            memcpy(dir, self_path, n);
            dir[n] = 0;
        }
    }
    int want_debug = 0;
    if (self_path) {
        const char *b = strrchr(self_path, '/');
        b = b ? b + 1 : self_path;
        if (strstr(b, "debug")) want_debug = 1;
    }
    static const char *const names[4] = {
        "vnrun.nro", "vnrun-debug.nro",
        "vnrun_switch.nro", "vnrun_switch-debug.nro"
    };
    /* debug kernels prefer the debug frontend, normal kernels prefer vnrun.nro */
    static const int order_norm[4] = { 0, 1, 2, 3 };
    static const int order_dbg[4] = { 1, 0, 3, 2 };
    const int *ord = want_debug ? order_dbg : order_norm;
    /* derive the parent directory cleanly (strip a trailing "/kernels");
       never pass a path containing ".." to envSetNextLoad */
    char parent[640];
    parent[0] = 0;
    if (dir[0]) {
        size_t dl = strlen(dir);
        const char *ks = "/kernels";
        size_t kl = strlen(ks);
        if (dl > kl && strcmp(dir + dl - kl, ks) == 0) {
            size_t n = dl - kl;
            if (n >= sizeof(parent)) n = sizeof(parent) - 1;
            memcpy(parent, dir, n); parent[n] = 0;
        } else {
            const char *s2 = strrchr(dir, '/');
            if (s2 && s2 != dir) {
                size_t n = (size_t)(s2 - dir);
                if (n >= sizeof(parent)) n = sizeof(parent) - 1;
                memcpy(parent, dir, n); parent[n] = 0;
            }
        }
    }
    const char *dirs[4] = { dir, parent, "sdmc:/switch/vnrun", "sdmc:/switch" };
    char cand[800];
    char front[800];
    front[0] = 0;
    for (int d = 0; d < 4 && !front[0]; ++d) {
        if (!dirs[d] || !dirs[d][0]) continue;
        for (int i = 0; i < 4 && !front[0]; ++i) {
            snprintf(cand, sizeof(cand), "%s/%s", dirs[d], names[ord[i]]);
            if (vn_file_is_regular(cand)) { snprintf(front, sizeof(front), "%s", cand); break; }
        }
    }
    if (!front[0]) {
        const char *fb = "sdmc:/switch/vnrun/vnrun.nro";
        if (vn_file_is_regular(fb)) snprintf(front, sizeof(front), "%s", fb);
    }
    if (!front[0]) return;
    char args[900];
    snprintf(args, sizeof(args), "\"%s\"", front);
    envSetNextLoad(front, args);
}

// libnx's default heap takes all the memory the process may use: the Rust
// VM, the decoded images and the movie frames, and deko3d's memory blocks,
// which it allocates from the same heap.

enum {
    // A 20 ms buffer and six queued buffers tolerate decode/GPU stalls of up
    // to roughly 120 ms without audren underflowing. The old 4 × 10 ms queue
    // was audible as periodic crackle whenever Ryujinx stalled a frame.
    AudioBufferFrames = 960,
    AudioBufferCount = 6,
    // audrv memory pools must begin and end on page boundaries. Each active
    // buffer still submits only AudioBufferFrames; this tail makes every slot
    // exactly one 4 KiB page, for a 24 KiB pool.
    AudioBufferStorageFrames = 1024,
};
static AudioDriver audio_driver;
static AudioDriverWaveBuf audio_wavebufs[AudioBufferCount];
static int16_t audio_buffers[AudioBufferCount][AudioBufferStorageFrames * 2]
    __attribute__((aligned(0x1000)));
static bool audio_renderer_initialized;
static bool audio_driver_initialized;
static char player_error[0x800];

/* Rust reports recoverable errors to the native shell, which keeps the
 * message visible until the player dismisses the system dialog. */
void siglus_switch_set_error(const char* message) {
    snprintf(player_error, sizeof(player_error), "%s", message);
}

static void show_player_error(const char* message) {
    const char* details = "Siglus Switch could not continue.\n\nLog: sdmc:/switch/siglus_rs/siglus_switch.log";
    Result rc;
    // Application errors require full application mode on current firmware.
    // Homebrew launched as an applet must use the system variant instead.
    if (appletGetAppletType() == AppletType_Application) {
        ErrorApplicationConfig config;
        rc = errorApplicationCreate(&config, message, details);
        if (R_SUCCEEDED(rc)) rc = errorApplicationShow(&config);
    } else {
        ErrorSystemConfig config;
        rc = errorSystemCreate(&config, message, details);
        if (R_SUCCEEDED(rc)) rc = errorSystemShow(&config);
    }
    if (R_FAILED(rc)) {
        fprintf(stderr, "Could not show error dialog: 0x%08x\n%s\n", rc, message);
    }
}

/* Rust owns the existing SiglusHost/SceneVm.  libnx owns the process and
 * presentation lifetime; no desktop event loop or WGPU object is involved. */
extern void* siglus_switch_engine_create(const char* project_dir, uint32_t width, uint32_t height);
extern bool siglus_switch_engine_step(void* host, uint32_t dt_ms);
extern void siglus_switch_engine_gamepad(void* host, uint8_t button, bool down);
extern void siglus_switch_engine_move_pointer(void* host, int32_t x, int32_t y, double seconds);
extern void siglus_switch_engine_touch(void* host, int32_t phase, double x, double y);
extern void siglus_switch_engine_destroy(void* host);
extern void siglus_switch_engine_flush(void* host);
extern void siglus_switch_engine_stop_prefetch(void);
extern void siglus_switch_engine_wait_workers(void);
extern void siglus_switch_audio_drain_stopped(void);
extern void siglus_switch_audio_render_i16(int16_t* dst, size_t frames);

/* A packaged game is self-contained: prefer its RomFS payload.  Keeping the
 * SD-card location as a fallback also preserves the small-NRO deployment
 * workflow for developers and for games that are too large for one file. */
static const char* const RomfsGameRoot = "romfs:/game";
static const char* const SdmcGameRoot = "sdmc:/switch/siglus_rs/game";

/* Keep startup diagnostics usable even when Rust's stdio implementation is
 * unavailable on a particular Horizon loader/emulator. */
void siglus_switch_log_message(const char* message) {
    fputs(message, stderr);
    FILE* const file = fopen("sdmc:/switch/siglus_rs/siglus_switch.log", "ab");
    if (file == NULL) return;
    fputs(message, file);
    fclose(file);
}

static void log_startup_result(const char* operation, Result result) {
    char message[96];
    snprintf(message, sizeof(message), "siglus_switch: %s rc=0x%08x\n",
             operation, (unsigned int) result);
    fputs(message, stderr);
    siglus_switch_log_message(message);
}

/* Preserve the Horizon Result that deko3d otherwise compresses to
 * DkResult_Fail.  The wrappers are link-time only; all calls still go to the
 * standard libnx implementation. */
extern Result __real_nvMapCreate(NvMap* map, void* cpu_address, u32 size,
                                 u32 alignment, NvKind kind, bool cached);
extern Result __real_nvAddressSpaceMap(NvAddressSpace* address_space, u32 handle,
                                       bool cached, NvKind kind, iova_t* output);

Result __wrap_nvMapCreate(NvMap* map, void* cpu_address, u32 size, u32 alignment,
                          NvKind kind, bool cached) {
    Result rc = __real_nvMapCreate(map, cpu_address, size, alignment, kind, cached);
    /* Every GPU memory block maps; only failures are worth the SD write. */
    if (R_FAILED(rc)) log_startup_result("nvMapCreate", rc);
    return rc;
}

Result __wrap_nvAddressSpaceMap(NvAddressSpace* address_space, u32 handle,
                                bool cached, NvKind kind, iova_t* output) {
    Result rc = __real_nvAddressSpaceMap(address_space, handle, cached, kind, output);
    if (R_FAILED(rc)) log_startup_result("nvAddressSpaceMap", rc);
    return rc;
}

static const char* select_game_root(void) {
    /* RomFS is case-sensitive while PC game data occasionally spells the
       scene package differently; the Rust engine resolves case on its own,
       so the shell only probes the common spellings for the root choice. */
    static const char* const scene_packages[] = {
        "romfs:/game/Scene.pck",
        "romfs:/game/scene.pck",
    };
    for (size_t i = 0; i < sizeof(scene_packages) / sizeof(scene_packages[0]); ++i) {
        FILE* const scene_package = fopen(scene_packages[i], "rb");
        if (scene_package != NULL) {
            fclose(scene_package);
            return RomfsGameRoot;
        }
    }
    return SdmcGameRoot;
}

void siglus_switch_random_fill(void* buffer, size_t length) {
    /* Called by Rust's getrandom on every fresh worker thread (HashMap seeds);
       never log per call: this used to fopen/fclose on the SD card. */
    randomGet(buffer, length);
}

/* Rust's newlib std build uses these Unix-shaped hooks.  Horizon has neither
 * Linux getrandom(2) nor POSIX sysconf(3), so map them to the equivalent
 * libnx primitives in the native shell. */
long getrandom(void* buffer, size_t length, unsigned int flags) {
    (void) flags;
    siglus_switch_random_fill(buffer, length);
    return (long) length;
}

long sysconf(int name) {
    (void) name;
    return 4096;
}

/* `-render=vulkan` / `-render=deko3d` is appended by the vnrun settings page
 * (same convention as the krkr kernel).  Anything unknown keeps the default
 * deko3d renderer. */
static SiglusGpuBackend backend_from_value(const char* value) {
    if (!value) return SiglusGpuBackend_Deko3d;
    if (strcasecmp(value, "vulkan") == 0 || strcasecmp(value, "vk") == 0)
        return SiglusGpuBackend_Vulkan;
    return SiglusGpuBackend_Deko3d;
}

static SiglusGpuBackend select_render_backend_arg(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        const char* arg = argv[i];
        if (!arg) continue;
        const char* value = NULL;
        if (strncmp(arg, "-render=", 8) == 0) value = arg + 8;
        else if (strncmp(arg, "--render=", 9) == 0) value = arg + 9;
        else if (strcmp(arg, "-render") == 0 && i + 1 < argc) value = argv[i + 1];
        else {
            /* Some loaders hand the whole --args string over as one argv. */
            const char* inline_flag = strstr(arg, "-render=");
            if (inline_flag) value = inline_flag + 8;
        }
        if (!value) continue;
        char mode[16];
        size_t n = 0;
        while (value[n] && value[n] != ' ' && n + 1 < sizeof(mode)) {
            mode[n] = value[n];
            ++n;
        }
        mode[n] = 0;
        return backend_from_value(mode);
    }
    return SiglusGpuBackend_Deko3d;
}

static void start_audio_thread(void);
static void stop_audio_thread(void);

static void initialize_audio(void) {
    static const AudioRendererConfig config = {
        .output_rate = AudioRendererOutputRate_48kHz,
        // audrv allocates one driver channel per configured voice slot. The
        // Kira bridge submits one stereo voice, so it needs two channels even
        // though we only use voice ID 0.
        .num_voices = 2,
        .num_effects = 0,
        .num_sinks = 1,
        .num_mix_objs = 1,
        .num_mix_buffers = 2,
    };
    const Result audren_rc = audrenInitialize(&config);
    if (R_FAILED(audren_rc)) {
        log_startup_result("audrenInitialize", audren_rc);
        return;
    }
    audio_renderer_initialized = true;
    const Result audrv_rc = audrvCreate(&audio_driver, &config, 2);
    if (R_FAILED(audrv_rc)) {
        log_startup_result("audrvCreate", audrv_rc);
        return;
    }
    audio_driver_initialized = true;
    armDCacheFlush(audio_buffers, sizeof(audio_buffers));
    const int pool = audrvMemPoolAdd(&audio_driver, audio_buffers, sizeof(audio_buffers));
    if (pool < 0) {
        siglus_switch_log_message("siglus_switch: audrvMemPoolAdd failed\n");
        return;
    }
    if (!audrvMemPoolAttach(&audio_driver, pool)) {
        siglus_switch_log_message("siglus_switch: audrvMemPoolAttach failed\n");
        return;
    }
    static const u8 sink_channels[] = { 0, 1 };
    audrvDeviceSinkAdd(&audio_driver, AUDREN_DEFAULT_DEVICE_NAME, 2, sink_channels);
    // Commit the memory pool and output sink before creating a voice. libnx's
    // driver does not expose the attached pool to voice setup until this update.
    const Result initial_update_rc = audrvUpdate(&audio_driver);
    if (R_FAILED(initial_update_rc)) {
        log_startup_result("audrvUpdate(pool)", initial_update_rc);
        return;
    }
    const Result start_rc = audrenStartAudioRenderer();
    if (R_FAILED(start_rc)) {
        log_startup_result("audrenStartAudioRenderer", start_rc);
        return;
    }
    if (!audrvVoiceInit(&audio_driver, 0, 2, PcmFormat_Int16, 48000)) {
        siglus_switch_log_message("siglus_switch: audrvVoiceInit failed\n");
        return;
    }
    audrvVoiceSetDestinationMix(&audio_driver, 0, AUDREN_FINAL_MIX_ID);
    audrvVoiceSetMixFactor(&audio_driver, 0, 1.0f, 0, 0);
    audrvVoiceSetMixFactor(&audio_driver, 0, 1.0f, 1, 1);
    audrvVoiceStart(&audio_driver, 0);
    const Result voice_update_rc = audrvUpdate(&audio_driver);
    if (R_FAILED(voice_update_rc)) {
        log_startup_result("audrvUpdate(voice)", voice_update_rc);
        return;
    }
    siglus_switch_log_message("siglus_switch: audio-ready\n");
    start_audio_thread();
}

static void pump_audio(void) {
    if (!audio_driver_initialized) return;
    for (unsigned i = 0; i < AudioBufferCount; ++i) {
        AudioDriverWaveBuf* wavebuf = &audio_wavebufs[i];
        if (wavebuf->state != AudioDriverWaveBufState_Free &&
            wavebuf->state != AudioDriverWaveBufState_Done) continue;
        siglus_switch_audio_render_i16(audio_buffers[i], AudioBufferFrames);
        armDCacheFlush(audio_buffers[i], sizeof(audio_buffers[i]));
        wavebuf->data_raw = audio_buffers[i];
        wavebuf->size = (size_t) AudioBufferFrames * 2 * sizeof(int16_t);
        wavebuf->start_sample_offset = 0;
        wavebuf->end_sample_offset = AudioBufferFrames;
        wavebuf->is_looping = false;
        audrvVoiceAddWaveBuf(&audio_driver, 0, wavebuf);
    }
    audrvUpdate(&audio_driver);
}

static Thread g_audio_thread;
static u8 g_audio_thread_stack[0x4000] __attribute__((aligned(0x1000)));
static volatile bool g_audio_thread_run;
static bool g_audio_thread_started;

/* The audren queue holds 6 x 20 ms buffers; pumping it from the main loop
 * starved the mixer whenever a VM command blocked the main thread for a
 * texture read or decode (audible BGM gap on UI clicks).  The pump now runs
 * on its own core so main-thread stalls no longer interrupt playback. */
static void audio_thread_main(void* arg) {
    (void) arg;
    while (g_audio_thread_run) {
        pump_audio();
        svcSleepThread(5 * 1000 * 1000);
    }
}

static void start_audio_thread(void) {
    if (g_audio_thread_started || !audio_driver_initialized) return;
    g_audio_thread_run = true;
    const Result rc = threadCreate(&g_audio_thread, audio_thread_main, NULL, g_audio_thread_stack,
                                   sizeof(g_audio_thread_stack), 0x20, 2);
    if (R_FAILED(rc)) {
        log_startup_result("threadCreate(audio)", rc);
        g_audio_thread_run = false;
        return;
    }
    const Result start_rc = threadStart(&g_audio_thread);
    if (R_FAILED(start_rc)) {
        log_startup_result("threadStart(audio)", start_rc);
        g_audio_thread_run = false;
        threadClose(&g_audio_thread);
        return;
    }
    g_audio_thread_started = true;
    siglus_switch_log_message("siglus_switch: audio-thread started\n");
}

static void stop_audio_thread(void) {
    if (!g_audio_thread_started) return;
    g_audio_thread_run = false;
    threadWaitForExit(&g_audio_thread);
    threadClose(&g_audio_thread);
    g_audio_thread_started = false;
}

static void exit_audio(void) {
    stop_audio_thread();
    if (audio_driver_initialized) audrvClose(&audio_driver);
    if (audio_renderer_initialized) audrenExit();
}

/* vnrun chain-load passes the detected game directory (or Scene.pck) as
 * argv[1].  With no argument keep the original fixed-location behaviour. */
static const char* select_game_root_arg(int argc, char** argv) {
    static char dirbuf[1024];
    if (argc > 1 && argv[1] && argv[1][0]) {
        snprintf(dirbuf, sizeof(dirbuf), "%s", argv[1]);
        /* Loaders that pass the whole --args string as one argv put options
         * after the path separated by spaces. */
        char* space = strchr(dirbuf, ' ');
        if (space) *space = 0;
        struct stat st;
        if (dirbuf[0] && stat(dirbuf, &st) == 0) {
            if (S_ISDIR(st.st_mode)) return dirbuf;
            if (S_ISREG(st.st_mode)) {
                char* slash = strrchr(dirbuf, '/');
                if (slash) { *slash = '\0'; return dirbuf; }
            }
        }
    }
    return select_game_root();
}

static int argv0_has_debug_tag(const char* a0) {
    if (!a0) return 0;
    const char* b = a0;
    for (const char* p = a0; *p; ++p)
        if (*p == '/' || *p == '\\') b = p + 1;
    for (const char* p = b; *p; ++p) {
        const char* q = p; const char* d = "debug";
        while (*q && *d) {
            char c = *q;
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            if (c != *d) break;
            ++q; ++d;
        }
        if (!*d) return 1;
    }
    return 0;
}

int main(int argc, char** argv) {
    /* NRO 文件名带 debug 后缀（siglus-debug.nro）开启引擎调试日志，
       普通 siglus.nro 保持安静（仅错误）。 */
    {
        int dbg = argv0_has_debug_tag(argc > 0 ? argv[0] : NULL);
        const char* ev = getenv("VN_DEBUG");
        if (ev && *ev && atoi(ev)) dbg = 1;
        setenv("VN_DEBUG", dbg ? "1" : "0", 1);
        if (dbg) setenv("RUST_LOG", "info", 0);
        else unsetenv("RUST_LOG");
    }
    /* libnx's default __appInit has already called fsInitialize() and
     * fsdevMountSdmc() before main. Mount the NRO payload only after that
     * startup path has completed, and never hide a mount failure. */
    Result rc = romfsMountSelf("romfs");
    if (R_SUCCEEDED(rc)) g_vn_romfs_mounted = 1;
    log_startup_result("romfsMountSelf", rc);
    if (R_FAILED(rc)) {
        char message[160];
        snprintf(message, sizeof(message),
                 "Could not mount the NRO resources (0x%08x). Copy the complete siglus-switch.nro again.", rc);
        show_player_error(message);
        return 1;
    }

    const SiglusGpuBackend gpu_backend = select_render_backend_arg(argc, argv);
    siglus_gpu_select_backend(gpu_backend);
    siglus_switch_log_message(gpu_backend == SiglusGpuBackend_Vulkan
                                  ? "siglus_switch: renderer vulkan\n"
                                  : "siglus_switch: renderer deko3d\n");
    siglus_gpu_init();
    initialize_audio();

    siglus_switch_log_message("siglus_switch: engine-create begin\n");
    void* engine = siglus_switch_engine_create(select_game_root_arg(argc, argv),
                                               siglus_gpu_display_width(),
                                               siglus_gpu_display_height());
    if (engine == NULL) {
        exit_audio();
        siglus_gpu_exit();
        show_player_error(player_error[0] ? player_error :
                          "Could not load the game. Check sdmc:/switch/siglus_rs/game/ and siglus_switch.log.");
        romfsExit();
        return 1;
    }
    siglus_switch_log_message("siglus_switch: engine-create complete\n");

    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);
    bool touch_active = false;
    double last_touch_x = 0.0;
    double last_touch_y = 0.0;
    bool first_frame = true;
    unsigned frame_count = 0;
    uint64_t period_start = armGetSystemTick();
    uint64_t last_input_tick = period_start;
    int stick_max_x = 0, stick_max_y = 0;
    siglus_switch_log_message("siglus_switch: main-loop enter\n");
    while (appletMainLoop()) {
        const uint64_t frame_begin_tick = armGetSystemTick();
        padUpdate(&pad);
        const uint64_t buttons_down = padGetButtonsDown(&pad);
        const uint64_t buttons_up = padGetButtonsUp(&pad);
        const uint64_t input_tick = armGetSystemTick();
        const double input_seconds =
            (double)(input_tick - last_input_tick) / armGetSystemTickFreq();
        last_input_tick = input_tick;
        HidTouchScreenState touch_state;
        const size_t touch_state_count = hidGetTouchScreenStates(&touch_state, 1);
        const bool has_touch = touch_state_count != 0 && touch_state.count > 0;
        if (engine != NULL && has_touch) {
            const HidTouchState* touch = &touch_state.touches[0];
            last_touch_x = (double) touch->x;
            last_touch_y = (double) touch->y;
            siglus_switch_engine_touch(engine, touch_active ? 1 : 0,
                                       last_touch_x, last_touch_y);
        } else if (engine != NULL && touch_active) {
            // Button activation requires mouse-down and mouse-up to hit the
            // same object. Keep the final sampled touch position on release;
            // sending (0, 0) here made taps behave like drags off the button.
            siglus_switch_engine_touch(engine, 2, last_touch_x, last_touch_y);
        }
        touch_active = has_touch;
        if (engine != NULL) {
            // Left stick (primary, the user's habit) or right stick moves the
            // simulated mouse cursor.
            const HidAnalogStickState lstick = padGetStickPos(&pad, 0);
            const HidAnalogStickState rstick = padGetStickPos(&pad, 1);
            int stick_x = lstick.x;
            int stick_y = lstick.y;
            if (!(stick_x > 6000 || stick_x < -6000 ||
                  stick_y > 6000 || stick_y < -6000)) {
                stick_x = rstick.x;
                stick_y = rstick.y;
            }
            if (!(stick_x > 6000 || stick_x < -6000 ||
                  stick_y > 6000 || stick_y < -6000)) {
                const uint64_t stick_held = padGetButtons(&pad);
                if (stick_held & HidNpadButton_StickLLeft) stick_x = -24000;
                if (stick_held & HidNpadButton_StickLRight) stick_x = 24000;
                if (stick_held & HidNpadButton_StickLUp) stick_y = 24000;
                if (stick_held & HidNpadButton_StickLDown) stick_y = -24000;
                if (stick_held & HidNpadButton_StickRLeft) stick_x = -24000;
                if (stick_held & HidNpadButton_StickRRight) stick_x = 24000;
                if (stick_held & HidNpadButton_StickRUp) stick_y = 24000;
                if (stick_held & HidNpadButton_StickRDown) stick_y = -24000;
            }
            if (stick_x > stick_max_x) stick_max_x = stick_x;
            if (stick_x < -stick_max_x) stick_max_x = -stick_x;
            if (stick_y > stick_max_y) stick_max_y = stick_y;
            if (stick_y < -stick_max_y) stick_max_y = -stick_y;
            if (stick_x > 6000 || stick_x < -6000 ||
                stick_y > 6000 || stick_y < -6000) {
                static int stick_logged = 0;
                if (!stick_logged) {
                    stick_logged = 1;
                    char sbuf[128];
                    snprintf(sbuf, sizeof(sbuf),
                             "siglus_switch: stick active (%d,%d)\n",
                             stick_x, stick_y);
                    siglus_switch_log_message(sbuf);
                }
                siglus_switch_engine_move_pointer(engine, stick_x, stick_y, input_seconds);
            }
            // Stick direction pseudo-buttons drive the pointer, not the game's
            // arrow-key navigation; D-pad (12..15) still sends directions.
            const uint64_t stick_pseudo_buttons =
                HidNpadButton_StickLLeft | HidNpadButton_StickLRight |
                HidNpadButton_StickLUp | HidNpadButton_StickLDown |
                HidNpadButton_StickRLeft | HidNpadButton_StickRRight |
                HidNpadButton_StickRUp | HidNpadButton_StickRDown;
            for (uint8_t button = 0; button < 32; ++button) {
                const uint64_t bit = UINT64_C(1) << button;
                if ((buttons_down & bit) && !(stick_pseudo_buttons & bit))
                    siglus_switch_engine_gamepad(engine, button, true);
            }
            // Presses precede releases so moving a held direction between the
            // D-pad and left stick in one poll does not generate a second step.
            for (uint8_t button = 0; button < 32; ++button) {
                const uint64_t bit = UINT64_C(1) << button;
                if ((buttons_up & bit) && !(stick_pseudo_buttons & bit))
                    siglus_switch_engine_gamepad(engine, button, false);
            }
        }
        if (first_frame) siglus_switch_log_message("siglus_switch: first-frame step begin\n");
        const uint64_t step_begin_tick = armGetSystemTick();
        if (engine != NULL && siglus_switch_engine_step(engine, 16)) {
            break;
        }
        const uint64_t step_end_tick = armGetSystemTick();
        if (first_frame) siglus_switch_log_message("siglus_switch: first-frame step complete\n");
        /* The engine step rendered and presented the frame.  Audio is pumped
         * by the dedicated audio thread (see audio_thread_main). */
        first_frame = false;
        const uint64_t frame_end_tick = armGetSystemTick();
        const double frame_ms = 1000.0 * (double) (frame_end_tick - frame_begin_tick) /
                                (double) armGetSystemTickFreq();
        if (frame_ms >= 100.0) {
            const double step_ms = 1000.0 * (double) (step_end_tick - step_begin_tick) /
                                   (double) armGetSystemTickFreq();
            const double pump_ms = 1000.0 * (double) (frame_end_tick - step_end_tick) /
                                   (double) armGetSystemTickFreq();
            char stall[160];
            snprintf(stall, sizeof(stall),
                     "siglus_switch: frame stall %.1f ms (step %.1f pump %.1f) frame=%u\n",
                     frame_ms, step_ms, pump_ms, frame_count);
            siglus_switch_log_message(stall);
        }
        if (++frame_count % 600 == 0) {
            const uint64_t now = armGetSystemTick();
            char message[160];
            snprintf(message, sizeof(message),
                     "siglus_switch: frame %u, %.1f fps stick_max=(%d,%d)\n", frame_count,
                     600.0 * armGetSystemTickFreq() / (double) (now - period_start),
                     stick_max_x, stick_max_y);
            siglus_switch_log_message(message);
            stick_max_x = 0;
            stick_max_y = 0;
            period_start = now;
        }
    }

    if (player_error[0]) {
        /* Real engine error: keep the existing diagnostics path. */
        siglus_switch_engine_stop_prefetch();
        if (engine != NULL) siglus_switch_engine_destroy(engine);
        exit_audio();
        siglus_gpu_exit();
        show_player_error(player_error);
        if (g_vn_romfs_mounted) { romfsExit(); g_vn_romfs_mounted = 0; }
        return 1;
    }
    /* Normal game exit: persist the global save, stop the prefetch worker,
       drop the engine (sending Kira stop commands and draining its renderer so
       the streaming decoder threads finish and are joined), then stop audio
       and tear down the GPU before returning to the frontend. */
    siglus_switch_engine_flush(engine);
    siglus_switch_engine_stop_prefetch();
    siglus_switch_engine_destroy(engine);
    siglus_switch_audio_drain_stopped();
    siglus_switch_engine_wait_workers();
    exit_audio();
    siglus_gpu_exit();
    vn_switch_return_to_frontend(argc > 0 ? argv[0] : NULL);
    if (g_vn_romfs_mounted) { romfsExit(); g_vn_romfs_mounted = 0; }
    /* Return from main through newlib's exit() like the other kernels: it
       flushes streams, runs the (now harmless) fini_array entries, then
       libnx's __libnx_exit -> __appExit -> loader return hook. */
    return 0;
}
