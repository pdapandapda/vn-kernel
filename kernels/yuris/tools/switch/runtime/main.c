/* YU-RIS (yuris-kernel) Nintendo Switch shell: SDL3 window + audio stream +
   libnx gamepad/touch input around the yu-host-switch Rust session C ABI. */
#include <SDL3/SDL.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <sys/stat.h>

#ifdef __SWITCH__
#include <switch.h>
#include <switch/runtime/env.h>
#include <switch/runtime/devices/fs_dev.h>
#include <switch/runtime/devices/romfs_dev.h>
#include <switch/services/fs.h>
#include <switch/services/time.h>
#include <switch/services/hid.h>
#include <switch/services/applet.h>
#include <switch/services/sm.h>
#include <switch/runtime/nxlink.h>
#endif

#include "yu_switch.h"

/* libc_shim.c: real newlib-layout stat (--wrap=stat redirects the symbol for
   Rust std which expects libc 0.2.178 layout). */
int vn_stat_raw(const char *path, struct stat *st);

static SDL_Window *g_win;
static SDL_Renderer *g_ren;
static SDL_Texture *g_tex;
static uint32_t g_tex_w, g_tex_h;
static SDL_AudioStream *g_audio;
static int g_running = 1;
static uint32_t g_fw, g_fh;

/* virtual pointer in window pixels */
static float g_cur_x = 640.0f, g_cur_y = 360.0f;
static int g_cur_visible = 1;

/* Virtual cursor bitmap: same Res/default.cur asset as krkr's Switch port. */
static SDL_Texture *g_cursor_tex = NULL;
static int g_cursor_w = 0, g_cursor_h = 0, g_cursor_hot_x = 0, g_cursor_hot_y = 0;

#ifdef __SWITCH__
static int g_romfs_ok = 0;

void userAppInit(void) {
    socketInitializeDefault();
    nxlinkStdio();
    hidInitializeTouchScreen();
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
}

void userAppExit(void) {
    socketExit();
    if (g_romfs_ok) { romfsExit(); g_romfs_ok = 0; }
}

/* Rust std / getrandom hooks for Horizon (no Linux getrandom(2) or
   POSIX sysconf(3)); map them onto libnx primitives. */
long getrandom(void *buffer, size_t length, unsigned int flags) {
    (void)flags;
    if (length <= 0) return 0;
    randomGet(buffer, length);
    return (long)length;
}

int __getrandom_v03_custom(unsigned char *dest, size_t len) {
    if (len > 0) randomGet(dest, len);
    return 0;
}

long sysconf(int name) {
    (void)name;
    return 4096;
}

static int vn_file_is_regular(const char *p) {
    struct stat st;
    return p && p[0] && vn_stat_raw(p, &st) == 0 && S_ISREG(st.st_mode);
}

static void vn_parent_dir(const char *dir, char *out, size_t outsz) {
    out[0] = 0;
    if (!dir || !dir[0] || outsz == 0) return;
    size_t dl = strlen(dir);
    const char *ks = "/kernels";
    size_t kl = strlen(ks);
    if (dl > kl && strcmp(dir + dl - kl, ks) == 0) {
        size_t n = dl - kl;
        if (n >= outsz) n = outsz - 1;
        memcpy(out, dir, n);
        out[n] = 0;
        return;
    }
    const char *s2 = strrchr(dir, '/');
    if (s2 && s2 != dir) {
        size_t n = (size_t)(s2 - dir);
        if (n >= outsz) n = outsz - 1;
        memcpy(out, dir, n);
        out[n] = 0;
    }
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
    char parent[640];
    vn_parent_dir(dir, parent, sizeof(parent));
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
    static const int order_norm[4] = { 0, 1, 2, 3 };
    static const int order_dbg[4] = { 1, 0, 3, 2 };
    const int *ord = want_debug ? order_dbg : order_norm;
    const char *dirs[4] = { dir, parent, "sdmc:/switch/vnrun", "sdmc:/switch" };
    char cand[800];
    char front[800];
    front[0] = 0;
    for (int d = 0; d < 4 && !front[0]; ++d) {
        if (!dirs[d] || !dirs[d][0]) continue;
        for (int i = 0; i < 4 && !front[0]; ++i) {
            snprintf(cand, sizeof(cand), "%s/%s", dirs[d], names[ord[i]]);
            if (vn_file_is_regular(cand)) {
                snprintf(front, sizeof(front), "%s", cand);
                break;
            }
        }
    }
    if (!front[0]) return;
    char args[900];
    snprintf(args, sizeof(args), "\"%s\"", front);
    envSetNextLoad(front, args);
    fprintf(stderr, "[yuris] exit -> %s\n", front);
}

static void switch_native_size(int *w, int *h) {
    if (appletGetOperationMode() == AppletOperationMode_Handheld) {
        *w = 1280; *h = 720;
    } else {
        *w = 1920; *h = 1080;
    }
}

static void switch_sync_window_size(void) {
    if (!g_win) return;
    int nw = 1280, nh = 720;
    switch_native_size(&nw, &nh);
    int ww = 0, wh = 0;
    SDL_GetWindowSize(g_win, &ww, &wh);
    if (ww != nw || wh != nh) {
        SDL_SetWindowSize(g_win, nw, nh);
        fprintf(stderr, "[yuris][nx] window %dx%d -> %dx%d\n", ww, wh, nw, nh);
    }
}
#endif

static SDL_Renderer *try_render_driver(SDL_Window *win, const char *name, const char *label) {
    SDL_GL_ResetAttributes();
    SDL_Renderer *r = SDL_CreateRenderer(win, name);
    if (r) {
        if (!SDL_SetRenderVSync(r, 1)) SDL_SetRenderVSync(r, 0);
        fprintf(stderr, "[yuris][render] backend=%s (%s)\n", label, SDL_GetRendererName(r));
        return r;
    }
    return NULL;
}

static SDL_Renderer *try_render_gles(SDL_Window *win, int major, const char *label) {
    SDL_GL_ResetAttributes();
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, major);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
    SDL_Renderer *r = SDL_CreateRenderer(win, "opengles2");
    if (!r) return NULL;
    if (!SDL_SetRenderVSync(r, 1)) SDL_SetRenderVSync(r, 0);
    fprintf(stderr, "[yuris][render] backend=%s (%s)\n", label, SDL_GetRendererName(r));
    return r;
}

static SDL_Renderer *create_best_renderer(SDL_Window *win) {
    const char *sim = getenv("YURIS_RENDERER");
    if (sim && *sim) {
        if (!strcasecmp(sim, "vulkan")) return try_render_driver(win, "vulkan", "vulkan");
        if (!strcasecmp(sim, "gles3")) return try_render_gles(win, 3, "gles3");
        if (!strcasecmp(sim, "gles2")) return try_render_gles(win, 2, "gles2");
        if (!strcasecmp(sim, "opengl")) return try_render_driver(win, "opengl", "opengl");
        if (!strcasecmp(sim, "software")) return try_render_driver(win, "software", "software");
    }
    SDL_Renderer *r;
    if ((r = try_render_driver(win, "vulkan", "vulkan"))) return r;
    if ((r = try_render_gles(win, 3, "gles3"))) return r;
    if ((r = try_render_gles(win, 2, "gles2"))) return r;
    if ((r = try_render_driver(win, "opengl", "opengl"))) return r;
    if ((r = try_render_driver(win, "software", "software"))) return r;
    return NULL;
}

static void compute_letterbox(int ww, int wh, float *dx, float *dy, float *dw, float *dh) {
    uint32_t fw = g_fw ? g_fw : 1280, fh = g_fh ? g_fh : 720;
    float sx = (float)ww / (float)fw;
    float sy = (float)wh / (float)fh;
    float s = sx < sy ? sx : sy;
    *dw = (float)fw * s;
    *dh = (float)fh * s;
    *dx = ((float)ww - *dw) * 0.5f;
    *dy = ((float)wh - *dh) * 0.5f;
}

static void send_cursor(void) {
    if (!g_win || g_fw == 0 || g_fh == 0) return;
    int ww = 0, wh = 0;
    SDL_GetWindowSize(g_win, &ww, &wh);
    if (ww <= 0 || wh <= 0) return;
    float dx, dy, dw, dh;
    compute_letterbox(ww, wh, &dx, &dy, &dw, &dh);
    if (dw <= 0 || dh <= 0) return;
    float gx = (g_cur_x - dx) / dw * (float)g_fw;
    float gy = (g_cur_y - dy) / dh * (float)g_fh;
    if (gx < 0) gx = 0;
    if (gy < 0) gy = 0;
    if (gx > (float)g_fw - 1) gx = (float)g_fw - 1;
    if (gy > (float)g_fh - 1) gy = (float)g_fh - 1;
    yu_switch_set_cursor((int64_t)gx, (int64_t)gy);
}

static void input_set(const char *name, int down) {
    yu_switch_set_input(name, down ? 1 : 0);
}

/* ---- Switch touch + gamepad -> yuris mouse/keyboard -------------------- */
#ifdef __SWITCH__
static Uint32 g_touch_finger;
static int g_touch_active, g_touch_wait_release;
static PadState g_pad;
static int g_pad_inited;
static Uint64 g_pad_last_ms, g_pad_last_scroll;
static const char *g_wheel_name;
static Uint64 g_wheel_release_ms;

static void switch_pump_touch(void) {
    if (!g_win) return;
    HidTouchScreenState state;
    memset(&state, 0, sizeof(state));
    hidGetTouchScreenStates(&state, 1);
    int count = state.count;
    const HidTouchState *h = NULL;
    if (g_touch_active) {
        for (int i = 0; i < count; i++) {
            if (state.touches[i].finger_id == g_touch_finger) { h = &state.touches[i]; break; }
        }
        if (!h) {
            input_set("MOUSE_L", 0);
            g_touch_active = 0;
            g_touch_wait_release = count > 0;
            return;
        }
    } else {
        if (count <= 0) { g_touch_wait_release = 0; return; }
        if (g_touch_wait_release) return;
        h = &state.touches[0];
        g_touch_finger = h->finger_id;
    }
    int ww = 1280, wh = 720;
    SDL_GetWindowSize(g_win, &ww, &wh);
    if (ww <= 0) ww = 1280;
    if (wh <= 0) wh = 720;
    float nx = (float)h->x / 1280.0f;
    float ny = (float)h->y / 720.0f;
    if (nx < 0) nx = 0; if (nx > 1) nx = 1;
    if (ny < 0) ny = 0; if (ny > 1) ny = 1;
    g_cur_x = nx * (float)ww;
    g_cur_y = ny * (float)wh;
    g_cur_visible = 0;
    send_cursor();
    if (!g_touch_active) {
        g_touch_active = 1;
        input_set("MOUSE_L", 1);
    }
}

static void sw_pad_deadzone(Sint16 rx, Sint16 ry, float *ox, float *oy) {
    const float dz = 0.15f;
    float x = (float)rx / 32767.0f, y = (float)ry / 32767.0f;
    float mag = sqrtf(x * x + y * y);
    if (mag <= dz) { *ox = *oy = 0.0f; return; }
    if (mag > 1.0f) { x /= mag; y /= mag; mag = 1.0f; }
    float k = ((mag - dz) / (1.0f - dz)) / mag;
    *ox = x * k; *oy = y * k;
}

static void sw_wheel(const char *name) {
    g_wheel_name = name;
    input_set(name, 1);
    g_wheel_release_ms = SDL_GetTicks() + 30;
}

static void sw_pad_poll(void) {
    if (!g_win) return;
    if (!g_pad_inited) {
        padConfigureInput(1, HidNpadStyleSet_NpadStandard);
        padInitializeDefault(&g_pad);
        g_pad_inited = 1;
    }
    padUpdate(&g_pad);
    if (g_wheel_name && SDL_GetTicks() >= g_wheel_release_ms) {
        input_set(g_wheel_name, 0);
        g_wheel_name = NULL;
    }
    if (!padIsConnected(&g_pad)) return;
    int ww = 1280, wh = 720;
    SDL_GetWindowSize(g_win, &ww, &wh);
    if (ww <= 0) ww = 1280;
    if (wh <= 0) wh = 720;
    HidAnalogStickState L = padGetStickPos(&g_pad, 0);
    HidAnalogStickState R = padGetStickPos(&g_pad, 1);
    float lx = 0, ly = 0, rx = 0, ry = 0;
    sw_pad_deadzone((Sint16)L.x, (Sint16)L.y, &lx, &ly);
    sw_pad_deadzone((Sint16)R.x, (Sint16)R.y, &rx, &ry);
    ly = -ly; ry = -ry;
    Uint64 now = SDL_GetTicks();
    if (g_pad_last_ms == 0) g_pad_last_ms = now;
    float dt = (float)(now - g_pad_last_ms) / 1000.0f;
    g_pad_last_ms = now;
    if (dt > 0.033f) dt = 0.033f;
    if (!g_touch_active && (lx != 0 || ly != 0)) {
        g_cur_visible = 1;
        g_cur_x += lx * 0.55f * dt * (float)ww;
        g_cur_y += ly * 0.55f * dt * (float)wh;
        if (g_cur_x < 0) g_cur_x = 0;
        if (g_cur_x > (float)(ww - 1)) g_cur_x = (float)(ww - 1);
        if (g_cur_y < 0) g_cur_y = 0;
        if (g_cur_y > (float)(wh - 1)) g_cur_y = (float)(wh - 1);
        send_cursor();
    }
    if (ry != 0.0f && now - g_pad_last_scroll >= 150) {
        sw_wheel(ry < 0.0f ? "MOUSE_U" : "MOUSE_D");
        g_pad_last_scroll = now;
    }
    Uint64 bd = padGetButtonsDown(&g_pad), bu = padGetButtonsUp(&g_pad);
    if ((bd | bu) & (HidNpadButton_A | HidNpadButton_B)) {
        if (bd & (HidNpadButton_A | HidNpadButton_B)) {
            g_cur_visible = 1;
            send_cursor();
        }
        if (bd & HidNpadButton_A) input_set("MOUSE_L", 1);
        if (bu & HidNpadButton_A) input_set("MOUSE_L", 0);
        if (bd & HidNpadButton_B) input_set("MOUSE_R", 1);
        if (bu & HidNpadButton_B) input_set("MOUSE_R", 0);
    }
    if (bd & HidNpadButton_X) input_set("KEY_ESC", 1);
    if (bu & HidNpadButton_X) input_set("KEY_ESC", 0);
    if (bd & HidNpadButton_Y) input_set("KEY_CTRL", 1);
    if (bu & HidNpadButton_Y) input_set("KEY_CTRL", 0);
    if (bd & HidNpadButton_Plus) input_set("KEY_ENTER", 1);
    if (bu & HidNpadButton_Plus) input_set("KEY_ENTER", 0);
    if ((bd & HidNpadButton_ZL) && (bd & HidNpadButton_ZR)) {
        fprintf(stderr, "[yuris] ZL+ZR -> return to vnrun\n");
        g_running = 0;
    }
}
#endif

static void json_escape(char *out, size_t outsz, const char *in) {
    size_t o = 0;
    if (!in) in = "";
    for (const char *p = in; *p && o + 2 < outsz; ++p) {
        if (*p == '"' || *p == '\\') {
            if (o + 3 >= outsz) break;
            out[o++] = '\\';
            out[o++] = *p;
        } else {
            out[o++] = *p;
        }
    }
    out[o] = 0;
}

static void build_config_json(char *buf, size_t cap, const char *data_root,
                              const char *save_root, const char *entry,
                              const char *translate, const char *font_file,
                              const char *backend, const char *gpu_backend) {
    char jroot[1024], jsave[1024], jtr[1024], jfont[1024], jentry[256];
    char jback[64], jgpu[64];
    json_escape(jroot, sizeof(jroot), data_root);
    json_escape(jsave, sizeof(jsave), save_root ? save_root : "");
    json_escape(jtr, sizeof(jtr), translate ? translate : "");
    json_escape(jfont, sizeof(jfont), font_file ? font_file : "");
    json_escape(jentry, sizeof(jentry), entry ? entry : "SYSTEM_START");
    json_escape(jback, sizeof(jback), backend && *backend ? backend : "soft");
    json_escape(jgpu, sizeof(jgpu), gpu_backend && *gpu_backend ? gpu_backend : "auto");
    snprintf(buf, cap,
        "{\"data_root\":\"%s\",\"save_root\":\"%s\",\"entry\":\"%s\","
        "\"backend\":\"%s\",\"gpu_backend\":\"%s\",\"cpu_frames\":true,\"fps\":60,\"render\":true,\"audio_output\":true,"
        "\"quiet\":false,\"log_level\":\"info\",\"movie_backend\":\"auto\"%s%s%s}",
        jroot, jsave, jentry, jback, jgpu,
        jfont[0] ? ",\"font_file\":\"" : "", jfont[0] ? jfont : "",
        jfont[0] ? "\"" : "");
    if (jtr[0]) {
        /* append translate before closing brace */
        size_t len = strlen(buf);
        if (len > 0 && buf[len - 1] == '}') {
            snprintf(buf + len - 1, cap - len + 1, ",\"translate\":\"%s\"}", jtr);
        }
    }
}

static uint32_t cur_rd_u32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

/* Parse Windows .cur (ICONDIR type=2, 32bpp BI_RGB only -- default.cur's
   shape). Semantics match krkr's TVPLoadCursorCur: bottom-up XOR bitmap,
   AND mask bit 1 = transparent, all-zero alpha -> opaque via mask. */
static int load_cur_rgba(const uint8_t *d, size_t len, int *ow, int *oh,
                         int *ohx, int *ohy, uint8_t **orgba) {
    if (!d || len < 22) return 0;
    const uint16_t reserved = (uint16_t)(d[0] | (d[1] << 8));
    const uint16_t type = (uint16_t)(d[2] | (d[3] << 8));
    const uint16_t count = (uint16_t)(d[4] | (d[5] << 8));
    if (reserved != 0 || type != 2 || count == 0) return 0;
    if (6 + (size_t)count * 16 > len) return 0;

    int best = 0, best_area = -1;
    for (int i = 0; i < (int)count; ++i) {
        const uint8_t *e = d + 6 + i * 16;
        const int w = e[0] ? e[0] : 256;
        const int h = e[1] ? e[1] : 256;
        if (w * h > best_area) { best_area = w * h; best = i; }
    }
    const uint8_t *e = d + 6 + best * 16;
    const int hot_x = (int)(e[4] | (e[5] << 8));
    const int hot_y = (int)(e[6] | (e[7] << 8));
    const uint32_t img_off = cur_rd_u32(e + 12);
    if ((size_t)img_off + 40 > len) return 0;

    const uint8_t *bmp = d + img_off;
    const uint32_t hdr_size = cur_rd_u32(bmp + 0);
    const int32_t bmp_w = (int32_t)cur_rd_u32(bmp + 4);
    const int32_t bmp_h = (int32_t)cur_rd_u32(bmp + 8); /* includes AND mask */
    const uint16_t bit_count = (uint16_t)(bmp[14] | (bmp[15] << 8));
    const uint32_t compression = cur_rd_u32(bmp + 16);
    if (hdr_size != 40 || compression != 0 || bit_count != 32) return 0;
    const int w = (int)bmp_w;
    const int h = (int)(bmp_h / 2);
    if (w <= 0 || h <= 0) return 0;

    const size_t xor_bytes = (size_t)w * (size_t)h * 4;
    const size_t mask_pitch = ((((size_t)w + 7) / 8) + 3) / 4 * 4;
    const size_t mask_bytes = mask_pitch * (size_t)h;
    if ((size_t)img_off + 40 + xor_bytes + mask_bytes > len) return 0;

    const uint8_t *xor_pix = bmp + 40;
    const uint8_t *mask = xor_pix + xor_bytes;
    uint8_t *rgba = (uint8_t *)calloc((size_t)w * (size_t)h * 4, 1);
    if (!rgba) return 0;
    for (int y = 0; y < h; ++y) {
        const int sy = h - 1 - y; /* bottom-up DIB */
        const uint8_t *src = xor_pix + (size_t)sy * (size_t)w * 4;
        const uint8_t *mrow = mask + (size_t)sy * mask_pitch;
        uint8_t *dst = rgba + (size_t)y * (size_t)w * 4;
        for (int x = 0; x < w; ++x) {
            const uint8_t b = src[x * 4 + 0];
            const uint8_t g = src[x * 4 + 1];
            const uint8_t r = src[x * 4 + 2];
            uint8_t a = src[x * 4 + 3];
            const int masked = ((mrow[x >> 3] >> (7 - (x & 7))) & 1) != 0;
            if (masked) a = 0;
            else if (a == 0) a = 255;
            dst[x * 4 + 0] = r;
            dst[x * 4 + 1] = g;
            dst[x * 4 + 2] = b;
            dst[x * 4 + 3] = a;
        }
    }
    *ow = w; *oh = h; *ohx = hot_x; *ohy = hot_y; *orgba = rgba;
    return 1;
}

static void init_cursor_asset(void) {
    static const char *paths[] = {
        "romfs:/default.cur",
        "sdmc:/switch/vnrun/Res/default.cur",
    };
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
        struct stat st;
        if (vn_stat_raw(paths[i], &st) != 0 || st.st_size <= 0) continue;
        FILE *f = fopen(paths[i], "rb");
        if (!f) continue;
        size_t sz = (size_t)st.st_size;
        uint8_t *buf = (uint8_t *)malloc(sz);
        if (!buf) { fclose(f); continue; }
        size_t got = fread(buf, 1, sz, f);
        fclose(f);
        int w = 0, h = 0, hx = 0, hy = 0;
        uint8_t *rgba = NULL;
        int ok = (got == sz) && load_cur_rgba(buf, sz, &w, &h, &hx, &hy, &rgba);
        free(buf);
        if (!ok) continue;
        SDL_Texture *tex = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_RGBA32,
                                             SDL_TEXTUREACCESS_STATIC, w, h);
        if (!tex) { free(rgba); continue; }
        SDL_SetTextureBlendMode(tex, SDL_BLENDMODE_BLEND);
        SDL_UpdateTexture(tex, NULL, rgba, w * 4);
        free(rgba);
        g_cursor_tex = tex;
        g_cursor_w = w; g_cursor_h = h;
        g_cursor_hot_x = hx; g_cursor_hot_y = hy;
        fprintf(stderr, "[yuris][cursor] default.cur loaded from %s: %dx%d hotspot=(%d,%d)\n",
                paths[i], w, h, hx, hy);
        return;
    }
    fprintf(stderr, "[yuris][cursor] default.cur unavailable, fallback cross cursor\n");
}

static void draw_virtual_cursor(void) {
    if (!g_cur_visible || !g_ren) return;
    if (g_cursor_tex) {
        SDL_FRect dst = { g_cur_x - (float)g_cursor_hot_x,
                          g_cur_y - (float)g_cursor_hot_y,
                          (float)g_cursor_w, (float)g_cursor_h };
        SDL_RenderTexture(g_ren, g_cursor_tex, NULL, &dst);
        return;
    }
    SDL_SetRenderDrawColor(g_ren, 255, 255, 255, 230);
    SDL_RenderLine(g_ren, g_cur_x - 7, g_cur_y, g_cur_x + 7, g_cur_y);
    SDL_RenderLine(g_ren, g_cur_x, g_cur_y - 7, g_cur_x, g_cur_y + 7);
    SDL_SetRenderDrawColor(g_ren, 0, 0, 0, 230);
    SDL_RenderLine(g_ren, g_cur_x - 5, g_cur_y, g_cur_x + 5, g_cur_y);
    SDL_RenderLine(g_ren, g_cur_x, g_cur_y - 5, g_cur_x, g_cur_y + 5);
}

int main(int argc, char **argv) {
    const char *data_root = NULL;
    const char *save_root = NULL;
    const char *entry = "SYSTEM_START";
    const char *translate = NULL;
    const char *backend = "soft";
    const char *gpu_backend = "auto";
    long exit_after_ms = 0;
    for (int i = 1; i < argc; ++i) {
        if (!argv[i]) continue;
        if (strncmp(argv[i], "--save-root=", 12) == 0) save_root = argv[i] + 12;
        else if (strncmp(argv[i], "--entry=", 8) == 0) entry = argv[i] + 8;
        else if (strncmp(argv[i], "--translate=", 12) == 0) translate = argv[i] + 12;
        else if (strncmp(argv[i], "--backend=", 10) == 0) backend = argv[i] + 10;
        else if (strncmp(argv[i], "--gpu-backend=", 14) == 0) gpu_backend = argv[i] + 14;
        else if (strncmp(argv[i], "--exit-after=", 13) == 0) exit_after_ms = atol(argv[i] + 13);
        else if (argv[i][0] != '-') data_root = argv[i];
    }
    {
        const char *e = getenv("YURIS_BACKEND");
        if (e && *e) backend = e;
        e = getenv("YURIS_GPU_BACKEND");
        if (e && *e) gpu_backend = e;
    }
    if (!data_root || !data_root[0]) data_root = "sdmc:/";
    fprintf(stderr, "[yuris] %s | data_root=%s backend=%s gpu_backend=%s\n",
            yu_switch_version(), data_root, backend, gpu_backend);

#ifdef __SWITCH__
    if (R_SUCCEEDED(romfsInit())) { g_romfs_ok = 1; }
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
#endif
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO)) {
        fprintf(stderr, "[yuris] SDL_Init: %s\n", SDL_GetError());
#ifdef __SWITCH__
        vn_switch_return_to_frontend(argc > 0 ? argv[0] : NULL);
#endif
        return 1;
    }
    int win_w = 1280, win_h = 720;
#ifdef __SWITCH__
    switch_native_size(&win_w, &win_h);
#endif
    g_win = SDL_CreateWindow("YU-RIS", win_w, win_h,
                             SDL_WINDOW_RESIZABLE | SDL_WINDOW_OPENGL);
    if (!g_win) {
        SDL_ClearError();
        g_win = SDL_CreateWindow("YU-RIS", win_w, win_h, SDL_WINDOW_RESIZABLE);
    }
    if (!g_win) {
        fprintf(stderr, "[yuris] SDL_CreateWindow: %s\n", SDL_GetError());
        return 1;
    }
    g_ren = create_best_renderer(g_win);
    if (!g_ren) {
        fprintf(stderr, "[yuris] SDL_CreateRenderer: %s\n", SDL_GetError());
        return 1;
    }
    SDL_SetRenderDrawBlendMode(g_ren, SDL_BLENDMODE_BLEND);
    init_cursor_asset();

    /* SDL audio stream: 48kHz S16 stereo, fed by the Rust mixer thread. */
    SDL_AudioSpec spec;
    SDL_zero(spec);
    spec.format = SDL_AUDIO_S16;
    spec.channels = 2;
    spec.freq = 48000;
    g_audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
    if (g_audio) {
        SDL_ResumeAudioStreamDevice(g_audio);
        yu_switch_set_audio_stream(g_audio);
        fprintf(stderr, "[yuris][audio] SDL stream 48000Hz stereo s16 ok\n");
    } else {
        fprintf(stderr, "[yuris][audio] no playback device: %s\n", SDL_GetError());
    }

    char font_file[512] = "";
    {
        struct stat st;
        if (vn_stat_raw("romfs:/DroidSansFallback.ttf", &st) == 0) {
            snprintf(font_file, sizeof(font_file), "romfs:/DroidSansFallback.ttf");
        } else if (vn_stat_raw("sdmc:/switch/vnrun/Res/DroidSansFallback.ttf", &st) == 0) {
            snprintf(font_file, sizeof(font_file), "sdmc:/switch/vnrun/Res/DroidSansFallback.ttf");
        }
    }
    char json[4096];
    build_config_json(json, sizeof(json), data_root, save_root, entry, translate,
                      font_file[0] ? font_file : NULL, backend, gpu_backend);
    fprintf(stderr, "[yuris] config: %s\n", json);
    int rc = yu_switch_init_json(json);
    if (rc != 0) {
        char err[512];
        yu_switch_last_error(err, sizeof(err));
        fprintf(stderr, "[yuris] init failed (%d): %s\n", rc, err);
#ifdef __SWITCH__
        svcSleepThread(2000ULL * 1000 * 1000);
        vn_switch_return_to_frontend(argc > 0 ? argv[0] : NULL);
#endif
        SDL_DestroyRenderer(g_ren);
        SDL_DestroyWindow(g_win);
        SDL_Quit();
        return 1;
    }

    Uint64 frames = 0;
    Uint64 fps_t0 = SDL_GetTicks();
    Uint64 start_ticks = fps_t0;
    while (g_running) {
#ifdef __SWITCH__
        switch_pump_touch();
        switch_sync_window_size();
        sw_pad_poll();
#endif
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) g_running = 0;
        }
        if (!g_running) break;

        int tick_rc = yu_switch_tick();
        if (tick_rc < 0) {
            char err[512];
            yu_switch_last_error(err, sizeof(err));
            fprintf(stderr, "[yuris] tick failed (%d): %s\n", tick_rc, err);
            break;
        }
        if (tick_rc == 1) {
            fprintf(stderr, "[yuris] game ended\n");
            break;
        }
        if (tick_rc == 4) {
            fprintf(stderr, "[yuris] host shutdown requested\n");
            break;
        }

        uint32_t fw = 0, fh = 0;
        const uint8_t *px = yu_switch_frame_ptr(&fw, &fh);
        g_fw = fw;
        g_fh = fh;
        if (px && fw && fh) {
            if (!g_tex || g_tex_w != fw || g_tex_h != fh) {
                if (g_tex) SDL_DestroyTexture(g_tex);
                g_tex = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_RGBA32,
                                          SDL_TEXTUREACCESS_STREAMING, (int)fw, (int)fh);
                g_tex_w = fw;
                g_tex_h = fh;
                if (!g_tex) {
                    fprintf(stderr, "[yuris] texture %ux%u failed: %s\n", fw, fh, SDL_GetError());
                }
            }
            if (!g_touch_active) send_cursor();
            if (g_tex) SDL_UpdateTexture(g_tex, NULL, px, (int)(fw * 4));
            int ww = 1280, wh = 720;
            SDL_GetWindowSize(g_win, &ww, &wh);
            float dx, dy, dw, dh;
            compute_letterbox(ww, wh, &dx, &dy, &dw, &dh);
            SDL_SetRenderDrawColor(g_ren, 0, 0, 0, 255);
            SDL_RenderClear(g_ren);
            if (g_tex) {
                SDL_FRect dst = { dx, dy, dw, dh };
                SDL_RenderTexture(g_ren, g_tex, NULL, &dst);
            }
            draw_virtual_cursor();
            SDL_RenderPresent(g_ren);
        }
        frames++;
        Uint64 now = SDL_GetTicks();
        if (now - fps_t0 >= 5000) {
            fprintf(stderr, "[yuris] frames=%llu (%.1f fps) frame=%ux%u\n",
                    (unsigned long long)frames,
                    (double)frames * 1000.0 / (double)(now - fps_t0), fw, fh);
            frames = 0;
            fps_t0 = now;
        }
        if (exit_after_ms > 0 && (long)(SDL_GetTicks() - start_ticks) >= exit_after_ms) {
            fprintf(stderr, "[yuris] --exit-after=%ldms reached -> clean exit\n", exit_after_ms);
            g_running = 0;
        }
        SDL_Delay(1);
    }

    fprintf(stderr, "[yuris] shutting down session...\n");
    yu_switch_shutdown();
    if (g_audio) { SDL_DestroyAudioStream(g_audio); g_audio = NULL; }
    if (g_cursor_tex) { SDL_DestroyTexture(g_cursor_tex); g_cursor_tex = NULL; }
    if (g_tex) { SDL_DestroyTexture(g_tex); g_tex = NULL; }
    if (g_ren) { SDL_DestroyRenderer(g_ren); g_ren = NULL; }
    if (g_win) { SDL_DestroyWindow(g_win); g_win = NULL; }
    SDL_Quit();
#ifdef __SWITCH__
    vn_switch_return_to_frontend(argc > 0 ? argv[0] : NULL);
    if (g_romfs_ok) { romfsExit(); g_romfs_ok = 0; }
#endif
    return 0;
}
