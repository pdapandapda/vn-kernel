#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include "engine.h"
#include "ui_assets.h"
#include "cfg.h"
#include "patch.h"
#include "audio.h"
#include "movie.h"
#include "debug.h"
#include "official_tmpl.inc"
#include "sysdata_tmpl.inc"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <math.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <dirent.h>

#ifdef __SWITCH__
/* libnx 的 Event 与主程序的 Event 结构重名：包含 libnx 时临时改名。 */
#define Event LibnxEvent
#include <switch.h>
#include <switch/runtime/env.h>
#include <switch/runtime/devices/fs_dev.h>
#include <switch/services/fs.h>
#include <switch/services/time.h>
#include <switch/services/hid.h>
#include <switch/services/applet.h>
#include <switch/services/sm.h>
#include <switch/runtime/nxlink.h>
#undef Event
static int g_vn_romfs_ok = 0;

/* Diagnostic override of libnx's weak __appExit: perform the same teardown
   steps with a log line after each one so we can see exactly which step
   (fsExit / timeExit / hidExit / appletExit / smExit / loader return) fails
   on hardware.  socketExit is moved to the very end so nxlink stderr stays
   connected for the whole trace. */
void __appExit(void)
{
    lune_logf("[exit] __appExit begin\n");
    if (g_vn_romfs_ok) { romfsExit(); g_vn_romfs_ok = 0; }
    lune_logf("[exit] romfsExit ok\n");
    fsdevUnmountAll();
    lune_logf("[exit] fsdevUnmountAll ok\n");
    fsExit();
    lune_logf("[exit] fsExit ok\n");
    timeExit();
    lune_logf("[exit] timeExit ok\n");
    hidExit();
    lune_logf("[exit] hidExit ok\n");
    appletExit();
    lune_logf("[exit] appletExit ok\n");
    smExit();
    lune_logf("[exit] smExit ok\n");
    lune_logf("[exit] socketExit + jump to loader ret %p\n",
              (void *)envGetExitFuncPtr());
    socketExit();
}
void userAppInit(void)
{
    socketInitializeDefault();
    nxlinkStdio();
    hidInitializeTouchScreen();
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
}
void userAppExit(void)
{
    lune_logf("[nx] exit: userAppExit\n");
    socketExit();
    if (g_vn_romfs_ok) { romfsExit(); g_vn_romfs_ok = 0; }
}

/* Return to the vnrun frontend after the game exits: hbmenu's loader chain-
   loads whatever envSetNextLoad() names once the current NRO ends. */
static int vn_file_is_regular(const char *p) {
    struct stat st;
    return p && p[0] && stat(p, &st) == 0 && S_ISREG(st.st_mode);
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
        memcpy(out, dir, n); out[n] = 0;
        return;
    }
    const char *s2 = strrchr(dir, '/');
    if (s2 && s2 != dir) {
        size_t n = (size_t)(s2 - dir);
        if (n >= outsz) n = outsz - 1;
        memcpy(out, dir, n); out[n] = 0;
    }
}
static void vn_switch_return_to_frontend(const char *self_path) {
    int has_next = envHasNextLoad() ? 1 : 0;
    lune_logf("[nx] exit: argv0=%s hasNextLoad=%d\n", self_path ? self_path : "(null)", has_next);
    if (!has_next) return;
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
                lune_logf("[nx] exit: candidate ok %s\n", cand);
                break;
            }
        }
    }
    if (!front[0]) {
        lune_logf("[nx] exit: frontend NRO not found (dir=%s parent=%s)\n", dir, parent);
        return;
    }
    char args[900];
    snprintf(args, sizeof(args), "\"%s\"", front);
    Result rc = envSetNextLoad(front, args);
    lune_logf("[nx] exit: envSetNextLoad(%s) rc=0x%08x\n", front, (unsigned)rc);
}
#endif

static void sysdata_sync_display(void);
static void sysdata_apply_display(void);
static float shake_x(int i);
static float shake_y(int i);

#define WIN_W 1280
#define WIN_H 720

static TTF_Font *g_font;
static int g_sys_open;
static char g_font_path[512]; /* picked CJK font file, reused by charaview */
static int g_set_window_stat = 0, g_set_window_base_draw = 1;
static TTF_Font *g_font_small;
static TTF_Font *g_font_choice;
/* slot list text: "No.xxx" meta line uses a smaller size than date/summary,
   matching the real LOAD/SAVE screen (verified against Lutris captures) */
static TTF_Font *g_font_slot_no;
static TTF_Font *g_font_slot;
/* CG gallery layout from [VIEW] config (verified against Lutris capture):
   VIEW_GRAPHIC_COUNT=id,xoff,yoff,font_h,color ; VIEW_CG_PERCENT=id,x,y ;
   VIEW_NUMBER_SIZE=w,h  (sys_number digit atlas 20x26 drawn per digit) */
static TTF_Font *g_font_gal;
typedef struct {
    int count_xoff, count_yoff, count_font_h;
    unsigned count_color;
    int pct_x, pct_y, num_w, num_h;
} ViewCfg;
static ViewCfg g_vcfg = { 10, 10, 12, 0xffffffu, 1031, 86, 20, 26 };
static void load_view_cfg(void) {
    const char *v = cfg_get("VIEW", "VIEW_GRAPHIC_COUNT");
    if (v && *v) {
        int id = 1, x = 10, y = 10, sz = 12;
        unsigned col = 0xffffffu;
        int got = sscanf(v, "%d,%d,%d,%d,0x%x", &id, &x, &y, &sz, &col);
        if (got < 4) got = sscanf(v, "%d,%d,%d,%d,%x", &id, &x, &y, &sz, &col);
        if (got >= 3) {
            g_vcfg.count_xoff = x;
            g_vcfg.count_yoff = y;
            if (got >= 4 && sz > 0) g_vcfg.count_font_h = sz;
            if (got >= 5) g_vcfg.count_color = col;
        }
    }
    v = cfg_get("VIEW", "VIEW_CG_PERCENT");
    if (v && *v) {
        int id = 1, x = 1031, y = 86;
        if (sscanf(v, "%d,%d,%d", &id, &x, &y) >= 3) { g_vcfg.pct_x = x; g_vcfg.pct_y = y; }
    }
    v = cfg_get("VIEW", "VIEW_NUMBER_SIZE");
    if (v && *v) {
        int w = 20, h = 26;
        if (sscanf(v, "%d,%d", &w, &h) >= 2 && w > 0 && h > 0) {
            g_vcfg.num_w = w; g_vcfg.num_h = h;
        }
    }
}
static SDL_Renderer *g_ren;
static SDL_Window *g_win;
static SDL_Texture *g_frame_tex;   /* 1280x720 offscreen frame (enables captures) */

/* ---- official load transition (read-save block wipe) --------------------
   Measured from the official exe capture: 32 x 18 blocks of 40x40 logical
   pixels.  Block (c,r) starts at (c+r)*100ms; each block reveals the newly
   loaded frame as a top-left square growing linearly from 0 to 40px over
   1000ms, while the captured pre-load frame stays behind the rest.  Total
   duration = 48*100 + 1000 = 5800ms.  Not config/script driven: hard-coded
   in the exe's save-restore path. */
#define LTRANS_COLS 32
#define LTRANS_ROWS 18
#define LTRANS_TILE 40
#define LTRANS_STEP_MS 100
#define LTRANS_TILE_MS 1000
#define LTRANS_TOTAL_MS (((LTRANS_COLS - 1) + (LTRANS_ROWS - 1)) * LTRANS_STEP_MS + LTRANS_TILE_MS)
static SDL_Texture *g_old_snap;      /* clean gameplay frame captured before load UI (GPU target) */
static int g_want_old_snap;          /* capture on next render before modal UI */
static int g_old_snap_fresh;
static int g_load_trans_active;
static Uint64 g_load_trans_t0;
static SDL_Texture *g_load_trans_old;   /* pre-load screenshot */
static SDL_Texture *g_load_trans_comp;  /* composite target during transition */

/* Renderer state save/restore around offscreen GPU snapshots: snapshots must
   not disturb the logical scale/viewport/clip/target of the active frame. */
typedef struct {
    SDL_Texture *target;
    float sx, sy;
    SDL_Rect vp;
    SDL_Rect clip;
    int clip_en;
    Uint8 dr, dg, db, da;
} GpuRenderState;

static void gpu_state_save(GpuRenderState *st) {
    st->target = SDL_GetRenderTarget(g_ren);
    st->sx = st->sy = 1.0f;
    SDL_GetRenderScale(g_ren, &st->sx, &st->sy);
    SDL_zero(st->vp);
    SDL_GetRenderViewport(g_ren, &st->vp);
    st->clip_en = SDL_RenderClipEnabled(g_ren);
    SDL_zero(st->clip);
    if (st->clip_en) SDL_GetRenderClipRect(g_ren, &st->clip);
    st->dr = st->dg = 0; st->db = 0; st->da = 255;
    SDL_GetRenderDrawColor(g_ren, &st->dr, &st->dg, &st->db, &st->da);
}

static void gpu_state_restore(const GpuRenderState *st) {
    SDL_SetRenderTarget(g_ren, st->target);
    SDL_SetRenderScale(g_ren, st->sx, st->sy);
    if (st->vp.w > 0 && st->vp.h > 0) SDL_SetRenderViewport(g_ren, &st->vp);
    else SDL_SetRenderViewport(g_ren, NULL);
    SDL_SetRenderClipRect(g_ren, st->clip_en ? &st->clip : NULL);
    SDL_SetRenderDrawColor(g_ren, st->dr, st->dg, st->db, st->da);
}

/* GPU-only copy: src texture -> dst render-target texture (scaled to dst).
   src's blend mode is temporarily forced to NONE so pixel content (including
   alpha) is copied 1:1; renderer state is restored afterwards. */
static int gpu_copy_to_target(SDL_Texture *src, SDL_Texture *dst,
                              const SDL_Rect *srcRect, const SDL_Rect *dstRect,
                              int clear_opaque) {
    if (!g_ren || !src || !dst) return 0;
    GpuRenderState st;
    gpu_state_save(&st);
    SDL_BlendMode srcBlend = SDL_BLENDMODE_NONE;
    SDL_GetTextureBlendMode(src, &srcBlend);
    SDL_ScaleMode srcScale = SDL_SCALEMODE_LINEAR;
    SDL_GetTextureScaleMode(src, &srcScale);
    if (!SDL_SetRenderTarget(g_ren, dst)) {
        gpu_state_restore(&st);
        return 0;
    }
    SDL_SetRenderScale(g_ren, 1.0f, 1.0f);
    SDL_SetRenderViewport(g_ren, NULL);
    SDL_SetRenderClipRect(g_ren, NULL);
    if (clear_opaque) {
        SDL_SetRenderDrawColor(g_ren, 0, 0, 0, 255);
        SDL_RenderClear(g_ren);
    }
    SDL_SetTextureBlendMode(src, SDL_BLENDMODE_NONE);
    SDL_SetTextureScaleMode(src, SDL_SCALEMODE_LINEAR);
    float dw = 0.0f, dh = 0.0f;
    SDL_GetTextureSize(dst, &dw, &dh);
    SDL_FRect fdst = { 0.0f, 0.0f, dw, dh };
    if (dstRect) {
        fdst.x = (float)dstRect->x; fdst.y = (float)dstRect->y;
        fdst.w = (float)dstRect->w; fdst.h = (float)dstRect->h;
    }
    SDL_FRect fsrc = { 0, 0, 0, 0 };
    const SDL_FRect *psrc = NULL;
    if (srcRect) {
        fsrc.x = (float)srcRect->x; fsrc.y = (float)srcRect->y;
        fsrc.w = (float)srcRect->w; fsrc.h = (float)srcRect->h;
        psrc = &fsrc;
    }
    SDL_RenderTexture(g_ren, src, psrc, &fdst);
    SDL_SetTextureScaleMode(src, srcScale);
    SDL_SetTextureBlendMode(src, srcBlend);
    gpu_state_restore(&st);
    return 1;
}

/* GPU snapshot of the current offscreen frame into a fresh target texture. */
static SDL_Texture *capture_frame_texture_now(void) {
    if (!g_frame_tex || !g_ren) return NULL;
    float fw = 0.0f, fh = 0.0f;
    SDL_GetTextureSize(g_frame_tex, &fw, &fh);
    int w = (int)fw, h = (int)fh;
    if (w <= 0 || h <= 0) return NULL;
    SDL_Texture *snap = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_ARGB8888,
                                          SDL_TEXTUREACCESS_TARGET, w, h);
    if (!snap) return NULL;
    SDL_SetTextureBlendMode(snap, SDL_BLENDMODE_NONE);
    if (!gpu_copy_to_target(g_frame_tex, snap, NULL, NULL, 1)) {
        SDL_DestroyTexture(snap);
        return NULL;
    }
    return snap;
}

/* Read back a render-target texture (small snapshot tiles only; file export). */
static SDL_Surface *read_texture_surface(SDL_Texture *tex) {
    if (!g_ren || !tex) return NULL;
    GpuRenderState st;
    gpu_state_save(&st);
    if (!SDL_SetRenderTarget(g_ren, tex)) {
        gpu_state_restore(&st);
        return NULL;
    }
    SDL_SetRenderScale(g_ren, 1.0f, 1.0f);
    SDL_SetRenderViewport(g_ren, NULL);
    SDL_SetRenderClipRect(g_ren, NULL);
    SDL_Surface *ss = SDL_RenderReadPixels(g_ren, NULL);
    gpu_state_restore(&st);
    return ss;
}

static void save_thumb_dims(int *tw, int *th) {
    int w = 128, h = 72;
    const char *sz = cfg_get("SAVE", "SAVE_THUM_SIZE");
    if (!sz) sz = cfg_get("LOAD", "SAVE_THUM_SIZE");
    if (sz) {
        int a = 0, b = 0;
        if (sscanf(sz, "%d,%d", &a, &b) == 2 && a > 0 && b > 0) { w = a; h = b; }
    }
    *tw = w; *th = h;
}

static int load_trans_wanted(void) {
    /* Official load block-wipe is NOT always played (observed on 2016/2018
       builds and condition still unknown), so keep the implementation
       disabled by default; opt in with SIM_LOADTRANS=1 for research. */
    const char *e = getenv("SIM_LOADTRANS");
    return e && *e && strcmp(e, "0") != 0;
}

static void load_transition_begin(SDL_Texture *snap) {
    if (!snap) return;
    if (!load_trans_wanted()) { SDL_DestroyTexture(snap); return; }
    if (g_load_trans_old) { SDL_DestroyTexture(g_load_trans_old); g_load_trans_old = NULL; }
    g_load_trans_old = snap;
    if (!g_load_trans_old) return;
    SDL_SetTextureBlendMode(g_load_trans_old, SDL_BLENDMODE_NONE);
    if (!g_load_trans_comp) {
        g_load_trans_comp = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_ARGB8888,
                                              SDL_TEXTUREACCESS_TARGET,
                                              WIN_W, WIN_H);
    }
    if (!g_load_trans_comp) {
        SDL_DestroyTexture(g_load_trans_old); g_load_trans_old = NULL; return;
    }
    g_load_trans_active = 1;
    g_load_trans_t0 = SDL_GetTicks();
    if (getenv("SIM_TRACE"))
        lune_logf("[loadtrans] start dur=%dms\n", LTRANS_TOTAL_MS);
}

/* Build composite frame into g_load_trans_comp; returns it while active. */
static SDL_Texture *load_transition_build(Uint64 now) {
    if (!g_load_trans_active || !g_load_trans_old || !g_load_trans_comp) return NULL;
    Uint64 el = now >= g_load_trans_t0 ? now - g_load_trans_t0 : 0;
    if (el >= (Uint64)LTRANS_TOTAL_MS) {
        g_load_trans_active = 0;
        return NULL;
    }
    SDL_Texture *prev = SDL_GetRenderTarget(g_ren);
    if (!SDL_SetRenderTarget(g_ren, g_load_trans_comp)) return NULL;
    SDL_SetRenderDrawColor(g_ren, 0, 0, 0, 255);
    SDL_RenderClear(g_ren);
    SDL_FRect full = { 0, 0, (float)WIN_W, (float)WIN_H };
    SDL_SetTextureBlendMode(g_load_trans_old, SDL_BLENDMODE_NONE);
    SDL_RenderTexture(g_ren, g_load_trans_old, NULL, &full);
    SDL_SetTextureBlendMode(g_frame_tex, SDL_BLENDMODE_NONE);
    for (int r = 0; r < LTRANS_ROWS; r++) {
        for (int c = 0; c < LTRANS_COLS; c++) {
            Uint64 start = (Uint64)(c + r) * LTRANS_STEP_MS;
            if (el <= start) continue;
            Uint64 local = el - start;
            int sz = (int)(local * (Uint64)LTRANS_TILE / (Uint64)LTRANS_TILE_MS);
            if (sz <= 0) continue;
            if (sz > LTRANS_TILE) sz = LTRANS_TILE;
            SDL_FRect sr = { (float)(c * LTRANS_TILE), (float)(r * LTRANS_TILE),
                             (float)sz, (float)sz };
            SDL_RenderTexture(g_ren, g_frame_tex, &sr, &sr);
        }
    }
    SDL_SetRenderTarget(g_ren, prev);
    return g_load_trans_comp;
}

/* G20/0x0385 captured frames stored as "capdata%03d" background textures */
#define CAP_MAX 16
typedef struct { int used; int slot; UiTex t; } CapEntry;
static CapEntry g_caps[CAP_MAX];

static UiTex *capture_lookup(const char *name) {
    if (!name || strncmp(name, "capdata", 7) != 0) return NULL;
    const char *q = name + 7;
    if (*q < '0' || *q > '9') return NULL;
    int slot = atoi(q);
    for (int i = 0; i < CAP_MAX; i++)
        if (g_caps[i].used && g_caps[i].slot == slot && g_caps[i].t.tex)
            return &g_caps[i].t;
    return NULL;
}

static void capture_free_all(void) {
    for (int i = 0; i < CAP_MAX; i++) {
        if (g_caps[i].t.tex) SDL_DestroyTexture(g_caps[i].t.tex);
        memset(&g_caps[i], 0, sizeof(g_caps[i]));
    }
}

static void on_vm_capture(int slot) {
    if (!g_frame_tex || !g_ren) return;
    float fw = 0.0f, fh = 0.0f;
    SDL_GetTextureSize(g_frame_tex, &fw, &fh);
    int w = (int)fw, h = (int)fh;
    if (w <= 0 || h <= 0) return;
    /* GPU copy of the current frame into an offscreen target texture; the
       captured frame is drawn full-screen as an opaque background. */
    SDL_Texture *tx = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_ARGB8888,
                                        SDL_TEXTUREACCESS_TARGET, w, h);
    if (!tx) return;
    if (!gpu_copy_to_target(g_frame_tex, tx, NULL, NULL, 1)) {
        SDL_DestroyTexture(tx);
        return;
    }
    SDL_SetTextureBlendMode(tx, SDL_BLENDMODE_NONE);
    int idx = -1, freei = -1;
    for (int i = 0; i < CAP_MAX; i++) {
        if (g_caps[i].used && g_caps[i].slot == slot) { idx = i; break; }
        if (!g_caps[i].used && freei < 0) freei = i;
    }
    if (idx < 0) idx = freei;
    if (idx < 0) { idx = 0; if (g_caps[0].t.tex) SDL_DestroyTexture(g_caps[0].t.tex); }
    CapEntry *e = &g_caps[idx];
    memset(e, 0, sizeof(*e));
    e->used = 1;
    e->slot = slot;
    e->t.tex = tx;
    e->t.w = w; e->t.h = h;
    e->t.cw = WIN_W; e->t.ch = WIN_H;
    e->t.px = 0; e->t.py = 0; e->t.pt = 0;
    if (getenv("SIM_TRACE")) lune_logf("[capture] slot=%d %dx%d\n", slot, w, h);
}

typedef struct { char action[32]; int x, y, w, h, sx, sy; } BarBtn;
static BarBtn g_bar_btns[32];
static int g_bar_n;
/* [MESSAGEWINDOW] TWM/TWB groups:
   group 1 = right-edge vertical menu (TWM_*_01), group 2 = bottom toolbar (TWM_*_02) */
typedef struct { char action[32]; int x, y, w, h, sx, sy; } SideBtn;
static SideBtn g_side_btns[8];
static int g_side_n;
static int g_side_gx, g_side_gy, g_side_gw, g_side_gh;
static int g_side_open;
static float g_side_alpha;
static int g_side_fading;
static Uint64 g_side_fade_t0;
static int g_side_hover = -1;
static int g_side_pressed;
static int g_want_exit = 0;

/* official confirmation dialog (sys_message_base_01 = exit,
   sys_message_base_02 = return to title) shown for TITLE/EXIT buttons,
   script G40/0000 (title END) and window-close requests */
static int g_confirm_kind = 0; /* 1 exit, 2 title, 3 save overwrite, 4 load, 5 quick load */
static int g_confirm_press = -1;
static int g_confirm_slot;
static int g_confirm_action;   /* 0 none, 1 save, 2 load, 3 quick load (applied after YES) */
static int g_pending_action, g_pending_slot;
static int g_sysnotice_kind;   /* 6 = quick-save message */
static Uint64 g_sysnotice_until;
static void confirm_open(int kind);
static void confirm_no(void);
static void confirm_yes(void);
static int confirm_hit(float mx, float my);
static void draw_confirm_dialog(void);
static void side_menu_close_immediate(void);
static int g_bar_w, g_bar_h, g_bar_gx, g_bar_gy;
/* 2018 build TWB layouts (driven by TEXT_BUTTON_TYPE_01/02):
   - TYPE_01=2: group 1 is a top hover menu (canvas TWM_*_01 anchored top-left)
   - TYPE_02=0: group 0 is a persistent toolbar on the message window canvas
     (button coords are relative to MW_DRAW_POS_X/Y; frame = sys_window_frame) */
static BarBtn g_top_btns[16];
static int g_top_n;
static int g_top_h = 48;
static int g_top_press = -1;
static int g_top_in_strip;
static BarBtn g_ptb_btns[16];
static int g_ptb_n;
static int g_ptb_press = -1;
static float g_bottom_off = 78.0f;
static int g_bottom_anim;
static Uint64 g_bottom_t0;
static int g_bottom_hover;
static int g_text_hidden;
static int g_log_open;
static int g_log_page;
#define LOG_MAX 256
typedef struct { char speaker[96]; char text[4096]; } LogEnt;
static LogEnt g_log[LOG_MAX];
static int g_log_n;

/* REAL delete-confirm dialog (captured via Lutris GE-Proton):
   453..826 x 270..429 outer 1px #d8d8d8 frame, vertical translucent dark
   gradient, message at y306, YES/NO 104x26 outlined boxes at y368..393 */
static TTF_Font *g_font_dialog_msg;
static TTF_Font *g_font_dialog_btn;
static int g_sl_del_armed;   /* データ削除 mode armed */
static int g_sl_del_dialog;  /* confirmation dialog open */
static int g_sl_del_id;      /* slot id pending deletion */
static void slot_delete_dialog_draw(Uint8 ga);

/* save/load slot screen state */
static int g_sl_open;        /* 0 closed, 1 load screen, 2 save screen */
static int g_sl_page;        /* 0..SAVE_PAGE_MAX-1 */
static int g_sl_auto;        /* 1 = auto-save slot view */
static int g_sl_cursor;      /* 0..9 */
static int g_sl_exists[10];
static char g_sl_sum[10][240];
static uint64_t g_sl_ts[10];
static SDL_Texture *g_sl_tex[10];
static SDL_Texture *g_sl_thumbsrc;
static int g_sl_need_thumb;
static float g_sl_alpha = 1.0f;
static int g_sl_closing;
static Uint64 g_sl_anim_t0;
static float g_sl_anim_from = 0.0f, g_sl_anim_to = 1.0f;
static Uint64 g_sl_anim_dur = 350;
static char g_shown_bg[64];
static char g_prev_bg[64];
static UiTex *g_bgtex = NULL;
static int g_bg_kind;
static int g_prev_kind;
static UiTex *g_prev_tex;
static int g_trans_type;
static Uint64 g_trans_t0, g_trans_dur;
static char g_fx_shown[64];
static Uint64 g_fx_t0;
static Uint64 g_wait_until;
/* state captured when the status (侵食度) HUD button launches miniscenario3
   from an EV_WAIT map frame; restored after the modal overlay is dismissed */
typedef struct {
    int valid;
    Event ev;
    int have;
    Uint64 wait_remain;
} StatusReturn;
static StatusReturn g_stat_ret;
static void status_overlay_dismiss(Event *ev, int *have, int *sel) {
    vm_status_close();
    if (g_stat_ret.valid) {
        *ev = g_stat_ret.ev;
        *have = g_stat_ret.have;
        g_wait_until = SDL_GetTicks() + g_stat_ret.wait_remain;
        g_stat_ret.valid = 0;
    } else {
        *have = 0;
    }
    *sel = 0;
}
static float g_mouse_x = WIN_W / 2.0f, g_mouse_y = WIN_H / 2.0f;
static int g_mouse_down;
static int g_choice_press = -1;
static int g_menu_press = -1;

/* Responsive UI gating: some configured buttons are only drawn/clickable
   when their context exists (VOICE needs a voice on the current line;
   QSAVE/QLOAD and SAVE/LOAD are hidden while an EXTRA scene recollection
   is replaying; the title LOAD item needs at least one save). */
static const Event *g_ui_ev;
static int g_ui_have;
static int save_any_exists(void);
static int title_menu_state(const Event *ev, int have);
static int ext_twb_allowed(const Event *ev, int have);
static int ui_action_visible(const char *action) {
    if (!action) return 0;
    if (strcasecmp(action, "VOICE") == 0)
        return g_ui_have && g_ui_ev && g_ui_ev->type == EV_TEXT &&
               g_ui_ev->voice[0] != 0;
    if (vm_replay_active()) {
        if (strcasecmp(action, "QSAVE") == 0 || strcasecmp(action, "QLOAD") == 0 ||
            strcasecmp(action, "SAVE") == 0 || strcasecmp(action, "LOAD") == 0)
            return 0;
    }
    return 1;
}

/* EXTRA screens are full-screen custom UIs: the EXTRA top menu
   (script "view" EV_MENU), CG/HSCENE/MUSIC galleries and the character
   viewer must not summon the top hover menu, bottom toolbar or right-edge
   side menu.  Recalled-story playback (vm_replay_active) deliberately keeps
   the story toolbar (with QSAVE/QLOAD/SAVE/LOAD filtered). */
static int extra_ui_active(void) {
    if (vm_gallery_active()) return 1;
    if (vm_charaview_active()) return 1;
    if (vm_replay_active()) return 0;
    const char *sc = vm_cur_script();
    return sc && strcasecmp(sc, "view") == 0;
}

/* ---- toasts ---- */
#define MAXTOAST 6
static char g_toast[MAXTOAST][160];
static Uint64 g_toast_t[MAXTOAST];

static void push_toast(const char *m) {
    for (int i = 0; i < MAXTOAST - 1; i++) {
        memcpy(g_toast[i], g_toast[i + 1], sizeof(g_toast[i]));
        g_toast_t[i] = g_toast_t[i + 1];
    }
    snprintf(g_toast[MAXTOAST - 1], sizeof(g_toast[0]), "%s", m);
    g_toast_t[MAXTOAST - 1] = SDL_GetTicks();
}

/* ---- rendered-text texture cache (bounded LRU) --------------------------
   Text was previously re-rendered (TTF_RenderText_Blended) into a brand new
   texture and destroyed again on every frame, for every line.  On long runs
   that floods the renderer with texture alloc/free churn (and slowly grows
   driver-side memory).  Cache the rendered glyph textures instead, keyed by
   (font, colour, string), with a hard count/byte budget and LRU eviction. */
#define TXT_BUCKETS 512
#define TXT_MAX_ENT 768
#define TXT_BUDGET_BYTES (16u * 1024u * 1024u)

typedef struct TextEnt {
    struct TextEnt *hnext;
    struct TextEnt *prev, *next;
    uint64_t hash;
    TTF_Font *font;
    SDL_Color col;
    char *text;
    SDL_Texture *tex;
    int w, h;
    size_t bytes;
    Uint64 last;
} TextEnt;

static TextEnt *g_txt_bucket[TXT_BUCKETS];
static TextEnt *g_txt_head, *g_txt_tail;
static int g_txt_n;
static size_t g_txt_bytes;
static Uint64 g_txt_seq;
static Uint64 g_txt_misses, g_txt_evicts;

static uint64_t txt_hash(TTF_Font *font, const char *s, SDL_Color c) {
    uint64_t h = 1469598103934665603ULL;
    uintptr_t fp = (uintptr_t)font;
    for (int i = 0; i < (int)sizeof(fp); i++) { h ^= (fp >> (i * 8)) & 0xff; h *= 1099511628211ULL; }
    uint32_t cv = ((uint32_t)c.r << 24) | ((uint32_t)c.g << 16) | ((uint32_t)c.b << 8) | c.a;
    h ^= cv; h *= 1099511628211ULL;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        h ^= *p; h *= 1099511628211ULL;
    }
    return h;
}

static void txt_lru_remove(TextEnt *e) {
    if (e->prev) e->prev->next = e->next; else g_txt_head = e->next;
    if (e->next) e->next->prev = e->prev; else g_txt_tail = e->prev;
    e->prev = e->next = NULL;
}

static void txt_lru_push(TextEnt *e) {
    e->prev = NULL;
    e->next = g_txt_head;
    if (g_txt_head) g_txt_head->prev = e;
    g_txt_head = e;
    if (!g_txt_tail) g_txt_tail = e;
}

static void txt_bucket_remove(TextEnt *e) {
    int b = (int)(e->hash % TXT_BUCKETS);
    TextEnt **pp = &g_txt_bucket[b];
    while (*pp) {
        if (*pp == e) { *pp = e->hnext; break; }
        pp = &(*pp)->hnext;
    }
    e->hnext = NULL;
}

static void txt_free(TextEnt *e) {
    txt_bucket_remove(e);
    txt_lru_remove(e);
    if (e->tex) SDL_DestroyTexture(e->tex);
    if (e->bytes && g_txt_bytes >= e->bytes) g_txt_bytes -= e->bytes; else g_txt_bytes = 0;
    free(e->text);
    free(e);
    if (g_txt_n > 0) g_txt_n--;
    g_txt_evicts++;
}

static void text_cache_shutdown(void) {
    TextEnt *e = g_txt_head;
    while (e) { TextEnt *n = e->next; txt_free(e); e = n; }
    memset(g_txt_bucket, 0, sizeof(g_txt_bucket));
    g_txt_head = g_txt_tail = NULL;
    g_txt_n = 0; g_txt_bytes = 0;
}

static void draw_text_cached(TTF_Font *font, const char *s, float x, float y, SDL_Color col) {
    if (!s || !*s || !font) return;
    uint64_t h = txt_hash(font, s, col);
    int b = (int)(h % TXT_BUCKETS);
    for (TextEnt *e = g_txt_bucket[b]; e; e = e->hnext) {
        if (e->hash == h && e->font == font &&
            e->col.r == col.r && e->col.g == col.g && e->col.b == col.b && e->col.a == col.a &&
            strcmp(e->text, s) == 0) {
            e->last = ++g_txt_seq;
            txt_lru_remove(e);
            txt_lru_push(e);
            SDL_FRect dst = { x, y, (float)e->w, (float)e->h };
            SDL_RenderTexture(g_ren, e->tex, NULL, &dst);
            return;
        }
    }
    g_txt_misses++;
#ifdef __SWITCH__
    lune_logf("[txt] miss t=%llu %s\n", (unsigned long long)SDL_GetTicks(), s);
#endif
    SDL_Surface *surf = TTF_RenderText_Blended(font, s, 0, col);
    if (!surf) return;
    SDL_Texture *tex = SDL_CreateTextureFromSurface(g_ren, surf);
    int w = surf->w, hh = surf->h;
    SDL_DestroySurface(surf);
    if (!tex) return;
    TextEnt *e = (TextEnt *)calloc(1, sizeof(*e));
    char *copy = NULL;
    if (e) copy = strdup(s);
    if (!e || !copy) {
        free(e); free(copy); SDL_DestroyTexture(tex);
        return;
    }
    e->hash = h; e->font = font; e->col = col; e->text = copy;
    e->tex = tex; e->w = w; e->h = hh;
    e->bytes = (size_t)w * (size_t)hh * 4u;
    e->last = ++g_txt_seq;
    e->hnext = g_txt_bucket[b];
    g_txt_bucket[b] = e;
    txt_lru_push(e);
    g_txt_n++; g_txt_bytes += e->bytes;
    /* enforce bounds with LRU eviction (keep the entry we just created) */
    while ((g_txt_n > TXT_MAX_ENT || g_txt_bytes > TXT_BUDGET_BYTES) &&
           g_txt_tail && g_txt_tail != e) {
        txt_free(g_txt_tail);
    }
    SDL_FRect dst = { x, y, (float)w, (float)hh };
    SDL_RenderTexture(g_ren, tex, NULL, &dst);
}

/* ---- basic draw ---- */
static void draw_text(const char *s, float x, float y, SDL_Color col) {
    draw_text_cached(g_font, s, x, y, col);
}

static void draw_text_font(TTF_Font *font, const char *s, float x, float y, SDL_Color col) {
    draw_text_cached(font, s, x, y, col);
}

static void draw_text_shadow(const char *s, float x, float y, SDL_Color col) {
    draw_text(s, x + 1.5f, y + 1.5f, (SDL_Color){10, 8, 14, 190});
    draw_text(s, x, y, col);
}

static void draw_text_small(const char *s, float x, float y, SDL_Color col) {
    draw_text_cached(g_font_small, s, x, y, col);
}

static int utf8_len(unsigned char c) {
    if ((c & 0x80) == 0) return 1;
    if ((c & 0xE0) == 0xC0) return 2;
    if ((c & 0xF0) == 0xE0) return 3;
    if ((c & 0xF8) == 0xF0) return 4;
    return 1;
}

/* ---- wrapped-text layout cache ----------------------------------------
   draw_wrapped() used to shape every growing prefix of the line with
   TTF_GetStringSize on every frame (O(n^2) shaping per frame).  Cache the
   resulting line split per (maxw, text); rendering each line then goes
   through the rendered-text texture cache above. */
#define WRAP_SLOTS 32
#define WRAP_MAX_LINES 96
#define WRAP_LINE_MAX 2048

typedef struct {
    int used;
    char *text;
    float maxw;
    int nl;
    char *lines[WRAP_MAX_LINES];
    Uint64 last;
} WrapEnt;

static int utf8_chars(const char *s);
static int utf8_prefix(const char *s, int chars, char *out, size_t osz);
static WrapEnt g_wrap[WRAP_SLOTS];
static Uint64 g_wrap_seq;

static void wrap_shutdown(void) {
    for (int i = 0; i < WRAP_SLOTS; i++) {
        WrapEnt *w = &g_wrap[i];
        if (!w->used) continue;
        for (int k = 0; k < w->nl; k++) free(w->lines[k]);
        free(w->text);
        memset(w, 0, sizeof(*w));
    }
}

/* ---- VULGAR_WORD red highlighting --------------------------------------
   [VULGARWORD] in srp.pac lists words (2018 build: 34 entries; old build has
   none).  When SYSTEM S_VULGAR_WORD is ON, occurrences inside the dialogue
   line are drawn in [MESSAGEWINDOW] VULGAR_WORD_COLOR (ff0000) over the
   normal text/read colour. */
#define VULGAR_MAX_WORDS 64
#define VULGAR_WORD_LEN 64
static char g_vulgar_words[VULGAR_MAX_WORDS][VULGAR_WORD_LEN];
static int g_vulgar_word_n;
static int g_vulgar_loaded;
static void load_vulgar_words(void) {
    if (g_vulgar_loaded) return;
    g_vulgar_loaded = 1;
    g_vulgar_word_n = 0;
    int n = cfg_count("VULGARWORD");
    for (int i = 0; i < n && g_vulgar_word_n < VULGAR_MAX_WORDS; i++) {
        const char *k = cfg_key_at("VULGARWORD", i);
        if (!k || !k[0] || strchr(k, '=')) continue;
        /* cfg stores raw CP932 bytes; dialogue text is UTF-8 after engine
           decode, so convert each word before substring matching. */
        char utf[VULGAR_WORD_LEN];
        if (!vm_cp932_to_utf8((const unsigned char *)k, (int)strlen(k), utf, sizeof(utf)))
            snprintf(utf, sizeof(utf), "%s", k);
        if (!utf[0]) continue;
        snprintf(g_vulgar_words[g_vulgar_word_n], VULGAR_WORD_LEN, "%s", utf);
        g_vulgar_word_n++;
    }
    if (getenv("SIM_TRACE"))
        lune_logf("[vulgar] words=%d\n", g_vulgar_word_n);
}
static int vulgar_mark_line(const char *line, unsigned char *mark, int len) {
    if (len <= 0) return 0;
    memset(mark, 0, (size_t)len);
    int any = 0;
    for (int i = 0; i < g_vulgar_word_n; i++) {
        const char *w = g_vulgar_words[i];
        size_t wl = strlen(w);
        if (wl < 2) continue;
        const char *p = line;
        while ((p = strstr(p, w)) != NULL) {
            size_t off = (size_t)(p - line);
            if (off + wl <= (size_t)len) {
                memset(mark + off, 1, wl);
                any = 1;
            }
            p++;
        }
    }
    return any;
}
static void draw_line_styled(const char *line, float x, float y, SDL_Color col,
                             const SDL_Color *vcol) {
    if (!line || !*line) return;
    if (!vcol) { draw_text_shadow(line, x, y, col); return; }
    int len = (int)strlen(line);
    if (len >= WRAP_LINE_MAX) len = WRAP_LINE_MAX - 1;
    unsigned char mark[WRAP_LINE_MAX];
    if (!vulgar_mark_line(line, mark, len)) {
        draw_text_shadow(line, x, y, col);
        return;
    }
    float cx = x;
    int i = 0;
    while (i < len) {
        int m = mark[i] ? 1 : 0;
        int j = i + 1;
        while (j < len && (mark[j] ? 1 : 0) == m) j++;
        char seg[WRAP_LINE_MAX];
        int sl = j - i;
        memcpy(seg, line + i, (size_t)sl);
        seg[sl] = 0;
        SDL_Color sc = m ? *vcol : col;
        draw_text_cached(g_font, seg, cx + 1.5f, y + 1.5f, (SDL_Color){10, 8, 14, 190});
        draw_text_cached(g_font, seg, cx, y, sc);
        int sw = 0, sh = 0;
        TTF_GetStringSize(g_font, seg, 0, &sw, &sh);
        cx += (float)sw;
        i = j;
    }
}

static float draw_wrapped_impl(const char *text, float x, float y, float maxw,
                               float lineh, SDL_Color col, const SDL_Color *vcol,
                               int reveal_chars) {
    if (!text) return y;
    WrapEnt *hit = NULL;
    for (int i = 0; i < WRAP_SLOTS; i++) {
        WrapEnt *w = &g_wrap[i];
        if (w->used && w->maxw == maxw && strcmp(w->text, text) == 0) { hit = w; break; }
    }
    if (!hit) {
        static char wlines[WRAP_MAX_LINES][WRAP_LINE_MAX];
        int nl = 0;
        char line[WRAP_LINE_MAX];
        int ll = 0;
        line[0] = 0;
        const char *p = text;
        while (*p) {
            int n = utf8_len((unsigned char)*p);
            if (*p == '\n') {
                if (nl < WRAP_MAX_LINES)
                    snprintf(wlines[nl++], WRAP_LINE_MAX, "%s", line);
                ll = 0;
                line[0] = 0;
                p++;
                continue;
            }
            char ch[8];
            memcpy(ch, p, (size_t)n);
            ch[n] = 0;
            char test[2200];
            snprintf(test, sizeof(test), "%s%s", line, ch);
            int tw = 0, th = 0;
            TTF_GetStringSize(g_font, test, 0, &tw, &th);
            if (tw > (int)maxw && ll > 0) {
                if (nl < WRAP_MAX_LINES)
                    snprintf(wlines[nl++], WRAP_LINE_MAX, "%s", line);
                ll = 0;
                line[0] = 0;
                snprintf(line, sizeof(line), "%s", ch);
                ll = (int)strlen(line);
            } else {
                snprintf(line, sizeof(line), "%s", test);
                ll = (int)strlen(line);
            }
            p += n;
        }
        if (line[0]) {
            if (nl < WRAP_MAX_LINES)
                snprintf(wlines[nl++], WRAP_LINE_MAX, "%s", line);
        }
        int slot = -1;
        for (int i = 0; i < WRAP_SLOTS; i++) if (!g_wrap[i].used) { slot = i; break; }
        if (slot < 0) {
            Uint64 oldest = UINT64_MAX;
            for (int i = 0; i < WRAP_SLOTS; i++)
                if (g_wrap[i].last < oldest) { oldest = g_wrap[i].last; slot = i; }
        }
        WrapEnt *w = &g_wrap[slot];
        if (w->used) {
            for (int k = 0; k < w->nl; k++) free(w->lines[k]);
            free(w->text);
        }
        memset(w, 0, sizeof(*w));
        w->used = 1;
        w->text = strdup(text);
        w->maxw = maxw;
        w->nl = nl;
        for (int k = 0; k < nl; k++) w->lines[k] = strdup(wlines[k]);
        if (!w->text) { w->used = 0; return y; }
        w->last = ++g_wrap_seq;
        hit = w;
    } else {
        hit->last = ++g_wrap_seq;
    }
    int remain = reveal_chars; /* <0: full text */
    for (int i = 0; i < hit->nl; i++) {
        if (hit->lines[i] && hit->lines[i][0]) {
            if (remain < 0) {
                draw_line_styled(hit->lines[i], x, y, col, vcol);
            } else if (remain > 0) {
                int lc = utf8_chars(hit->lines[i]);
                if (remain >= lc) {
                    draw_line_styled(hit->lines[i], x, y, col, vcol);
                    remain -= lc;
                } else {
                    /* Typewriter reveal without re-shaping: layout the full line once
                       and clip it to the pixel width of the visible prefix. */
                    char pfx[WRAP_LINE_MAX];
                    utf8_prefix(hit->lines[i], remain, pfx, sizeof(pfx));
                    int pw = 0, ph = 0;
                    TTF_GetStringSize(g_font, pfx, 0, &pw, &ph);
                    if (pw > 0) {
                        SDL_Rect prev_clip;
                        bool had_clip = SDL_RenderClipEnabled(g_ren);
                        if (had_clip) SDL_GetRenderClipRect(g_ren, &prev_clip);
                        SDL_Rect clip = { (int)floorf(x), (int)floorf(y - 4.0f),
                                          pw + 2, (int)ceilf(lineh) + 10 };
#ifdef __SWITCH__
                        {
                            static int last_rev = -1;
                            if (remain != last_rev) {
                                last_rev = remain;
                                float sx = 0, sy = 0;
                                SDL_GetRenderScale(g_ren, &sx, &sy);
                                int lw = 0, lh2 = 0;
                                TTF_GetStringSize(g_font, hit->lines[i], 0, &lw, &lh2);
                                lune_logf("[txt] rev=%d/%d pw=%d linew=%d clip=%d,%d,%d,%d scale=%.2f,%.2f\n",
                                        remain, lc, pw, lw, clip.x, clip.y, clip.w, clip.h, sx, sy);
                            }
                        }
#endif
                        SDL_SetRenderClipRect(g_ren, &clip);
                        draw_line_styled(hit->lines[i], x, y, col, vcol);
                        SDL_SetRenderClipRect(g_ren, had_clip ? &prev_clip : NULL);
                    }
                    remain = 0;
                }
            }
            y += lineh;
        } else {
            y += lineh;
        }
        if (remain == 0) break;
    }
    return y;
}

static float draw_wrapped_ex(const char *text, float x, float y, float maxw,
                             float lineh, SDL_Color col, const SDL_Color *vcol) {
    return draw_wrapped_impl(text, x, y, maxw, lineh, col, vcol, -1);
}

static float draw_wrapped(const char *text, float x, float y, float maxw,
                          float lineh, SDL_Color col) {
    return draw_wrapped_ex(text, x, y, maxw, lineh, col, NULL);
}

static SDL_FRect g_choice_rects[12];
static int g_n_choice_rects;

static int g_set_font_idx;

static void fonts_close_all(void) {
    TTF_Font *olds[] = { g_font, g_font_small, g_font_choice, g_font_gal,
                         g_font_slot_no, g_font_slot, g_font_dialog_msg,
                         g_font_dialog_btn };
    for (int i = 0; i < (int)(sizeof(olds) / sizeof(olds[0])); i++) {
        TTF_Font *f = olds[i];
        if (!f) continue;
        int dup = 0;
        for (int j = 0; j < i; j++) if (olds[j] == f) { dup = 1; break; }
        if (!dup) TTF_CloseFont(f);
    }
    g_font = g_font_small = g_font_choice = g_font_gal = NULL;
    g_font_slot_no = g_font_slot = g_font_dialog_msg = g_font_dialog_btn = NULL;
}

/* (Re)open every TTF_Font from the active S_FONT_SELECT preset:
   0 = gothic (Noto Sans CJK), 1 = serif (Noto Serif CJK), 2 = large
   (Noto Sans CJK at 1.15x size).  Rendered-text and wrap caches are dropped
   first: their keys reference the old TTF_Font pointers and old glyph
   advances, so stale entries must not survive a font swap. */
static int load_fonts(void) {
    static const char *sans_paths[] = {
        "romfs:/DroidSansFallback.ttf",
        "sdmc:/switch/vnrun/DroidSansFallback.ttf",
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/fonts-japanese-gothic.ttf",
        "/usr/share/fonts/truetype/vlgothic/VL-Gothic-Regular.ttf",
        "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc",
        NULL
    };
    static const char *serif_paths[] = {
        "romfs:/DroidSansFallback.ttf",
        "sdmc:/switch/vnrun/DroidSansFallback.ttf",
        "/usr/share/fonts/opentype/noto/NotoSerifCJK-Regular.ttc",
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/fonts-japanese-gothic.ttf",
        "/usr/share/fonts/truetype/wqy/wqy-zenhei.ttc",
        NULL
    };
    text_cache_shutdown();
    wrap_shutdown();
    fonts_close_all();
    int idx = g_set_font_idx;
    if (idx < 0 || idx > 2) { idx = 0; g_set_font_idx = 0; }
    int fs = cfg_int("MESSAGEWINDOW", "TEXT_FONT", 26);
    int rubi = cfg_int("MESSAGEWINDOW", "RUBI_FONT_SIZE", 13);
    int cfs = cfg_int("SELECT", "SELECT_TEXT_FONT_SIZE", 24);
    float scale = (idx == 2) ? 1.15f : 0.92f;
    const char **paths = (idx == 1) ? serif_paths : sans_paths;
    const char *picked = NULL;
    for (int i = 0; paths[i]; i++) {
        g_font = TTF_OpenFont(paths[i], (float)fs * scale);
        if (g_font) { picked = paths[i]; break; }
    }
    if (!g_font) return 0;
    snprintf(g_font_path, sizeof(g_font_path), "%s", picked ? picked : "");
    g_font_small = TTF_OpenFont(picked, (float)rubi);
    if (!g_font_small) g_font_small = g_font;
    g_font_choice = TTF_OpenFont(picked, (float)cfs * (idx == 2 ? 1.0f : 0.92f));
    if (!g_font_choice) g_font_choice = g_font;
    /* slot list uses a serif face in the original game; fall back gracefully */
    const char *serifp = "/usr/share/fonts/opentype/noto/NotoSerifCJK-Regular.ttc";
    load_view_cfg();
    g_font_gal = TTF_OpenFont(serifp, (float)g_vcfg.count_font_h);
    if (!g_font_gal) g_font_gal = g_font_small;
    g_font_slot_no = TTF_OpenFont(serifp, 16.0f);
    if (!g_font_slot_no) g_font_slot_no = g_font_small;
    g_font_slot = TTF_OpenFont(serifp, 20.0f);
    if (!g_font_slot) g_font_slot = g_font;
    g_font_dialog_msg = TTF_OpenFont(serifp, 22.0f);
    if (!g_font_dialog_msg) g_font_dialog_msg = g_font_slot;
    g_font_dialog_btn = TTF_OpenFont(serifp, 26.0f);
    if (!g_font_dialog_btn) g_font_dialog_btn = g_font_slot;
    if (getenv("SIM_TRACE"))
        lune_logf("[font] preset=%d path=%s size=%.2f\n",
                idx, g_font_path, (double)fs * (double)scale);
    return 1;
}

static int reload_fonts(void) { return load_fonts(); }

static void fill_rect(float x, float y, float w, float h, Uint8 r, Uint8 g, Uint8 b, Uint8 a) {
    SDL_SetRenderDrawColor(g_ren, r, g, b, a);
    SDL_FRect fr = { x, y, w, h };
    SDL_RenderFillRect(g_ren, &fr);
}

static void stroke_rect(float x, float y, float w, float h, Uint8 r, Uint8 g, Uint8 b, Uint8 a) {
    SDL_SetRenderDrawColor(g_ren, r, g, b, a);
    SDL_FRect fr = { x, y, w, h };
    SDL_RenderRect(g_ren, &fr);
}

static void draw_background(void) {
    for (int i = 0; i < 72; i++) {
        int r = 12 + i * 2 / 3;
        int g = 14 + i / 3;
        int b = 30 + i;
        fill_rect(0, (float)(i * 10), WIN_W, 10, (Uint8)r, (Uint8)g, (Uint8)b, 255);
    }
}

/* G00/0x50 selects the message-window graphic sheet: sys_window_*01 / *02 */
static int win_style(void) {
    int st = vm_win_style();
    if (st < 1 || st > 2) st = 1;
    return st;
}
static void win_asset(char *out, size_t n, const char *base) {
    snprintf(out, n, "%s%02d", base, win_style());
}

/* draw a UI asset anchored to the bottom of its own canvas (asset place_* metadata) */
static void draw_asset_bottom(const char *name, int tint) {
    UiTex *t = ui_tex_get(g_ren, name, tint);
    if (!t || !t->tex) return;
    ui_draw_scaled(t, (float)t->px, (float)(WIN_H - t->ch + t->pt),
                   (float)t->w, (float)t->h);
}

/* draw asset placed inside a canvas whose top-left is (ox,oy) */
static void draw_asset_in_canvas(const char *name, int tint, float ox, float oy) {
    UiTex *t = ui_tex_get(g_ren, name, tint);
    if (!t || !t->tex) return;
    ui_draw_scaled(t, ox + (float)t->px, oy + (float)t->pt,
                   (float)t->w, (float)t->h);
}

/* bottom toolbar (TWM_*_02): ornamental divider + TWB group-2 buttons.
   Group 2 uses TEXT_BUTTON_TYPE_02=4 (anchor bottom, 1280x78) and the
   whole group slides up from below the screen when summoned.  Callable
   from dialogue, choice boxes and script menus alike. */
static void draw_bottom_toolbar(void) {
    if (g_sys_open || extra_ui_active()) return;
    if (g_bar_n <= 0) return; /* build without a group-2 hover toolbar */
    if (g_bottom_off >= (float)g_bar_h - 0.5f) return;
    char an[64];
    float bar_x = (float)g_bar_gx;
    float bar_y = (float)g_bar_gy + g_bottom_off;
    win_asset(an, sizeof(an), "sys_window_menu_b");
    draw_asset_in_canvas(an, 0, bar_x, bar_y);
    win_asset(an, sizeof(an), "sys_window_button");
    UiTex *btn = ui_tex_get(g_ren, an, 0);
    if (btn && btn->tex) {
        for (int i = 0; i < g_bar_n; i++) {
            BarBtn *b = &g_bar_btns[i];
            if (!ui_action_visible(b->action)) continue;
            float by = (float)b->y + g_bottom_off;
            int hov = g_mouse_x >= (float)b->x && g_mouse_x <= (float)(b->x + b->w) &&
                      g_mouse_y >= by && g_mouse_y <= by + (float)b->h;
            int st = hov ? (g_mouse_down ? 2 : 1) : 0;
            float sy = (float)b->sy + (float)(st * b->h);
            if (sy + b->h > (float)btn->h) sy = (float)b->sy;
            ui_draw_crop(btn, (float)b->sx, sy, (float)b->w, (float)b->h,
                         (float)b->x, by, (float)b->w, (float)b->h);
        }
    }
}

static void draw_persistent_toolbar(void) {
    if (g_sys_open || extra_ui_active()) return;
    int mwx = cfg_int("MESSAGEWINDOW", "MW_DRAW_POS_X", 0);
    int mwy = cfg_int("MESSAGEWINDOW", "MW_DRAW_POS_Y", 463);
    char an[64];
    UiTex *fr;
    UiTex *sheet;
    int i;
    win_asset(an, sizeof(an), "sys_window_frame");
    fr = ui_tex_get(g_ren, an, 0);
    if (!fr || !fr->tex) fr = ui_tex_get(g_ren, "sys_window_frame", 0);
    if (fr && fr->tex) {
        ui_draw_scaled(fr, (float)mwx + (float)fr->px, (float)mwy + (float)fr->pt,
                       (float)fr->w, (float)fr->h);
    }
    win_asset(an, sizeof(an), "sys_window_button");
    sheet = ui_tex_get(g_ren, an, 0);
    if (!sheet || !sheet->tex) return;
    for (i = 0; i < g_ptb_n; i++) {
        BarBtn *b = &g_ptb_btns[i];
        if (!ui_action_visible(b->action)) continue;
        int hov = g_mouse_x >= (float)b->x && g_mouse_x <= (float)(b->x + b->w) &&
                  g_mouse_y >= (float)b->y && g_mouse_y <= (float)(b->y + b->h);
        int st = hov ? ((g_ptb_press == i && g_mouse_down) ? 2 : 1) : 0;
        float sy = (float)b->sy + (float)(st * b->h);
        if (sy + (float)b->h > (float)sheet->h) sy = (float)b->sy;
        ui_draw_crop(sheet, (float)b->sx, sy, (float)b->w, (float)b->h,
                     (float)b->x, (float)b->y, (float)b->w, (float)b->h);
    }
}

static void draw_top_hover_menu(void) {
    if (g_sys_open || extra_ui_active()) return;
    char an[64];
    UiTex *bg;
    UiTex *sheet;
    int i;
    win_asset(an, sizeof(an), "sys_window_menu_a");
    bg = ui_tex_get(g_ren, an, 0);
    if (bg && bg->tex)
        ui_draw_scaled(bg, 0.0f, 0.0f, (float)WIN_W, (float)g_top_h);
    win_asset(an, sizeof(an), "sys_window_button");
    sheet = ui_tex_get(g_ren, an, 0);
    if (!sheet || !sheet->tex) return;
    for (i = 0; i < g_top_n; i++) {
        BarBtn *b = &g_top_btns[i];
        if (!ui_action_visible(b->action)) continue;
        int hov = g_mouse_y < (float)g_top_h &&
                  g_mouse_x >= (float)b->x && g_mouse_x <= (float)(b->x + b->w) &&
                  g_mouse_y >= (float)b->y && g_mouse_y <= (float)(b->y + b->h);
        int st = hov ? ((g_top_press == i && g_mouse_down) ? 2 : 1) : 0;
        float sy = (float)b->sy + (float)(st * b->h);
        if (sy + (float)b->h > (float)sheet->h) sy = (float)b->sy;
        ui_draw_crop(sheet, (float)b->sx, sy, (float)b->w, (float)b->h,
                     (float)b->x, (float)b->y, (float)b->w, (float)b->h);
    }
}

static int ptb_hit(float mx, float my) {
    int i;
    for (i = 0; i < g_ptb_n; i++) {
        BarBtn *b = &g_ptb_btns[i];
        if (!ui_action_visible(b->action)) continue;
        if (mx >= (float)b->x && mx <= (float)(b->x + b->w) &&
            my >= (float)b->y && my <= (float)(b->y + b->h)) return i;
    }
    return -1;
}

static int top_hover_hit(float mx, float my) {
    int i;
    if (my >= (float)g_top_h) return -1;
    for (i = 0; i < g_top_n; i++) {
        BarBtn *b = &g_top_btns[i];
        if (!ui_action_visible(b->action)) continue;
        if (mx >= (float)b->x && mx <= (float)(b->x + b->w) &&
            my >= (float)b->y && my <= (float)(b->y + b->h)) return i;
    }
    return -1;
}

/* click-wait animation (CW_* config) with style-specific sheet; shown while
   the engine waits for a click / choice (also for narration without the
   message-window band) */
static void draw_click_wait_anim(void) {
    int mwx = cfg_int("MESSAGEWINDOW", "MW_DRAW_POS_X", 0);
    int mwy = cfg_int("MESSAGEWINDOW", "MW_DRAW_POS_Y", 463);
    char an[64];
    int cwx = mwx + cfg_int("MESSAGEWINDOW", "CW_DRAW_POS_X", 1103);
    int cwy = mwy + cfg_int("MESSAGEWINDOW", "CW_DRAW_POS_Y", 177);
    int cww = cfg_int("MESSAGEWINDOW", "CW_DRAW_WIDTH", 36);
    int cwh = cfg_int("MESSAGEWINDOW", "CW_DRAW_HEIGHT", 36);
    int cwt = cfg_int("MESSAGEWINDOW", "CW_DRAW_TIME", 50);
    int cwp = cfg_int("MESSAGEWINDOW", "CW_DRAW_PAT", 28);
    win_asset(an, sizeof(an), "sys_click_wait");
    UiTex *cw = ui_tex_get(g_ren, an, 0);
    if (cw && cw->tex && cwp > 0) {
        static Uint64 t0 = 0;
        Uint64 now = SDL_GetTicks();
        if (!t0) t0 = now;
        int fr = (int)((now - t0) / (Uint64)(cwt > 0 ? cwt : 50)) % cwp;
        float sx = (cwp > 1) ? (float)fr * (float)(cw->w - cww) / (float)(cwp - 1) : 0.0f;
        ui_draw_crop(cw, sx, 0, (float)cww, (float)cwh,
                     (float)cwx, (float)cwy, (float)cww, (float)cwh);
    }
}

/* message-window RGB tint (SYSTEM S_WINDOW_STAT rows 2..4), applied with
   SDL_SetTextureColorMod over the alpha-modulated sys_window_base */
static int g_set_win_rgb[3] = {255,255,255};

static void draw_dialogue_ui(int emit_voice, const char *voice) {
    int mwx = cfg_int("MESSAGEWINDOW", "MW_DRAW_POS_X", 0);
    int mwy = cfg_int("MESSAGEWINDOW", "MW_DRAW_POS_Y", 463);
    char an[64];
    /* message window base (MW_DRAW_POS_*, asset place_top inside its canvas) */
    if (g_set_window_base_draw) {
        win_asset(an, sizeof(an), "sys_window_base");
        UiTex *wt = ui_tex_get(g_ren, an, 1);
        if (wt && wt->tex) {
            int op = g_set_window_stat;
            if (op < 0 || op > 255) op = 255;
            int wr = g_set_win_rgb[0], wg = g_set_win_rgb[1], wb = g_set_win_rgb[2];
            if (wr < 0) wr = 0; else if (wr > 255) wr = 255;
            if (wg < 0) wg = 0; else if (wg > 255) wg = 255;
            if (wb < 0) wb = 0; else if (wb > 255) wb = 255;
            SDL_SetTextureAlphaMod(wt->tex, (Uint8)op);
            SDL_SetTextureColorMod(wt->tex, (Uint8)wr, (Uint8)wg, (Uint8)wb);
            ui_draw_scaled(wt, (float)mwx + (float)wt->px, (float)mwy + (float)wt->pt,
                           (float)wt->w, (float)wt->h);
            SDL_SetTextureColorMod(wt->tex, 255, 255, 255);
            SDL_SetTextureAlphaMod(wt->tex, 255);
        }
    }
    draw_bottom_toolbar();
    draw_click_wait_anim();
    (void)emit_voice; (void)voice;
}

/* typewriter/voice-wait state (helpers defined after the settings block) */
static Uint64 g_txt_t0;
static int g_txt_force_full, g_txt_done;
static int text_interval_ms(void);
static int utf8_chars(const char *s);
static int utf8_prefix(const char *s, int chars, char *out, size_t osz);

/* message text/name inside the dialogue window (shared by EV_TEXT and a
   CHOICE that directly follows text: prompt + options shown together) */
static int g_set_read_color;
static int g_set_vulgar;

static void draw_dialogue_text(const Event *ev, Uint64 now) {
    int mwx = cfg_int("MESSAGEWINDOW", "MW_DRAW_POS_X", 0);
    int mwy = cfg_int("MESSAGEWINDOW", "MW_DRAW_POS_Y", 463);
    int mww = cfg_int("MESSAGEWINDOW", "MW_DRAW_WIDTH", 1280);
    int txtx = mwx + cfg_int("MESSAGEWINDOW", "TEXT_DRAW_POS_X", 220);
    int txty = mwy + cfg_int("MESSAGEWINDOW", "TEXT_DRAW_POS_Y", 137);
    int npx = mwx + cfg_int("MESSAGEWINDOW", "NP_DRAW_POS_X", 226)
                  + cfg_int("MESSAGEWINDOW", "NAME_DRAW_PLUS_X", 0);
    int npy = mwy + cfg_int("MESSAGEWINDOW", "NP_DRAW_POS_Y", 114)
                  + cfg_int("MESSAGEWINDOW", "NAME_DRAW_PLUS_Y", 0);
    unsigned char tr, tg, tb;
    cfg_color("MESSAGEWINDOW", "TEXT_COLOR", 0xffffff, &tr, &tg, &tb);
    SDL_Color tcol = { tr, tg, tb, 255 };
    if (ev->read && g_set_read_color) {
        cfg_color("MESSAGEWINDOW", "TEXT_READ_COLOR", 0xffff00, &tr, &tg, &tb);
        tcol = (SDL_Color){ tr, tg, tb, 255 };
    }
    SDL_Color vcol = { 255, 0, 0, 255 };
    const SDL_Color *vcolp = NULL;
    if (g_set_vulgar) {
        load_vulgar_words();
        if (g_vulgar_word_n > 0) {
            cfg_color("MESSAGEWINDOW", "VULGAR_WORD_COLOR", 0xff0000, &tr, &tg, &tb);
            vcol = (SDL_Color){ tr, tg, tb, 255 };
            vcolp = &vcol;
        }
    }
    int maxw = mww - 2 * cfg_int("MESSAGEWINDOW", "TEXT_DRAW_POS_X", 220);
    int lh = TTF_GetFontHeight(g_font) - 2;
    /* SYSTEM テキスト速度: reveal one character per interval; a click while
       typing completes the line first (handled by the input branch). */
    int total = utf8_chars(ev->text);
    int shown = total;
    int is_text = (ev->type == EV_TEXT);
    if (is_text) {
        if (g_txt_force_full || total <= 0) {
            shown = total;
        } else {
            Uint64 el = now > g_txt_t0 ? now - g_txt_t0 : 0;
            int iv = text_interval_ms();
            if (iv < 1) iv = 1;
            shown = 1 + (int)(el / (Uint64)iv);
            if (shown > total) shown = total;
        }
        g_txt_done = (shown >= total) ? 1 : 0;
    }
    if (ev->speaker[0]) draw_text_shadow(ev->speaker, (float)npx, (float)npy, tcol);
    if (ev->speaker[0]) {
        char qt[8400];
        snprintf(qt, sizeof(qt), "\xe3\x80\x8c%s\xe3\x80\x8d", ev->text);
        int rev = -1;
        if (is_text && shown < total) rev = shown + 1; /* visible opening quote + shown chars */
        draw_wrapped_impl(qt, (float)txtx, (float)txty, (float)maxw, (float)lh, tcol, vcolp, rev);
    } else {
        draw_wrapped_impl(ev->text, (float)txtx, (float)txty, (float)maxw, (float)lh, tcol, vcolp,
                          is_text ? shown : -1);
    }
}

static int peek_inherit_slot(int slot, char *summary, size_t sn);
static int commit_inherit_slot(int slot, const char *summary_hint);

static int inherit_slot_at(float mx, float my) {
    /* 5 columns x 2 rows grid (INHERITSAVE: 10 slots) */
    int gx = 90, gy = 150, cw = 220, ch = 230, gap = 12;
    for (int i = 0; i < 10; i++) {
        int cx = gx + (i % 5) * (cw + gap);
        int cy = gy + (i / 5) * (ch + gap);
        if (mx >= cx && mx <= cx + cw && my >= cy && my <= cy + ch) return i;
    }
    return -1;
}

static void draw_inherit_ui(Event *ev, int sel) {
    (void)ev;
    SDL_SetRenderDrawBlendMode(g_ren, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(g_ren, 0, 0, 0, 190);
    SDL_FRect full = { 0, 0, (float)WIN_W, (float)WIN_H };
    SDL_RenderFillRect(g_ren, &full);
    draw_text("引き継ぎ用データの保存先を選択", 430, 95, (SDL_Color){255, 240, 200, 255});
    int gx = 90, gy = 150, cw = 220, ch = 230, gap = 12;
    for (int i = 0; i < 10; i++) {
        int cx = gx + (i % 5) * (cw + gap);
        int cy = gy + (i / 5) * (ch + gap);
        char sum[240] = "";
        int has = peek_inherit_slot(i, sum, sizeof(sum));
        SDL_SetRenderDrawColor(g_ren, 28, 34, 48, 230);
        SDL_FRect r = { (float)cx, (float)cy, (float)cw, (float)ch };
        SDL_RenderFillRect(g_ren, &r);
        SDL_Color bd = (i == sel) ? (SDL_Color){255, 210, 90, 255} : (SDL_Color){130, 140, 160, 255};
        SDL_SetRenderDrawColor(g_ren, bd.r, bd.g, bd.b, 255);
        SDL_RenderRect(g_ren, &r);
        char no[32];
        snprintf(no, sizeof(no), "No.%03d", i);
        draw_text(no, (float)(cx + 12), (float)(cy + 12), bd);
        if (has) {
            char cut[40] = "";
            size_t l = strlen(sum);
            if (l > 26) { l = 26; while (l > 0 && ((unsigned char)sum[l] & 0xc0) == 0x80) l--; }
            memcpy(cut, sum, l); cut[l] = 0;
            draw_text(cut, (float)(cx + 12), (float)(cy + 48), (SDL_Color){230, 230, 230, 255});
            draw_text("（上書き）", (float)(cx + 12), (float)(cy + 78), (SDL_Color){180, 180, 180, 255});
        } else {
            draw_text("空き", (float)(cx + 12), (float)(cy + 48), (SDL_Color){160, 170, 190, 255});
        }
    }
    draw_text("[クリック/ENTER] 保存  [ESC/右クリック] やめる", 380, 655, (SDL_Color){220, 224, 235, 255});
}

static void draw_roulette_ui(int elapsed, int result, const char *name) {
    (void)name;
    /* Official macro _roulette_select[ROULETTE1]:
       G_Roulette01=roulette01 (644x484 wheel), G_Roulette02=roulette02
       (24x202 needle), G_Roulette_Pos=576,106, ClickStartWait=1500ms. */
    const float gx = 576.0f, gy = 106.0f;
    UiTex *wheel = ui_tex_get(g_ren, "roulette01", 0);
    if (wheel && wheel->tex) {
        SDL_SetTextureBlendMode(wheel->tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureAlphaMod(wheel->tex, 255);
        SDL_FRect dst = { gx, gy, (float)wheel->w, (float)wheel->h };
        SDL_RenderTexture(g_ren, wheel->tex, NULL, &dst);
    } else {
        /* fallback if asset pack is missing */
        SDL_SetRenderDrawBlendMode(g_ren, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(g_ren, 24, 28, 44, 235);
        SDL_FRect box = { gx, gy, 644.0f, 484.0f };
        SDL_RenderFillRect(g_ren, &box);
        SDL_SetRenderDrawColor(g_ren, 255, 210, 90, 255);
        SDL_RenderRect(g_ren, &box);
    }
    /* Needle pivots on the small orb at its top and swings around the wheel
       centre; ease-out over ClickStartWait=1500ms, landing in the sector
       matching the rolled penalty tier (<=7/ >95, <=36, <=77, rest). */
    UiTex *pin = ui_tex_get(g_ren, "roulette02", 0);
    if (pin && pin->tex) {
        float cx = gx + 322.0f, cy = gy + 242.0f;
        float t = (float)elapsed / 1500.0f;
        if (t < 0) t = 0;
        if (t > 1) t = 1;
        float ease = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t);
        int seg = (result <= 0x07 || result > 0x5f) ? 0 :
                  (result <= 0x24) ? 1 : (result <= 0x4d) ? 2 : 3;
        /* pointer base angle points down (6 o'clock); land on the sector
           labels painted in roulette01: -5(top), -10(right), -15(bottom-left),
           -20(top-left). */
        static const float sector[4] = { 180.0f, 270.0f, 45.0f, 135.0f };
        float angle = (5.0f * 360.0f + sector[seg]) * ease;
        SDL_SetTextureBlendMode(pin->tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureAlphaMod(pin->tex, 255);
        SDL_FRect pd = { cx - (float)pin->w * 0.5f, cy - 12.0f,
                         (float)pin->w, (float)pin->h };
        SDL_FPoint piv = { (float)pin->w * 0.5f, 12.0f };
        SDL_RenderTextureRotated(g_ren, pin->tex, NULL, &pd, angle, &piv,
                                 SDL_FLIP_NONE);
    }
}

static void draw_choices(Event *ev, int sel) {
    g_n_choice_rects = 0;
    if (ev->nopts <= 0) return;
    /* [SELECT] config + exe 0x433160/0x4333d3: option boxes are the three
       rows of sys_select (928x67 each, row 0 normal / 1 hover / 2 pressed).
       The whole option block is vertically centred around SELECT_POSY:
         y0 = POSY - (n/2)*HEIGHT - (n odd ? NEXT_Y/2 : HEIGHT/2)
                  - (n-2)*NEXT_Y
       and each next row steps by HEIGHT + NEXT_Y. */
    int sw = cfg_int("SELECT", "SELECT_WIDTH", 928);
    int sh = cfg_int("SELECT", "SELECT_HEIGHT", 67);
    int posy = cfg_int("SELECT", "SELECT_POSY", 280);
    int nx = cfg_int("SELECT", "SELECT_NEXT_X", 0);
    int ny = cfg_int("SELECT", "SELECT_NEXT_Y", 4);
    int px = cfg_int("SELECT", "SELECT_TEXT_PLUS_X", 0);
    int py = cfg_int("SELECT", "SELECT_TEXT_PLUS_Y", 0);
    int n = ev->nopts > 12 ? 12 : ev->nopts;
    float sx0 = (float)((WIN_W - sw) / 2);
    float y0 = (float)posy - (float)((n / 2) * sh)
             - (float)((n & 1) ? (ny / 2) : (sh / 2))
             - (float)((n - 2) * ny);
    UiTex *boxes = ui_tex_get(g_ren, "sys_select", 0);
    int msel = sel;
    for (int i = 0; i < n; i++) {
        float rx = sx0 + (float)(i * nx);
        float ry = y0 + (float)(i * (sh + ny));
        if (g_mouse_x >= rx && g_mouse_x <= rx + (float)sw &&
            g_mouse_y >= ry && g_mouse_y <= ry + (float)sh)
            msel = i;
    }
    for (int i = 0; i < n; i++) {
        float rx = sx0 + (float)(i * nx);
        float ry = y0 + (float)(i * (sh + ny));
        SDL_FRect r = { rx, ry, (float)sw, (float)sh };
        g_choice_rects[i] = r;
        g_n_choice_rects++;
        if (boxes && boxes->tex) {
            int row = (i == msel) ? ((g_mouse_down && g_choice_press == i) ? 2 : 1) : 0;
            ui_draw_crop(boxes, 0, (float)(row * sh), (float)sw, (float)sh,
                         rx, ry, (float)sw, (float)sh);
        }
        int tw = 0, th = 0;
        TTF_GetStringSize(g_font_choice, ev->opt_text[i], 0, &tw, &th);
        SDL_Color colr = (i == msel) ? (SDL_Color){255, 240, 210, 255}
                                     : (SDL_Color){225, 222, 228, 255};
        draw_text_font(g_font_choice, ev->opt_text[i],
                       rx + (sw - tw) / 2.0f + px, ry + (sh - th) / 2.0f + py, colr);
    }
}


/* ---------- script-driven menus (G10/0x29/0x2b/0x32/0x33/0x34) ---------- */
static int g_um_hover = -1;
/* title menu LOAD stays hidden until at least one save exists */
static int menu_item_shown(const MenuItemView *it) {
    if (!it || !it->visible) return 0;
    if (g_ui_have && g_ui_ev && g_ui_ev->type == EV_MENU &&
        title_menu_state(g_ui_ev, 1) &&
        (strcasecmp(it->label, "LOAD") == 0 || strcasecmp(it->label, "\xe3\x83\xad\xe3\x83\xbc\xe3\x83\x89") == 0))
        return save_any_exists();
    return 1;
}
static int menu_clickable(int i) {
    MenuItemView it;
    if (!vm_menu_view_get(i, &it)) return 0;
    if (!menu_item_shown(&it)) return 0;
    return it.kind == 1 || it.kind == 2 || it.kind == 3 || it.kind == 6;
}
static int menu_hit(float mx, float my) {
    int n = vm_menu_view_count();
    /* later items are drawn on top: scan backwards */
    for (int i = n - 1; i >= 0; i--) {
        MenuItemView it;
        if (!vm_menu_view_get(i, &it)) continue;
        if (!menu_clickable(i)) continue;
        if (it.kind == 2 && it.w <= 0) continue;
        if (mx >= (float)it.x && mx <= (float)(it.x + it.w) &&
            my >= (float)it.y && my <= (float)(it.y + it.h))
            return i;
    }
    return -1;
}
/* true when the current EV_MENU defines the map HUD UseItem/status buttons
   as menu items (G10/0x34 0x2020 kind1 special): they are then drawn and
   clicked through the menu, not the persistent HUD overlay. */
static int menu_has_special(void) {
    int n = vm_menu_view_count();
    for (int i = 0; i < n; i++) {
        MenuItemView it;
        if (!vm_menu_view_get(i, &it)) continue;
        if (it.kind == 1 && (it.special == 1 || it.special == 2)) return 1;
    }
    return 0;
}

static void draw_script_menu(void) {
    int n = vm_menu_view_count();
    const char *sheet = vm_menu_sheet();
    UiTex *sht = NULL;
    int sheet_tried = 0;
    int hov = menu_hit(g_mouse_x, g_mouse_y);
    /* item grid menu (UseItem00 G10/0x33 0x0021): the default selected slot
       keeps the pink-outline/lit icon; the detail card for the hovered item
       (G10 icon field 0, e.g. "Item_04_1_0", 643x127) appears only while
       the mouse pointer is over an occupied item slot (Lutris reference). */
    int sel_default = -1, hov_item = -1;
    for (int i = 0; i < n; i++) {
        MenuItemView tv;
        if (!vm_menu_view_get(i, &tv) || !menu_item_shown(&tv)) continue;
        if (tv.kind == 6 && sel_default < 0) sel_default = i;
    }
    if (hov >= 0) {
        MenuItemView hv;
        if (vm_menu_view_get(hov, &hv) && menu_item_shown(&hv) && hv.kind == 6) hov_item = hov;
    }
    int active_item = (hov_item >= 0) ? hov_item : sel_default;
    /* MENU_DEF first field: optional menu background (e.g. capdata200 for
       TakeItem00 item grid, captured by G20/0x0385) */
    const char *mbg = vm_menu_bg();
    if (mbg && mbg[0] && strcmp(mbg, "-") != 0) {
        UiTex *ct = capture_lookup(mbg);
        if (ct && ct->tex) {
            ui_draw_scaled(ct, 0, 0, (float)WIN_W, (float)WIN_H);
        } else {
            UiTex *bt0 = ui_tex_get(g_ren, mbg, 0);
            if (bt0 && bt0->tex)
                ui_draw_scaled(bt0, (float)bt0->px, (float)bt0->pt,
                               (float)bt0->w, (float)bt0->h);
        }
    }
    /* MENU_DEF base panel (e.g. 2_Select_base, Item_frame): skip the map
       menu's "0000" dummy and title screens whose base is the background. */
    const char *base = vm_menu_base();
    if (base && base[0] && strcmp(base, "0000") != 0 && strcmp(base, "-") != 0 &&
        strcmp(base, vm_bg_name()) != 0) {
        UiTex *bt = ui_tex_get(g_ren, base, 0);
        if (bt && bt->tex)
            ui_draw_scaled(bt, (float)bt->px, (float)bt->pt, (float)bt->w, (float)bt->h);
    }
    for (int i = 0; i < n; i++) {
        MenuItemView it;
        if (!vm_menu_view_get(i, &it)) continue;
        if (!menu_item_shown(&it)) continue;
        if (it.kind == 3) {
            /* G10/0x33 text/image option button: src/dst rects are given in
               the sheet's canvas coordinates.  Three stacked states:
               normal / hover / pressed (source canvas y += 0,h,2h); the
               sheet texture itself is cropped by (place_x, place_top). */
            if (!sheet_tried) { sheet_tried = 1; sht = ui_tex_get(g_ren, sheet, 0); }
            if (sht && sht->tex) {
                int st = (i == hov) ? ((g_mouse_down && g_menu_press == i) ? 2 : 1) : 0;
                float sx = (float)it.sx - (float)sht->px;
                float sy = (float)it.sy + (float)(st * it.h) - (float)sht->pt;
                float sw = (float)it.w, sh = (float)it.h;
                float dx = (float)it.x, dy = (float)it.y, dw = (float)it.w, dh = (float)it.h;
                if (sx < 0) { sw += sx; dx -= sx; dw += sx; sx = 0; }
                if (sy < 0) { sh += sy; dy -= sy; dh += sy; sy = 0; }
                if (sx + sw > (float)sht->w) { float cut = sx + sw - (float)sht->w; sw -= cut; dw -= cut; }
                if (sy + sh > (float)sht->h) { float cut = sy + sh - (float)sht->h; sh -= cut; dh -= cut; }
                if (sw > 0 && sh > 0)
                    ui_draw_crop(sht, sx, sy, sw, sh, dx, dy, dw, dh);
            }
        } else if (it.kind == 5) {
            /* G10/0x34 0x2010 image widget: crop the MENU_DEF button sheet
               at the script rectangle (dst x,y, src x,y, w,h); used for the
               item-menu detail card and the ITEM/侵食度 badges. */
            if (!sheet_tried) { sheet_tried = 1; sht = ui_tex_get(g_ren, sheet, 0); }
            if (sht && sht->tex && it.w > 0 && it.h > 0) {
                float sx = (float)it.sx - (float)sht->px;
                float sy = (float)it.sy - (float)sht->pt;
                ui_draw_crop(sht, sx, sy, (float)it.w, (float)it.h,
                             (float)it.x, (float)it.y, (float)it.w, (float)it.h);
            }
        } else if (it.kind == 6) {
            /* G10/0x33 0x0021 item icon: script gives the 90x90 source cell
               in the Item_ico sheet (sx,sy); destination = the slot anchor
               (x,y).  The sheet stacks normal / hover / pressed rows at
               source y += (0,1,2)*h. */
            if (!sheet_tried) { sheet_tried = 1; sht = ui_tex_get(g_ren, sheet, 0); }
            if (sht && sht->tex && it.w > 0 && it.h > 0) {
                int st = 0;
                if (i == active_item)
                    st = (i == hov && g_mouse_down && g_menu_press == i) ? 2 : 1;
                float sx = (float)it.sx - (float)sht->px;
                float sy = (float)it.sy + (float)(st * it.h) - (float)sht->pt;
                ui_draw_crop(sht, sx, sy, (float)it.w, (float)it.h,
                             (float)it.x, (float)it.y, (float)it.w, (float)it.h);
            }
        } else if (it.kind == 1) {
            if (it.special == 1 || it.special == 2) {
                /* map menu HUD buttons: 100x100 cells of map_button
                   (x=0 UseItem / x=100 status; row 1 normal, row 2 hover) */
                UiTex *mb = ui_tex_get(g_ren, "map_button", 0);
                if (mb && mb->tex) {
                    int st = (i == hov) ? 2 : 1;
                    ui_draw_crop(mb, it.special == 1 ? 0.0f : 100.0f,
                                 (float)(st * 100), (float)it.w, (float)it.h,
                                 (float)it.x, (float)it.y, (float)it.w, (float)it.h);
                }
                continue;
            }
            if (!sheet_tried) { sheet_tried = 1; sht = ui_tex_get(g_ren, sheet, 0); }
            if (sht && sht->tex) {
                /* every interactive sheet stores 3 copies vertically:
                   normal / hover / pressed (source y += (0,1,2)*h) */
                int st = (i == hov) ? ((g_mouse_down && g_menu_press == i) ? 2 : 1) : 0;
                float sy = (float)it.sy + (float)(st * it.h);
                if (sy + it.h > (float)sht->h) sy = (float)it.sy;
                ui_draw_crop(sht, (float)it.sx, sy, (float)it.w, (float)it.h,
                             (float)it.x, (float)it.y, (float)it.w, (float)it.h);
            }
        } else if (it.kind == 2) {
            /* title hit rect: hover/pressed uses the MENU_ON button sheet
               (e.g. title3_on) cropped at the opcode-provided hit rect */
            if (i == hov) {
                if (!sheet_tried) { sheet_tried = 1; sht = ui_tex_get(g_ren, sheet, 0); }
                if (sht && sht->tex)
                    ui_draw_crop(sht, (float)it.x, (float)it.y, (float)it.w, (float)it.h,
                                 (float)it.x, (float)it.y, (float)it.w, (float)it.h);
            }
        } else if (it.kind == 4 && it.text[0]) {
            /* value label: variable name -> integer value */
            const char *v = it.text;
            int val = -1;
            if (v[0] == '$' && v[1] && v[2]) {
                static const char *bn[7] = { "$tmp", "$glo", "$map", "$sta", "$sys", "$hsc", "$cgv" };
                for (int b = 0; b < 7; b++) {
                    size_t bl = strlen(bn[b]);
                    if (strncmp(v, bn[b], bl) == 0) {
                        int idx = atoi(v + bl);
                        val = vm_var_get(b + 1, idx);
                        break;
                    }
                }
            }
            if (val >= 0) {
                char num[32];
                snprintf(num, sizeof(num), "%d", val);
                draw_text(num, (float)it.x, (float)it.y, (SDL_Color){255, 255, 255, 255});
            }
        }
    }
    /* item detail card: only while hovering an occupied item slot */
    if (hov_item >= 0) {
        MenuItemView ci;
        if (vm_menu_view_get(hov_item, &ci) && ci.kind == 6 && ci.text[0]) {
            UiTex *ct = ui_tex_get(g_ren, ci.text, 0);
            if (ct && ct->tex) {
                float cw = (float)ct->w, ch = (float)ct->h;
                /* real capture: card 643x127 centred horizontally, y=308 */
                float cx = (float)((WIN_W - ct->w) / 2);
                ui_draw_crop(ct, 0.0f, 0.0f, cw, ch, cx, 308.0f, cw, ch);
            }
        }
    }
}

/* ---------- [SYSTEM] and [MENU] config driven menus ---------- */
static int g_sys_page = 2, g_sys_max = 5;
/* SYSTEM is modal: entering it always tears down edge hover menus and the
   bottom toolbar animation immediately, so no popup can linger/trigger. */
static void system_menu_open(int page) {
    g_sys_open = 1;
    if (page > 0) g_sys_page = page;
    side_menu_close_immediate();
    g_bottom_hover = 0;
    g_bottom_anim = 0;
    g_bottom_off = (float)g_bar_h;
    g_top_in_strip = 0;
}
typedef struct { int x, y, w, h; int page, idx, count, row; char part[48]; } SysHit;
static SysHit g_sys_hits[128];
static int g_sys_hit_n;

static int csv_split(char *s, char out[][64], int max) {
    int n = 0;
    char *p = s;
    while (n < max) {
        char *c = strchr(p, ',');
        if (c) *c = 0;
        snprintf(out[n], 64, "%s", p);
        n++;
        if (!c) break;
        p = c + 1;
        while (*p == ' ') p++;
    }
    return n;
}

static char g_save_dir[640];

/* ---------------- runtime system settings ([SYSTEM] SYS_DEF_*) ---------- */
static int g_set_textspeed = 6, g_set_autospeed = 6;
static int g_set_skip = 0, g_set_hskip = 0, g_set_sskip = 0, g_set_vskip = 0, g_set_eskip = 0;
static int g_set_auto_voice_cut = 1, g_set_read_color = 1, g_set_vulgar = 0;
static int g_set_rclick = 1, g_set_bwheel = 1, g_set_graphic = 0;
static int g_set_nsmode = 0, g_set_wsmode = 0, g_set_font = 0;
/* display settings driven by [GAMESYSTEM] WINDOW_MODE / DEF_WINDOW_*_STAT%02d
   and the SYSTEM menu parts S_SCREEN (window/fullscreen), S_NS_MODE (4:3
   list) and S_WS_MODE (16:9 list) */
static int g_set_screen_full = 0;   /* 0 = window, 1 = fullscreen */
static int g_set_screen_group = 1;  /* 0 = normal 4:3, 1 = wide 16:9 */
typedef struct { int w, h; } WinRes;
#define MAX_WIN_RES 8
static WinRes g_nres[MAX_WIN_RES], g_wres[MAX_WIN_RES];
static int g_nres_n, g_wres_n;
static int g_set_mes_confirm[8] = {1,1,1,1,1,1,1,1};
static int g_set_sound_volume[4] = {55,90,80,80}; /* BGM, voice, SE, HSE */
static int g_set_vp_vol[3] = {80,80,80};          /* voice-play effect sound rows */
static int g_set_ecstasy[2] = {1,4};              /* [0]=on/off, [1]=click count 1..5 */
static int g_set_clothes = 0;            /* 0 normal, 1 all naked */
static int g_set_startup_dialog = 0;     /* startup monitor dialog on/off */
static int g_set_voice_cut = 1;          /* click stops voice */
static int g_set_snd_bgm = 1, g_set_snd_hse = 1, g_set_snd_hse03 = 1;
static int g_set_snd_on[4] = {1,1,1,1};
static int g_set_hse_on[4] = {1,1,1,1};
static int g_set_hse03_on[4] = {1,1,1,1};
static int g_set_finish_effect = 1;
static int g_set_vp_snd[3] = {0,0,0};    /* voice-play effect rows: 0 default 1 custom */
static int g_set_espot[4] = {0,0,0,0};   /* 0 choices 1 inside 2 outside */
static int g_set_chara_vol[8] = {70,70,70,70,70,70,70,70};
static int g_set_font_idx = 0;           /* font dialog preset 0..2 */
static char g_last_voice[96];            /* last played voice for SOUND_CHECK test */
static Uint64 g_auto_delay = 1200;
static int g_want_title = 0;

/* ---------- [MAPMENU] top mode-menu bar ----------
   Config section [MAPMENU]: MMB_WIDTH / MMB_HEIGHT and
   MMB_<ACTION>=enable,x,y,src_x,src_y,w,h.  Assets (Agrd.pac):
     sys_mode_menu_base   1280x48 translucent black bar (alpha 179)
     sys_mode_menu_button 3 stacked button rows (src_y + state*h):
                          state 0 = dim (normal), 1 = bright (hover), 2 = pressed
   Verified against the real title capture: hovering the top edge of the title
   screen shows only SYSTEM / TITLE / EXIT (x = 543 / 649 / 793, y = 8). */
typedef struct { char action[24]; int x, y, sx, sy, w, h; } MapMenuBtn;
static MapMenuBtn g_mmb_btns[16];
static int g_mmb_n;
static int g_mmb_w = 1280, g_mmb_h = 48;
static int g_mmb_press = -1;
static int g_mmb_visible;
static int g_before_title = 1; /* startup logo / disclaimer / brand pages */

static int mapmenu_is_title_action(const char *a) {
    return strcasecmp(a, "SYSTEM") == 0 || strcasecmp(a, "TITLE") == 0 ||
           strcasecmp(a, "EXIT") == 0;
}

static void load_mapmenu_cfg(void) {
    g_mmb_n = 0;
    g_mmb_w = cfg_int("MAPMENU", "MMB_WIDTH", 1280);
    g_mmb_h = cfg_int("MAPMENU", "MMB_HEIGHT", 48);
    if (g_mmb_h < 1) g_mmb_h = 48;
    int n = cfg_count("MAPMENU");
    for (int i = 0; i < n && g_mmb_n < 16; i++) {
        const char *k = cfg_key_at("MAPMENU", i);
        const char *v = cfg_val_at("MAPMENU", i);
        if (!k || !v || strncmp(k, "MMB_", 4) != 0) continue;
        int f[8] = {0};
        if (sscanf(v, "%d,%d,%d,%d,%d,%d,%d", &f[0], &f[1], &f[2], &f[3],
                   &f[4], &f[5], &f[6]) != 7) continue;
        if (!f[0] || f[5] <= 0 || f[6] <= 0) continue;
        MapMenuBtn *b = &g_mmb_btns[g_mmb_n++];
        memset(b, 0, sizeof(*b));
        snprintf(b->action, sizeof(b->action), "%s", k + 4);
        b->x = f[1]; b->y = f[2]; b->sx = f[3]; b->sy = f[4];
        b->w = f[5]; b->h = f[6];
    }
}

/* Title screen = the "start" script's EV_MENU (START/LOAD/EXTRA/QUIT).
   The title screen has NO right side menu and NO bottom toolbar in the
   original (verified against Lutris captures); only the top [MAPMENU] bar. */
static int title_menu_state(const Event *ev, int have) {
    if (!have || !ev || ev->type != EV_MENU) return 0;
    const char *sc = vm_cur_script();
    return sc && strcasecmp(sc, "start") == 0;
}

/* the bar belongs to the title screen menu (script "start", EV_MENU) and
   appears while the pointer is in the top MMB_HEIGHT strip */
static int mapmenu_title_active(const Event *ev, int have) {
    if (!title_menu_state(ev, have)) return 0;
    if (g_sl_open || g_sys_open || g_log_open || g_text_hidden) return 0;
    return 1;
}

static int mapmenu_hit(float mx, float my) {
    for (int i = 0; i < g_mmb_n; i++) {
        MapMenuBtn *b = &g_mmb_btns[i];
        if (!mapmenu_is_title_action(b->action)) continue;
        if (mx >= (float)b->x && mx <= (float)(b->x + b->w) &&
            my >= (float)b->y && my <= (float)(b->y + b->h))
            return i;
    }
    return -1;
}

static void mapmenu_activate(const char *a) {
    if (strcasecmp(a, "SYSTEM") == 0) {
        system_menu_open(1);
    } else if (strcasecmp(a, "TITLE") == 0) {
        confirm_open(2);
    } else if (strcasecmp(a, "EXIT") == 0) {
        confirm_open(1);
    }
    if (getenv("SIM_TRACE")) lune_logf("[mapmenu] click %s\n", a);
}

static void draw_map_menu_bar(void) {
    if (g_sys_open || extra_ui_active() || !g_mmb_visible) return;
    UiTex *base = ui_tex_get(g_ren, "sys_mode_menu_base", 0);
    if (base && base->tex)
        ui_draw_scaled(base, (float)base->px, (float)base->pt,
                       (float)base->w, (float)base->h);
    UiTex *sheet = ui_tex_get(g_ren, "sys_mode_menu_button", 0);
    if (!sheet || !sheet->tex) return;
    int hit = mapmenu_hit(g_mouse_x, g_mouse_y);
    for (int i = 0; i < g_mmb_n; i++) {
        MapMenuBtn *b = &g_mmb_btns[i];
        if (!mapmenu_is_title_action(b->action)) continue;
        int st = (i == hit) ? ((g_mouse_down && g_mmb_press == i) ? 2 : 1) : 0;
        float sy = (float)b->sy + (float)(st * b->h);
        if (sy + (float)b->h > (float)sheet->h) sy = (float)b->sy;
        ui_draw_crop(sheet, (float)b->sx, sy, (float)b->w, (float)b->h,
                     (float)b->x, (float)b->y, (float)b->w, (float)b->h);
    }
}

static void parse_int_list(const char *s, int *out, int n, int def) {
    for (int i = 0; i < n; i++) out[i] = def;
    if (!s) return;
    const char *p = s;
    for (int i = 0; i < n && *p; i++) {
        out[i] = atoi(p);
        const char *c = strchr(p, ',');
        if (!c) break;
        p = c + 1;
    }
}

static void settings_recalc_auto(void) {
    int sp = g_set_autospeed;
    if (sp < 1) sp = 1;
    if (sp > 10) sp = 10;
    g_auto_delay = (Uint64)(2400 - sp * 200);
    if (getenv("SIM_AUTO_MS")) g_auto_delay = (Uint64)atoi(getenv("SIM_AUTO_MS"));
}

static int parse_res_pair(const char *s, int *w, int *h) {
    if (!s || !*s) return 0;
    int a = 0, b = 0;
    if (sscanf(s, "%d,%d", &a, &b) != 2) return 0;
    if (a <= 0 || b <= 0) return 0;
    *w = a; *h = b;
    return 1;
}

/* Read supported window resolutions from [GAMESYSTEM]:
   DEF_WINDOW_N_STAT00.. = 4:3 (normal) list, DEF_WINDOW_W_STAT00.. = 16:9
   (wide) list, with DEF_WINDOW_N_DEF_STAT / DEF_WINDOW_W_DEF_STAT as the
   fallback resolution when a list is absent.  Nothing is hardcoded. */
static void display_cfg_load(void) {
    g_nres_n = 0; g_wres_n = 0;
    int defw = cfg_int("GAMESYSTEM", "DEF_WINDOW_WIDTH", WIN_W);
    int defh = cfg_int("GAMESYSTEM", "DEF_WINDOW_HEIGHT", WIN_H);
    char key[48];
    for (int i = 0; i < MAX_WIN_RES; i++) {
        snprintf(key, sizeof(key), "DEF_WINDOW_N_STAT%02d", i);
        int w, h;
        if (parse_res_pair(cfg_get("GAMESYSTEM", key), &w, &h) && g_nres_n < MAX_WIN_RES)
            g_nres[g_nres_n++] = (WinRes){ w, h };
    }
    if (!g_nres_n) {
        int w, h;
        if (!parse_res_pair(cfg_get("GAMESYSTEM", "DEF_WINDOW_N_DEF_STAT"), &w, &h)) { w = defw; h = defh; }
        g_nres[g_nres_n++] = (WinRes){ w, h };
    }
    for (int i = 0; i < MAX_WIN_RES; i++) {
        snprintf(key, sizeof(key), "DEF_WINDOW_W_STAT%02d", i);
        int w, h;
        if (parse_res_pair(cfg_get("GAMESYSTEM", key), &w, &h) && g_wres_n < MAX_WIN_RES)
            g_wres[g_wres_n++] = (WinRes){ w, h };
    }
    if (!g_wres_n) {
        int w, h;
        if (!parse_res_pair(cfg_get("GAMESYSTEM", "DEF_WINDOW_W_DEF_STAT"), &w, &h)) { w = defw; h = defh; }
        g_wres[g_wres_n++] = (WinRes){ w, h };
    }
    if (getenv("SIM_TRACE")) {
        lune_logf("[display] N modes=%d", g_nres_n);
        for (int i = 0; i < g_nres_n; i++) lune_logf(" %dx%d", g_nres[i].w, g_nres[i].h);
        lune_logf(" | W modes=%d", g_wres_n);
        for (int i = 0; i < g_wres_n; i++) lune_logf(" %dx%d", g_wres[i].w, g_wres[i].h);
        lune_logf("\n");
    }
}

static void display_current_res(int *w, int *h) {
    if (g_set_screen_group == 0 && g_nres_n > 0) {
        int i = g_set_nsmode;
        if (i < 0) i = 0;
        if (i >= g_nres_n) i = g_nres_n - 1;
        *w = g_nres[i].w; *h = g_nres[i].h;
    } else if (g_wres_n > 0) {
        int i = g_set_wsmode;
        if (i < 0) i = 0;
        if (i >= g_wres_n) i = g_wres_n - 1;
        *w = g_wres[i].w; *h = g_wres[i].h;
    } else {
        *w = WIN_W; *h = WIN_H;
    }
}

/* Apply the current window/fullscreen + resolution setting to SDL.  Drawing
   keeps using the 1280x720 logical canvas; SDL letterboxes/scales it to the
   actual window size. */
static void display_apply(void) {
    if (!g_win || !g_ren) return;
    int w = WIN_W, h = WIN_H;
    display_current_res(&w, &h);
    SDL_SetRenderLogicalPresentation(g_ren, WIN_W, WIN_H, SDL_LOGICAL_PRESENTATION_LETTERBOX);
    if (g_set_screen_full) {
        SDL_SetWindowFullscreen(g_win, true);
    } else {
        SDL_SetWindowFullscreen(g_win, false);
        SDL_SetWindowSize(g_win, w, h);
        SDL_SetWindowPosition(g_win, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    }
    SDL_SyncWindow(g_win);
    if (getenv("SIM_TRACE")) {
        int ww = 0, wh = 0, ow = 0, oh = 0;
        SDL_GetWindowSize(g_win, &ww, &wh);
        SDL_GetCurrentRenderOutputSize(g_ren, &ow, &oh);
        lune_logf("[display] mode=%s group=%s idx=%d res=%dx%d fullscreen=%d window=%dx%d output=%dx%d\n",
                g_set_screen_full ? "fullscreen" : "window",
                g_set_screen_group == 0 ? "normal" : "wide",
                g_set_screen_group == 0 ? g_set_nsmode : g_set_wsmode,
                w, h, g_set_screen_full, ww, wh, ow, oh);
    }
}

static void settings_defaults(void) {
    display_cfg_load();
    /* WINDOW_MODE=<group>,<index>: 0 = 4:3 normal list, 1 = 16:9 wide list
       (same byte fields the exe loads into [5a6baf]/[5a6bb0]); when
       WINDOW_WIDE_MODE is 0 the wide group is not selected. */
    int wgrp = 0, widx = 0;
    if (cfg_int("GAMESYSTEM", "WINDOW_WIDE_MODE", 1)) {
        const char *wm = cfg_get("GAMESYSTEM", "WINDOW_MODE");
        if (wm) {
            int a = 0, b = 0;
            if (sscanf(wm, "%d,%d", &a, &b) >= 1) { wgrp = a ? 1 : 0; widx = b; }
            else if (sscanf(wm, "%d", &a) == 1) { wgrp = a ? 1 : 0; }
        } else {
            wgrp = 1;
        }
    }
    g_set_screen_group = wgrp;
    g_set_screen_full = 0;
    g_set_nsmode = 0; g_set_wsmode = 0;
    if (wgrp == 0) g_set_nsmode = widx; else g_set_wsmode = widx;
    g_set_textspeed = cfg_int("SYSTEM", "SYS_DEF_TEXTSPEED", 6);
    g_set_autospeed = cfg_int("SYSTEM", "SYS_DEF_AUTOSPEED", 6);
    g_set_skip = cfg_int("SYSTEM", "SYS_DEF_SKIP", 0);
    g_set_sskip = cfg_int("SYSTEM", "SYS_DEF_S_SKIP", 0);
    g_set_eskip = cfg_int("SYSTEM", "SYS_DEF_E_SKIP", 0);
    g_set_hskip = cfg_int("SYSTEM", "SYS_DEF_H_SKIP", 0);
    g_set_vskip = cfg_int("SYSTEM", "SYS_DEF_V_SKIP", 0);
    g_set_auto_voice_cut = cfg_int("SYSTEM", "SYS_DEF_AUTO_VOICE_CUT", 1);
    g_set_read_color = cfg_int("SYSTEM", "SYS_DEF_READ_TEXT_COLOR", 1);
    g_set_vulgar = cfg_int("SYSTEM", "SYS_DEF_VULGAR_WORD", 0);
    g_set_rclick = cfg_int("SYSTEM", "SYS_DEF_R_CLICK", 1);
    g_set_bwheel = cfg_int("SYSTEM", "SYS_DEF_BWHEEL", 1);
    g_set_graphic = cfg_int("SYSTEM", "SYS_DEF_GRAPHIC", 1);
    g_set_window_base_draw = cfg_int("SYSTEM", "SYS_DEF_WINDOW_BASE_DRAW", 1);
    g_set_finish_effect = cfg_int("SYSTEM", "SYS_DEF_FINISH_EFFECT", 1);
    g_set_voice_cut = cfg_int("SYSTEM", "SYS_DEF_VOICE_CUT", 1);
    parse_int_list(cfg_get("SYSTEM", "SYS_DEF_MES_CONFIRM"), g_set_mes_confirm, 8, 1);
    parse_int_list(cfg_get("SYSTEM", "SYS_DEF_SOUND_VOLUME"), g_set_sound_volume, 4, 80);
    parse_int_list(cfg_get("SYSTEM", "SYS_DEF_ECSTASY_NAVIGATION"), g_set_ecstasy, 2, 1);
    const char *vv = cfg_get("SYSTEM", "SYS_DEF_WINDOW_STAT");
    if (vv) g_set_window_stat = (int)strtoul(vv, NULL, 16);
    settings_recalc_auto();
}

/* user overrides persisted next to the save files: <save_dir>/system.cfg */
static void settings_save(void) {
    char path[720];
    snprintf(path, sizeof(path), "%slune_system.cfg", g_save_dir);
    FILE *f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "TEXTSPEED=%d\nAUTOSPEED=%d\nSKIP=%d\nH_SKIP=%d\nS_SKIP=%d\nV_SKIP=%d\nE_SKIP=%d\n",
            g_set_textspeed, g_set_autospeed, g_set_skip, g_set_hskip, g_set_sskip, g_set_vskip, g_set_eskip);
    fprintf(f, "AUTO_VOICE_CUT=%d\nREAD_TEXT_COLOR=%d\nVULGAR=%d\nR_CLICK=%d\nBWHEEL=%d\n",
            g_set_auto_voice_cut, g_set_read_color, g_set_vulgar, g_set_rclick, g_set_bwheel);
    fprintf(f, "GRAPHIC=%d\nWINDOW_STAT=%d\nWINDOW_BASE_DRAW=%d\nNS_MODE=%d\nWS_MODE=%d\n",
            g_set_graphic, g_set_window_stat, g_set_window_base_draw, g_set_nsmode, g_set_wsmode);
    fprintf(f, "WINDOW_RGB=%d,%d,%d\n", g_set_win_rgb[0], g_set_win_rgb[1], g_set_win_rgb[2]);
    fprintf(f, "SCREEN_FULL=%d\nSCREEN_GROUP=%d\n", g_set_screen_full, g_set_screen_group);
    fprintf(f, "MES_CONFIRM=%d,%d,%d,%d,%d,%d,%d,%d\n", g_set_mes_confirm[0], g_set_mes_confirm[1],
            g_set_mes_confirm[2], g_set_mes_confirm[3], g_set_mes_confirm[4], g_set_mes_confirm[5],
            g_set_mes_confirm[6], g_set_mes_confirm[7]);
    fprintf(f, "SOUND_VOLUME=%d,%d,%d,%d\n", g_set_sound_volume[0], g_set_sound_volume[1],
            g_set_sound_volume[2], g_set_sound_volume[3]);
    fprintf(f, "VP_VOLUME=%d,%d,%d\n", g_set_vp_vol[0], g_set_vp_vol[1], g_set_vp_vol[2]);
    fprintf(f, "VP_SOUND=%d,%d,%d\n", g_set_vp_snd[0], g_set_vp_snd[1], g_set_vp_snd[2]);
    fprintf(f, "CLOTHES=%d\nSTARTUP_DIALOG=%d\nVOICE_CUT=%d\n", g_set_clothes, g_set_startup_dialog, g_set_voice_cut);
    fprintf(f, "SND_BGM=%d\nSND_HSE=%d\nSND_HSE03=%d\nFINISH_EFFECT=%d\n", g_set_snd_bgm, g_set_snd_hse, g_set_snd_hse03, g_set_finish_effect);
    fprintf(f, "SND_ON=%d,%d,%d,%d\nHSE_ON=%d,%d,%d,%d\nHSE03_ON=%d,%d,%d,%d\n",
            g_set_snd_on[0], g_set_snd_on[1], g_set_snd_on[2], g_set_snd_on[3],
            g_set_hse_on[0], g_set_hse_on[1], g_set_hse_on[2], g_set_hse_on[3],
            g_set_hse03_on[0], g_set_hse03_on[1], g_set_hse03_on[2], g_set_hse03_on[3]);
    fprintf(f, "ESPOT=%d,%d,%d,%d\nECSTASY=%d,%d\nCHARA_VOLUME=%d,%d,%d,%d,%d,%d,%d,%d\nFONT=%d\n",
            g_set_espot[0], g_set_espot[1], g_set_espot[2], g_set_espot[3],
            g_set_ecstasy[0], g_set_ecstasy[1],
            g_set_chara_vol[0], g_set_chara_vol[1], g_set_chara_vol[2], g_set_chara_vol[3],
            g_set_chara_vol[4], g_set_chara_vol[5], g_set_chara_vol[6], g_set_chara_vol[7], g_set_font_idx);
    fclose(f);
    sysdata_sync_display();
}

static void settings_load(void) {
    settings_defaults();
    char path[720];
    snprintf(path, sizeof(path), "%slune_system.cfg", g_save_dir);
    FILE *f = fopen(path, "r");
    if (!f) { snprintf(path, sizeof(path), "%ssystem.cfg", g_save_dir); f = fopen(path, "r"); }
    if (!f) return;
    char line[256];
    while (fgets(line, sizeof(line), f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *v = eq + 1;
        size_t vl = strlen(v);
        while (vl > 0 && (v[vl-1] == '\n' || v[vl-1] == '\r')) v[--vl] = 0;
        if (!strcmp(line, "TEXTSPEED")) g_set_textspeed = atoi(v);
        else if (!strcmp(line, "AUTOSPEED")) g_set_autospeed = atoi(v);
        else if (!strcmp(line, "SKIP")) g_set_skip = atoi(v);
        else if (!strcmp(line, "H_SKIP")) g_set_hskip = atoi(v);
        else if (!strcmp(line, "S_SKIP")) g_set_sskip = atoi(v);
        else if (!strcmp(line, "V_SKIP")) g_set_vskip = atoi(v);
        else if (!strcmp(line, "E_SKIP")) g_set_eskip = atoi(v);
        else if (!strcmp(line, "AUTO_VOICE_CUT")) g_set_auto_voice_cut = atoi(v);
        else if (!strcmp(line, "READ_TEXT_COLOR")) g_set_read_color = atoi(v);
        else if (!strcmp(line, "VULGAR")) g_set_vulgar = atoi(v);
        else if (!strcmp(line, "R_CLICK")) g_set_rclick = atoi(v);
        else if (!strcmp(line, "BWHEEL")) g_set_bwheel = atoi(v);
        else if (!strcmp(line, "GRAPHIC")) g_set_graphic = atoi(v);
        else if (!strcmp(line, "WINDOW_STAT")) g_set_window_stat = atoi(v);
        else if (!strcmp(line, "WINDOW_BASE_DRAW")) g_set_window_base_draw = atoi(v);
        else if (!strcmp(line, "WINDOW_RGB")) parse_int_list(v, g_set_win_rgb, 3, 255);
        else if (!strcmp(line, "NS_MODE")) g_set_nsmode = atoi(v);
        else if (!strcmp(line, "WS_MODE")) g_set_wsmode = atoi(v);
        else if (!strcmp(line, "SCREEN_FULL")) g_set_screen_full = atoi(v) ? 1 : 0;
        else if (!strcmp(line, "SCREEN_GROUP")) g_set_screen_group = atoi(v) ? 1 : 0;
        else if (!strcmp(line, "MES_CONFIRM")) parse_int_list(v, g_set_mes_confirm, 8, 1);
        else if (!strcmp(line, "SOUND_VOLUME")) parse_int_list(v, g_set_sound_volume, 4, 80);
        else if (!strcmp(line, "VP_VOLUME")) parse_int_list(v, g_set_vp_vol, 3, 80);
        else if (!strcmp(line, "VP_SOUND")) parse_int_list(v, g_set_vp_snd, 3, 0);
        else if (!strcmp(line, "CLOTHES")) g_set_clothes = atoi(v) ? 1 : 0;
        else if (!strcmp(line, "STARTUP_DIALOG")) g_set_startup_dialog = atoi(v) ? 1 : 0;
        else if (!strcmp(line, "VOICE_CUT")) g_set_voice_cut = atoi(v) ? 1 : 0;
        else if (!strcmp(line, "SND_BGM")) g_set_snd_bgm = atoi(v) ? 1 : 0;
        else if (!strcmp(line, "SND_ON")) parse_int_list(v, g_set_snd_on, 4, 1);
        else if (!strcmp(line, "HSE_ON")) parse_int_list(v, g_set_hse_on, 4, 1);
        else if (!strcmp(line, "HSE03_ON")) parse_int_list(v, g_set_hse03_on, 4, 1);
        else if (!strcmp(line, "SND_HSE")) g_set_snd_hse = atoi(v) ? 1 : 0;
        else if (!strcmp(line, "SND_HSE03")) g_set_snd_hse03 = atoi(v) ? 1 : 0;
        else if (!strcmp(line, "FINISH_EFFECT")) g_set_finish_effect = atoi(v) ? 1 : 0;
        else if (!strcmp(line, "ESPOT")) parse_int_list(v, g_set_espot, 4, 0);
        else if (!strcmp(line, "ECSTASY")) parse_int_list(v, g_set_ecstasy, 2, 1);
        else if (!strcmp(line, "CHARA_VOLUME")) parse_int_list(v, g_set_chara_vol, 8, 70);
        else if (!strcmp(line, "FONT")) g_set_font_idx = atoi(v);
    }
    fclose(f);
    settings_recalc_auto();
}

/* push SYSTEM-menu settings that steer VM behaviour into the engine */
static void sync_user_cfg(void) {
    vm_set_user_cfg(g_set_espot[0], g_set_espot[1], g_set_espot[2], g_set_espot[3],
                    g_set_finish_effect, g_set_ecstasy[0], g_set_ecstasy[1]);
}

/* 全裸モード: standing sprites C01a..C07a use the clothes index in field 2
   of "fm_C0Xa_NN_..." (00 = fully nude, verified on all 7 heroines' Bgrd
   sets); swap it to 00 when the SYSTEM option is ON. */
static const char *chara_clothes_name(const char *nm, char *buf, size_t n) {
    if (!g_set_clothes || !nm) return nm;
    size_t l = strlen(nm);
    if (l > 10 && strncmp(nm, "fm_C0", 5) == 0 && nm[5] >= '1' && nm[5] <= '7' &&
        nm[6] == 'a' && nm[7] == '_' &&
        nm[8] >= '0' && nm[8] <= '9' && nm[9] >= '0' && nm[9] <= '9') {
        snprintf(buf, n, "fm_C0%c%c_00%s", nm[5], nm[6], nm + 10);
        return buf;
    }
    return nm;
}

/* ---- dialogue typewriter + voice wait (SYSTEM テキスト速度 / オート) ---- */
static void text_begin(Uint64 now) {
    g_txt_t0 = now;
    g_txt_force_full = 0;
    g_txt_done = 0;
}
static int text_interval_ms(void) {
    int sp = g_set_textspeed;
    if (sp < 1) sp = 1;
    if (sp > 10) sp = 10;
    return 102 - sp * 9; /* 1 = slow (93ms/char) .. 10 = fast (12ms/char) */
}
static int utf8_chars(const char *s) {
    int n = 0;
    if (!s) return 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++)
        if ((*p & 0xC0) != 0x80) n++;
    return n;
}
static int utf8_prefix(const char *s, int chars, char *out, size_t osz) {
    size_t k = 0;
    int c = 0;
    if (!s) { if (osz) out[0] = 0; return 0; }
    const unsigned char *p = (const unsigned char *)s;
    while (*p && c < chars) {
        int len = (*p < 0x80) ? 1 : ((*p & 0xE0) == 0xC0) ? 2 :
                  ((*p & 0xF0) == 0xE0) ? 3 : 4;
        for (int i = 0; i < len && p[i]; i++)
            if (k + 1 < osz) out[k++] = (char)p[i];
        p += len;
        c++;
    }
    if (osz) out[k] = 0;
    return (int)k;
}

static void load_system_cfg(void) {
    g_sys_max = cfg_int("SYSTEM", "SYSTEM_PAGE_MAX", 5);
    if (g_sys_max < 1) g_sys_max = 1;
    const char *env = getenv("SIM_SYS");
    if (env && *env) {
        g_sys_page = atoi(env);
        if (g_sys_page < 1) g_sys_page = 1;
        if (g_sys_page > g_sys_max) g_sys_page = g_sys_max;
        system_menu_open(g_sys_page);
    }
}

static void audio_apply_user_volumes(void) {
    audio_set_user_volume(0, g_set_snd_on[0] ? g_set_sound_volume[0] : 0);
    audio_set_user_volume(1, g_set_snd_on[1] ? g_set_sound_volume[1] : 0);
    audio_set_user_volume(2, g_set_snd_on[2] ? g_set_sound_volume[2] : 0);
    audio_set_user_volume(3, g_set_snd_on[3] ? g_set_sound_volume[3] : 0);
    int hse[8] = { g_set_hse_on[0], g_set_hse_on[1], g_set_hse_on[2], g_set_hse_on[3],
                   g_set_hse03_on[0], g_set_hse03_on[1], g_set_hse03_on[2], g_set_hse03_on[3] };
    audio_set_hse_on(hse);
    audio_set_vp_cfg(g_set_vp_snd, g_set_vp_vol);
    audio_set_chara_vol(g_set_chara_vol);
}

static int setting_slider_rows(const char *part) {
    if (!strcmp(part, "S_WINDOW_STAT")) return 4;
    if (!strcmp(part, "S_SOUND_VOLUME")) return 4;
    if (!strcmp(part, "S_VP_SOUND_DOWN_VOLUME")) return 3;
    return 1;
}

static int setting_slider_get_row(const char *part, int row) {
    if (!strcmp(part, "S_WINDOW_STAT")) {
        if (row == 0) return g_set_window_stat * 100 / 255;
        if (row >= 1 && row <= 3) return g_set_win_rgb[row - 1] * 100 / 255;
        return 0;
    }
    if (!strcmp(part, "S_SOUND_VOLUME"))
        return (row >= 0 && row < 4) ? g_set_sound_volume[row] : 0;
    if (!strcmp(part, "S_VP_SOUND_DOWN_VOLUME"))
        return (row >= 0 && row < 3) ? g_set_vp_vol[row] : 0;
    if (!strcmp(part, "S_TEST_SLIDE")) return 50;
    return 0;
}

static void audio_apply_user_volumes(void);

static void setting_slider_set_row(const char *part, int row, int val) {
    if (val < 0) val = 0;
    if (val > 100) val = 100;
    if (!strcmp(part, "S_WINDOW_STAT")) {
        if (row == 0) g_set_window_stat = val * 255 / 100;
        else if (row >= 1 && row <= 3) g_set_win_rgb[row - 1] = val * 255 / 100;
        settings_save();
        return;
    }
    if (!strcmp(part, "S_SOUND_VOLUME")) {
        if (row >= 0 && row < 4) g_set_sound_volume[row] = val;
        audio_apply_user_volumes();
    } else if (!strcmp(part, "S_VP_SOUND_DOWN_VOLUME")) {
        if (row >= 0 && row < 3) g_set_vp_vol[row] = val;
        audio_apply_user_volumes();
    }
    settings_save();
}

static int setting_group_active(const char *part) {
    if (!strcmp(part, "S_PAGE")) return g_sys_page - 1;
    if (!strcmp(part, "S_SCREEN")) return g_set_screen_full ? 1 : 0;
    if (!strcmp(part, "S_NS_MODE")) return g_set_nsmode;
    if (!strcmp(part, "S_WS_MODE")) return g_set_wsmode;
    if (!strcmp(part, "S_WINDOW_BASE_DRAW")) return g_set_window_base_draw ? 1 : 0;
    if (!strcmp(part, "S_GRAPHIC")) return g_set_graphic ? 1 : 0;
    if (!strcmp(part, "S_BWHEEL")) return g_set_bwheel ? 1 : 0;
    if (!strcmp(part, "S_RCLICK")) return g_set_rclick > 0 ? g_set_rclick - 1 : 0;
    if (!strcmp(part, "S_CLOTHES")) return g_set_clothes;
    if (!strcmp(part, "S_TEST_GRAPHIC")) return g_set_startup_dialog ? 1 : 0;
    if (!strcmp(part, "S_TEXTSPEED")) return g_set_textspeed - 1;
    if (!strcmp(part, "S_AUTOSPEED")) return g_set_autospeed - 1;
    if (!strcmp(part, "S_AUTO_VOICE_CUT")) return g_set_auto_voice_cut ? 0 : 1;
    if (!strcmp(part, "S_READ_TEXT_COLOR")) return g_set_read_color ? 1 : 0;
    if (!strcmp(part, "S_VULGAR_WORD")) return g_set_vulgar ? 1 : 0;
    if (!strcmp(part, "S_SKIP")) return g_set_skip ? 1 : 0;
    if (!strcmp(part, "S_SKIP_H_STOP")) return g_set_hskip ? 1 : 0;
    if (!strcmp(part, "S_SKIP_S_STOP")) return g_set_sskip ? 1 : 0;
    if (!strcmp(part, "S_SKIP_V_STOP")) return g_set_vskip ? 1 : 0;
    if (!strcmp(part, "S_SKIP_E_STOP")) return g_set_eskip ? 1 : 0;
    if (!strcmp(part, "S_SOUND")) return g_set_snd_on[0] ? 1 : 0;
    if (!strcmp(part, "S_SOUND_HSE")) return g_set_hse_on[0] ? 1 : 0;
    if (!strcmp(part, "S_SOUND_HSE03")) return g_set_hse03_on[0] ? 1 : 0;
    if (!strcmp(part, "S_VOICE_CUT")) return g_set_voice_cut ? 1 : 0;
    if (!strcmp(part, "S_FINISH_EFFECT")) return g_set_finish_effect ? 1 : 0;
    if (!strcmp(part, "S_ECSTACY_NAVI")) return g_set_ecstasy[0] ? 1 : 0;
    if (!strcmp(part, "S_ECSTASY_NAVI_COUNT")) return g_set_ecstasy[1] - 1;
    return -1;
}

static int setting_group_row_active(const char *part, int row) {
    if (!strcmp(part, "S_SOUND")) {
        return (row >= 0 && row < 4 && g_set_snd_on[row]) ? 1 : 0;
    }
    if (!strcmp(part, "S_SOUND_HSE")) {
        return (row >= 0 && row < 4 && g_set_hse_on[row]) ? 1 : 0;
    }
    if (!strcmp(part, "S_SOUND_HSE03")) {
        return (row >= 0 && row < 4 && g_set_hse03_on[row]) ? 1 : 0;
    }
    if (!strcmp(part, "S_MES_CONFIRM")) {
        if (row < 0 || row > 3) return 0;
        return g_set_mes_confirm[row] ? 1 : 0;
    }
    if (!strcmp(part, "S_VP_SOUND_DOWN")) {
        if (row < 0 || row > 2) return 0;
        return g_set_vp_snd[row];
    }
    if (!strcmp(part, "S_E_SPOT_I")) return g_set_espot[0];
    if (!strcmp(part, "S_E_SPOT_F")) return g_set_espot[1];
    if (!strcmp(part, "S_E_SPOT_P")) return g_set_espot[2];
    if (!strcmp(part, "S_E_SPOT_E")) return g_set_espot[3];
    return 0;
}
static void setting_bool_ptr(const char *part, int **ptr) {
    *ptr = NULL;
    if (!strcmp(part, "S_SKIP")) *ptr = &g_set_skip;
    else if (!strcmp(part, "S_SKIP_H_STOP")) *ptr = &g_set_hskip;
    else if (!strcmp(part, "S_SKIP_S_STOP")) *ptr = &g_set_sskip;
    else if (!strcmp(part, "S_SKIP_V_STOP")) *ptr = &g_set_vskip;
    else if (!strcmp(part, "S_SKIP_E_STOP")) *ptr = &g_set_eskip;
    else if (!strcmp(part, "S_AUTO_VOICE_CUT")) *ptr = &g_set_auto_voice_cut;
    else if (!strcmp(part, "S_READ_TEXT_COLOR")) *ptr = &g_set_read_color;
    else if (!strcmp(part, "S_VULGAR_WORD")) *ptr = &g_set_vulgar;
    else if (!strcmp(part, "S_RCLICK")) *ptr = &g_set_rclick;
    else if (!strcmp(part, "S_BWHEEL")) *ptr = &g_set_bwheel;
    else if (!strcmp(part, "S_GRAPHIC")) *ptr = &g_set_graphic;
    else if (!strcmp(part, "S_WINDOW_BASE_DRAW")) *ptr = &g_set_window_base_draw;
}

static void system_activate(const SysHit *h) {
    const char *p = h->part;
    int col = h->idx;
    int row = h->row;
    if (!strcmp(p, "S_PAGE")) {
        g_sys_page = h->idx + 1;
        if (g_sys_page < 1) g_sys_page = 1;
        if (g_sys_page > g_sys_max) g_sys_page = g_sys_max;
        return;
    }
    if (!strcmp(p, "S_GAME")) { g_sys_open = 0; return; }
    if (!strcmp(p, "S_TITLE")) { g_sys_open = 0; confirm_open(2); return; }
    if (!strcmp(p, "S_END")) { g_sys_open = 0; confirm_open(1); return; }
    if (!strcmp(p, "S_WINDOW_STAT_DEFAULT")) {
        g_set_window_stat = 0xE0;
        g_set_win_rgb[0] = g_set_win_rgb[1] = g_set_win_rgb[2] = 255;
        settings_save();
        push_toast("window opacity reset");
        return;
    }
    if (!strcmp(p, "S_FONT_SELECT")) {
        int old = g_set_font_idx;
        g_set_font_idx = (g_set_font_idx + 1) % 3;
        if (!reload_fonts()) { g_set_font_idx = old; (void)reload_fonts(); }
        g_set_font = g_set_font_idx & 1;
        settings_save();
        static const char *fn[3] = { "font: gothic", "font: serif", "font: large" };
        push_toast(fn[g_set_font_idx]);
        return;
    }
    if (!strcmp(p, "S_SOUND_CHECK")) {
        if (g_last_voice[0]) {
            audio_on_sound(SND_VOICE_PLAY, g_last_voice, 0);
        } else {
            /* built-in character voice sample (vic.pac C01a_name) */
            audio_on_sound(SND_GENERIC_PLAY, "C01a_name", 0);
            push_toast("voice test: C01a_name");
        }
        return;
    }
    if (!strcmp(p, "S_RCLICK")) {
        g_set_rclick = col + 1;
    } else if (!strcmp(p, "S_MES_CONFIRM")) {
        if (row >= 0 && row < 4) g_set_mes_confirm[row] = col ? 1 : 0;
    } else if (!strcmp(p, "S_VP_SOUND_DOWN")) {
        if (row >= 0 && row < 3) g_set_vp_snd[row] = col ? 1 : 0;
        audio_apply_user_volumes();
    } else if (!strcmp(p, "S_E_SPOT_I")) {
        g_set_espot[0] = col;
    } else if (!strcmp(p, "S_E_SPOT_F")) {
        g_set_espot[1] = col;
    } else if (!strcmp(p, "S_E_SPOT_P")) {
        g_set_espot[2] = col;
    } else if (!strcmp(p, "S_E_SPOT_E")) {
        g_set_espot[3] = col;
    } else if (!strcmp(p, "S_SCREEN")) {
        g_set_screen_full = col ? 1 : 0;
        display_apply();
    } else if (!strcmp(p, "S_NS_MODE")) {
        if (g_set_screen_full) { push_toast("fullscreen: exit to change resolution"); return; }
        g_set_screen_group = 0;
        g_set_nsmode = col;
        display_apply();
    } else if (!strcmp(p, "S_WS_MODE")) {
        if (g_set_screen_full) { push_toast("fullscreen: exit to change resolution"); return; }
        g_set_screen_group = 1;
        g_set_wsmode = col;
        display_apply();
    } else if (!strcmp(p, "S_TEXTSPEED")) {
        g_set_textspeed = col + 1;
    } else if (!strcmp(p, "S_AUTOSPEED")) {
        g_set_autospeed = col + 1;
        settings_recalc_auto();
    } else if (!strcmp(p, "S_ECSTASY_NAVI_COUNT")) {
        g_set_ecstasy[1] = col + 1;
    } else if (!strcmp(p, "S_CLOTHES")) {
        g_set_clothes = col ? 1 : 0;
    } else if (!strcmp(p, "S_TEST_GRAPHIC")) {
        g_set_startup_dialog = col ? 1 : 0;
    } else if (!strcmp(p, "S_BWHEEL")) {
        g_set_bwheel = col ? 1 : 0;
    } else if (!strcmp(p, "S_WINDOW_BASE_DRAW")) {
        g_set_window_base_draw = col ? 1 : 0;
    } else if (!strcmp(p, "S_GRAPHIC")) {
        g_set_graphic = col ? 1 : 0;
    } else if (!strcmp(p, "S_AUTO_VOICE_CUT")) {
        g_set_auto_voice_cut = col ? 0 : 1;
    } else if (!strcmp(p, "S_READ_TEXT_COLOR")) {
        g_set_read_color = col ? 1 : 0;
    } else if (!strcmp(p, "S_VULGAR_WORD")) {
        g_set_vulgar = col ? 1 : 0;
    } else if (!strcmp(p, "S_SKIP")) {
        g_set_skip = col ? 1 : 0;
    } else if (!strcmp(p, "S_SKIP_H_STOP")) {
        g_set_hskip = col ? 1 : 0;
    } else if (!strcmp(p, "S_SKIP_S_STOP")) {
        g_set_sskip = col ? 1 : 0;
    } else if (!strcmp(p, "S_SKIP_V_STOP")) {
        g_set_vskip = col ? 1 : 0;
    } else if (!strcmp(p, "S_SKIP_E_STOP")) {
        g_set_eskip = col ? 1 : 0;
    } else if (!strcmp(p, "S_SOUND")) {
        if (row >= 0 && row < 4) g_set_snd_on[row] = col ? 1 : 0;
        audio_apply_user_volumes();
    } else if (!strcmp(p, "S_SOUND_HSE")) {
        if (row >= 0 && row < 4) g_set_hse_on[row] = col ? 1 : 0;
        audio_apply_user_volumes();
    } else if (!strcmp(p, "S_SOUND_HSE03")) {
        if (row >= 0 && row < 4) g_set_hse03_on[row] = col ? 1 : 0;
        audio_apply_user_volumes();
    } else if (!strcmp(p, "S_VOICE_CUT")) {
        g_set_voice_cut = col ? 1 : 0;
    } else if (!strcmp(p, "S_FINISH_EFFECT")) {
        g_set_finish_effect = col ? 1 : 0;
    } else if (!strcmp(p, "S_ECSTACY_NAVI")) {
        g_set_ecstasy[0] = col ? 1 : 0;
    }
    settings_save();
    sync_user_cfg();
    if (getenv("SIM_TRACE")) lune_logf("[system] click %s row=%d col=%d idx=%d\n", p, row, col, h->idx);
    (void)setting_group_active;
}

static void system_click(float mx, float my) {
    for (int i = g_sys_hit_n - 1; i >= 0; i--) {
        SysHit *h = &g_sys_hits[i];
        if (mx >= h->x && mx <= h->x + h->w && my >= h->y && my <= h->y + h->h) {
            if (strncmp(h->part, "SLIDE:", 6) == 0) {
                int val = (int)((mx - h->x) * 100.0f / (float)(h->w > 0 ? h->w : 1));
                setting_slider_set_row(h->part + 6, h->row, val);
            } else if (strncmp(h->part, "PUSH:", 5) == 0) {
                int val = (int)((mx - h->x) * 100.0f / (float)(h->w > 0 ? h->w : 1));
                int idx = h->row;
                if (idx >= 0 && idx < 8) g_set_chara_vol[idx] = val;
                audio_apply_user_volumes();
                settings_save();
            } else {
                system_activate(h);
            }
            return;
        }
    }
}

static void draw_system_screen(void) {
    char nm[64];
    snprintf(nm, sizeof(nm), "sys_system_base_%02d", g_sys_page);
    UiTex *base = ui_tex_get(g_ren, nm, 0);
    if (base && base->tex)
        ui_draw_scaled(base, (float)base->px, (float)base->pt,
                       (float)base->w, (float)base->h);
    g_sys_hit_n = 0;

    UiTex *btn = ui_tex_get(g_ren, "sys_system_button_01", 0);
    if (!btn || !btn->tex) return;
    int n = cfg_count("SYSTEM");
    for (int i = 0; i < n; i++) {
        const char *key = cfg_key_at("SYSTEM", i);
        const char *val = cfg_val_at("SYSTEM", i);
        if (!key || !val || strncmp(key, "SYSTEM_PARTS_", 13) != 0) continue;
        const char *suf = key + 13;
        int pg = (suf[0] - '0') * 10 + (suf[1] - '0');
        if (pg != 99 && pg != g_sys_page) continue;
        char tmp[400];
        snprintf(tmp, sizeof(tmp), "%s", val);
        char f[24][64];
        int nf = csv_split(tmp, f, 24);
        if (nf < 8) continue;
        const char *kind = f[2];
        const char *part = f[1];
        int v[24];
        for (int j = 0; j < 24; j++) {
            int idx = 3 + j;
            v[j] = (idx < nf && f[idx][0] && strcmp(f[idx], "-") != 0) ? atoi(f[idx]) : 0;
        }
        int x = v[0], y = v[1], a = v[2], b = v[3], w = v[4], h = v[5];
        if (strcmp(kind, "SW_GROUP") == 0) {
            int cnt = v[6] > 0 ? v[6] : 1;
            int cols = v[7] > 0 ? v[7] : cnt;
            if (cols > cnt) cols = cnt;
            int rows = v[8] > 0 ? v[8] : (cnt + cols - 1) / cols;
            if (cols * rows < cnt) rows = (cnt + cols - 1) / cols;
            int dx = v[9], dy = v[10], sdx = v[11], sdy = v[12];
            int dx2 = v[13], dy2 = v[14], sdx2 = v[15], dsy2 = v[16];
            if (w <= 0 || h <= 0) continue;
            int active = setting_group_active(part);
            int is_grid = (rows > 1);
            for (int row = 0; row < rows; row++) {
                for (int col = 0; col < cols; col++) {
                    int k = row * cols + col;
                    if (k >= cnt) break;
                    int ddx = x + col * dx + row * dx2;
                    int ddy = y + col * dy + row * dy2;
                    int sx = a + col * sdx + row * sdx2;
                    int sy = b + col * sdy + row * dsy2;
                    if (ddx + w <= 0 || ddy + h <= 0 || ddx >= WIN_W || ddy >= WIN_H) continue;
                    int act = (is_grid || active < 0) ? setting_group_row_active(part, row) : active;
                    int sel = (act == col);
                    int hov = g_mouse_x >= (float)ddx && g_mouse_x <= (float)(ddx + w) &&
                              g_mouse_y >= (float)ddy && g_mouse_y <= (float)(ddy + h);
                    int st = (sel || hov) ? 1 : 0;
                    if (g_mouse_down && hov) st = 2;
                    int sy2 = sy + st * h;
                    if (sy + h > btn->h) sy2 = sy;
                    if (sy2 + h > btn->h) sy2 = sy;
                    if (sx >= 0 && sy >= 0 && sx + w <= btn->w && sy + h <= btn->h)
                        ui_draw_crop(btn, (float)sx, (float)sy2, (float)w, (float)h,
                                     (float)ddx, (float)ddy, (float)w, (float)h);
                    if (g_sys_hit_n < 128) {
                        SysHit *hh = &g_sys_hits[g_sys_hit_n++];
                        hh->x = ddx; hh->y = ddy; hh->w = w; hh->h = h;
                        hh->page = g_sys_page; hh->idx = col; hh->count = cnt; hh->row = row;
                        snprintf(hh->part, sizeof(hh->part), "%s", part);
                    }
                }
            }
        } else if (strcmp(kind, "SW_ONE") == 0) {
            if (w <= 0 || h <= 0) continue;
            if (x + w > 0 && y + h > 0 && x < WIN_W && y < WIN_H) {
                int hov = g_mouse_x >= (float)x && g_mouse_x <= (float)(x + w) &&
                          g_mouse_y >= (float)y && g_mouse_y <= (float)(y + h);
                int st = hov ? (g_mouse_down ? 2 : 1) : 0;
                int b2 = b + st * h;
                if (b + h > btn->h) b2 = b;
                if (a >= 0 && b >= 0 && a + w <= btn->w && b + h <= btn->h)
                    ui_draw_crop(btn, (float)a, (float)b2, (float)w, (float)h,
                                 (float)x, (float)y, (float)w, (float)h);
                if (g_sys_hit_n < 128) {
                    SysHit *hh = &g_sys_hits[g_sys_hit_n++];
                    hh->x = x; hh->y = y; hh->w = w; hh->h = h;
                    hh->page = g_sys_page; hh->idx = 0; hh->count = 1; hh->row = 0;
                    snprintf(hh->part, sizeof(hh->part), "%s", part);
                }
            }
        } else if (strcmp(kind, "SW_SLIDE") == 0) {
            int rows = v[6] > 0 ? v[6] : 1;
            int rowdy = v[10] > 0 ? v[10] : 0;
            int len = v[15] > 0 ? v[15] : 300;
            if (w <= 0 || h <= 0) continue;
            for (int row = 0; row < rows; row++) {
                int yy = y + row * rowdy;
                int val = setting_slider_get_row(part, row);
                if (val < 0) val = 0;
                if (val > 100) val = 100;
                int kx = x + (len - w) * val / 100;
                int hov = g_mouse_x >= (float)x && g_mouse_x <= (float)(x + len) &&
                          g_mouse_y >= (float)yy && g_mouse_y <= (float)(yy + h);
                int st = hov ? (g_mouse_down ? 2 : 1) : 0;
                int b2 = b + st * h;
                if (b + h > btn->h) b2 = b;
                if (a >= 0 && b >= 0 && a + w <= btn->w && b + h <= btn->h)
                    ui_draw_crop(btn, (float)a, (float)b2, (float)w, (float)h,
                                 (float)kx, (float)yy, (float)w, (float)h);
                if (g_sys_hit_n < 128) {
                    SysHit *hh = &g_sys_hits[g_sys_hit_n++];
                    hh->x = x; hh->y = yy; hh->w = len; hh->h = h;
                    hh->page = g_sys_page; hh->idx = 0; hh->count = rows; hh->row = row;
                    snprintf(hh->part, sizeof(hh->part), "SLIDE:%s", part);
                }
            }
        } else if (strcmp(kind, "SW_PUSH") == 0) {
            /* page 5: eight per-character voice volume sliders painted in
               sys_system_base_05; tracks span x=795..1131, rows y=113+68*k */
            if (strcmp(part, "S_CHARASET") != 0) continue;
            for (int row = 0; row < 8; row++) {
                int tx = 795, tw = 336, ty = 113 + row * 68;
                int val = g_set_chara_vol[row];
                if (val < 0) val = 0;
                if (val > 100) val = 100;
                int kx = tx + (tw - 12) * val / 100;
                int hov = g_mouse_x >= (float)tx && g_mouse_x <= (float)(tx + tw) &&
                          g_mouse_y >= (float)(ty - 14) && g_mouse_y <= (float)(ty + 14);
                int st = hov ? (g_mouse_down ? 2 : 1) : 0;
                int sy = 273 + st * 26;
                if (sy + 26 > btn->h) sy = 273;
                ui_draw_crop(btn, 0.0f, (float)sy, 12.0f, 26.0f,
                             (float)kx, (float)(ty - 12), 12.0f, 26.0f);
                if (g_sys_hit_n < 128) {
                    SysHit *hh = &g_sys_hits[g_sys_hit_n++];
                    hh->x = tx; hh->y = ty - 14; hh->w = tw; hh->h = 28;
                    hh->page = g_sys_page; hh->idx = 0; hh->count = 8; hh->row = row;
                    snprintf(hh->part, sizeof(hh->part), "PUSH:%s", part);
                }
            }
        }
    }
}

/* [MENU] TWB_* entries: enable,x,y,src_x,src_y,w,h (stored for callers/debug) */
typedef struct { int enable, x, y, sx, sy, w, h; } MenuBtn;
static MenuBtn g_menu_btns[32];
static int g_menu_n;

static void load_menu_cfg(void) {
    g_menu_n = 0;
    int n = cfg_count("MENU");
    for (int i = 0; i < n && g_menu_n < 32; i++) {
        const char *key = cfg_key_at("MENU", i);
        const char *val = cfg_val_at("MENU", i);
        if (!key || !val || strncmp(key, "TWB_", 4) != 0) continue;
        int f[7];
        if (sscanf(val, "%d,%d,%d,%d,%d,%d,%d", &f[0], &f[1], &f[2], &f[3], &f[4], &f[5], &f[6]) != 7)
            continue;
        MenuBtn *m = &g_menu_btns[g_menu_n++];
        m->enable = f[0]; m->x = f[1]; m->y = f[2];
        m->sx = f[3]; m->sy = f[4]; m->w = f[5]; m->h = f[6];
    }
}

/* ------------------------------------------------------------------ */
/* engine save slots: quick save/load (slot 999), config-driven buttons */
/* ------------------------------------------------------------------ */
#define SAVE_MAGIC 0x56534b4du /* "MKSV" */
#define SAVE_VERSION 5u
#define QUICK_SLOT 999

static char g_pac_dir[600];

static int bg_file_layers(const char *name, char layers[4][64]) {
    if (!name || strncmp(name, "fm_", 3) != 0) return 0;
    return ui_file_layers(name, layers);
}

static int bg_filter_tint(void) {
    return (vm_bg_mode() & 0x100) ? 2 : 0; /* sepia flashback variant */
}

static int bg_available(const char *name, int tint) {
    if (!name || !name[0]) return 0;
    if (tint == 0) {
        UiTex *ct = capture_lookup(name);
        if (ct && ct->tex) return 1;
    }
    char layers[4][64];
    int nl = bg_file_layers(name, layers);
    if (nl > 0) {
        for (int i = 0; i < nl; i++) {
            UiTex *t = ui_tex_get(g_ren, layers[i], tint);
            if (t && t->tex) return 1;
        }
        return 0;
    }
    UiTex *t = ui_tex_get(g_ren, name, tint);
    return t && t->tex;
}

static void draw_bg_named(int kind, const char *name, UiTex *tex, float alpha) {
    if (alpha <= 0.0f) return;
    if (alpha > 1.0f) alpha = 1.0f;
    Uint8 a = (Uint8)(alpha * 255.0f);
    if (kind == 1) {
        char layers[4][64];
        int nl = bg_file_layers(name, layers);
        if (nl > 0) {
            int tint = bg_filter_tint();
            for (int i = 0; i < nl; i++) {
                UiTex *lt = ui_tex_get(g_ren, layers[i], tint);
                if (!lt || !lt->tex) continue;
                float sx = lt->cw > 0 ? (float)WIN_W / (float)lt->cw : 1.0f;
                float sy = sx; /* canvas space is 1280 wide; tall CGs (1280x1380) stay 1:1 and clip */
                SDL_SetTextureAlphaMod(lt->tex, a);
                ui_draw_scaled(lt, (float)lt->px * sx, (float)lt->pt * sy,
                               (float)lt->w * sx, (float)lt->h * sy);
                SDL_SetTextureAlphaMod(lt->tex, 255);
            }
        } else {
            if (!tex || !tex->tex) tex = capture_lookup(name);
            if (tex && tex->tex) {
                SDL_SetTextureAlphaMod(tex->tex, a);
                if (tex->cw > 0 && tex->ch > 0) {
                    float sx = (float)WIN_W / (float)tex->cw;
                    ui_draw_scaled(tex, (float)tex->px * sx, (float)tex->pt * sx,
                                   (float)tex->w * sx, (float)tex->h * sx);
                } else {
                    ui_draw_scaled(tex, 0, 0, WIN_W, WIN_H);
                }
                SDL_SetTextureAlphaMod(tex->tex, 255);
            }
        }
    } else if (kind == 2) {
        SDL_SetRenderDrawColor(g_ren, 0, 0, 0, a);
        SDL_RenderFillRect(g_ren, &(SDL_FRect){0, 0, WIN_W, WIN_H});
    } else if (kind == 3) {
        SDL_SetRenderDrawColor(g_ren, 255, 255, 255, a);
        SDL_RenderFillRect(g_ren, &(SDL_FRect){0, 0, WIN_W, WIN_H});
    }
}

static void draw_bg_layer(int kind, UiTex *tex, float alpha) {
    draw_bg_named(kind, NULL, tex, alpha);
}

/* ---- G20/000c animated CG / background layer (tall CG scroll, pan/zoom) ----
   Canvas transform matches G20/000c exe handler 0x4292bb:
     left = 640 + x - canvas_w * sx / 2
     top  = y + canvas_h * (1 - sy) / 2
   so 100% scale maps to (x,y) directly for 1280-wide canvases; a tall
   1280x1380 CG at y=-660 shows its bottom 720 rows, y=0 its top 720 rows. */
static unsigned g_cgl_serial_seen;
static Uint64 g_cgl_t0;

static void draw_cgl_image(const char *name, float x, float y, float sx, float sy, int kind) {
    if (!name || !name[0]) return;
    if (sx <= 0.001f) sx = 0.001f;
    if (sy <= 0.001f) sy = 0.001f;
    char layers[4][64];
    int nl = (kind == 2) ? ui_chara_layers(name, layers) : ui_file_layers(name, layers);
    if (nl <= 0) nl = ui_file_layers(name, layers);
    if (nl <= 0) nl = ui_chara_layers(name, layers);
    float midx = (float)WIN_W / 2.0f;
    if (nl > 0) {
        UiTex *first = ui_tex_get(g_ren, layers[0], 0);
        if (!first || !first->tex) return;
        float cw = first->cw > 0 ? (float)first->cw : 1280.0f;
        float ch = first->ch > 0 ? (float)first->ch : 720.0f;
        float left = midx + x - cw * sx / 2.0f + shake_x(0);
        float top = y + ch * (1.0f - sy) / 2.0f + shake_y(0);
        for (int i = 0; i < nl; i++) {
            UiTex *lt = ui_tex_get(g_ren, layers[i], 0);
            if (!lt || !lt->tex) continue;
            SDL_SetTextureBlendMode(lt->tex, SDL_BLENDMODE_BLEND);
            ui_draw_scaled(lt, left + (float)lt->px * sx, top + (float)lt->pt * sy,
                           (float)lt->w * sx, (float)lt->h * sy);
        }
    } else {
        UiTex *t = ui_tex_get(g_ren, name, 0);
        if (!t || !t->tex) return;
        float cw = t->cw > 0 ? (float)t->cw : (float)t->w;
        float ch = t->ch > 0 ? (float)t->ch : (float)t->h;
        float left = midx + x - cw * sx / 2.0f + shake_x(0);
        float top = y + ch * (1.0f - sy) / 2.0f + shake_y(0);
        SDL_SetTextureBlendMode(t->tex, SDL_BLENDMODE_BLEND);
        ui_draw_scaled(t, left + (float)t->px * sx, top + (float)t->pt * sy,
                       (float)t->w * sx, (float)t->h * sy);
    }
}

static void draw_cg_anim_layer(Uint64 now) {
    char name[64];
    int x1 = 0, y1 = 0, x2 = 0, y2 = 0, s1 = 100, s2 = 100, s3 = 100, s4 = 100, dur = 0;
    int kind = 1;
    if (!vm_cg_anim_get(name, sizeof(name), &x1, &y1, &x2, &y2,
                        &s1, &s2, &s3, &s4, &dur, &kind)) {
        g_cgl_serial_seen = 0;
        return;
    }
    unsigned ser = vm_cg_anim_serial();
    if (ser != g_cgl_serial_seen) {
        g_cgl_serial_seen = ser;
        g_cgl_t0 = now;
    }
    float p = 1.0f;
    if (dur > 0) {
        p = (float)(now - g_cgl_t0) / (float)dur;
        if (p < 0.0f) p = 0.0f;
        if (p > 1.0f) p = 1.0f;
    }
    float x = (float)x1 + ((float)x2 - (float)x1) * p;
    float y = (float)y1 + ((float)y2 - (float)y1) * p;
    float sx = ((float)s1 + ((float)s3 - (float)s1) * p) / 100.0f;
    float sy = ((float)s2 + ((float)s4 - (float)s2) * p) / 100.0f;
    draw_cgl_image(name, x, y, sx, sy, kind);
}

static void init_save_dir(const char *pac) {
    snprintf(g_pac_dir, sizeof(g_pac_dir), "%s", pac ? pac : "");
    char *sl = strrchr(g_pac_dir, '/');
    if (sl) sl[1] = 0; else g_pac_dir[0] = 0;
    const char *e = getenv("SIM_SAVE_DIR");
    if (e && *e) {
        size_t n = strlen(e);
        snprintf(g_save_dir, sizeof(g_save_dir), "%s%s", e, (n && e[n - 1] == '/') ? "" : "/");
        return;
    }
    snprintf(g_save_dir, sizeof(g_save_dir), "%ssave/", g_pac_dir);
}

static void slot_paths(int slot, char *dat, size_t dn, char *bmp, size_t bn) {
    if (dat && dn) snprintf(dat, dn, "%ssavedata.%03d", g_save_dir, slot);
    if (bmp && bn) snprintf(bmp, bn, "%ssavedata%03d.bmp", g_save_dir, slot);
}
static void inherit_path(int slot, char *dat, size_t dn) {
    if (dat && dn) snprintf(dat, dn, "%sinheritdata.%03d", g_save_dir, slot);
}

/* ---- G40/0019 previous-game inheritdata loader -----------------------
   The official exe locates the previous title's save directory from
   HKLM\SOFTWARE\ルネ\冥刻学園受胎偏 value Dir, then opens
   <Dir>\save\inheritdata.%03d.  On Linux/Android we resolve the previous
   save folder without a Windows registry (SIM_PREV_SAVE_DIR, LOAD_REG_KEY
   sibling directory, sibling scan, or current save dir) and load the same
   official 42,631-byte slot files.  On selection the $glo/$map variable
   banks (the first 0x2f4 bytes prefix of the old save) are restored, which
   is what 90_01_opening checks via $glo[7]/$glo[8]. */
#define INH_LOAD_MAX 12
typedef struct { int slot; char path[900]; char summary[200]; } InhLoadEnt;
static InhLoadEnt g_inh_load[INH_LOAD_MAX];
static int g_inh_load_n;
static int g_inh_load_open;
static char g_prev_save_dir[900];
static int g_prev_save_done;

static int inherit_name_slot(const char *n) {
    if (!n || strncmp(n, "inheritdata.", 12) != 0) return -1;
    const char *p = n + 12;
    if (!(p[0] >= '0' && p[0] <= '9' && p[1] >= '0' && p[1] <= '9' &&
          p[2] >= '0' && p[2] <= '9' && p[3] == 0)) return -1;
    return (p[0] - '0') * 100 + (p[1] - '0') * 10 + (p[2] - '0');
}

static void inherit_dir_slash(const char *src, char *out, size_t osz) {
    snprintf(out, osz, "%s", src ? src : "");
    size_t l = strlen(out);
    if (l && out[l - 1] != '/' && l + 1 < osz) {
        out[l] = '/'; out[l + 1] = 0;
    }
}

static int inherit_dir_has_files(const char *dir) {
    if (!dir || !*dir) return 0;
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *de; int ok = 0;
    while ((de = readdir(d))) {
        if (inherit_name_slot(de->d_name) >= 0) { ok = 1; break; }
    }
    closedir(d);
    return ok;
}

static int inherit_try_prev(const char *parent, const char *name, char *out, size_t osz) {
    char path[1200], sub[1200];
    if (!name || !*name) return 0;
    snprintf(path, sizeof(path), "%s%ssave/", parent, name);
    if (inherit_dir_has_files(path)) { snprintf(out, osz, "%s", path); return 1; }
    snprintf(path, sizeof(path), "%s%s/", parent, name);
    if (inherit_dir_has_files(path)) { snprintf(out, osz, "%s", path); return 1; }
    (void)sub;
    return 0;
}

static const char *inherit_load_prev_dir(void) {
    if (g_prev_save_done) return g_prev_save_dir;
    g_prev_save_done = 1;
    g_prev_save_dir[0] = 0;
    const char *env = getenv("SIM_PREV_SAVE_DIR");
    if (env && *env) {
        char base[900], sub[900];
        inherit_dir_slash(env, base, sizeof(base));
        if (inherit_dir_has_files(base))
            snprintf(g_prev_save_dir, sizeof(g_prev_save_dir), "%s", base);
        else {
            snprintf(sub, sizeof(sub), "%ssave/", base);
            if (inherit_dir_has_files(sub))
                snprintf(g_prev_save_dir, sizeof(g_prev_save_dir), "%s", sub);
            else
                snprintf(g_prev_save_dir, sizeof(g_prev_save_dir), "%s", base);
        }
        return g_prev_save_dir;
    }
    /* parent of current game directory (g_pac_dir ends with '/' or is empty) */
    char game[900];
    snprintf(game, sizeof(game), "%s", g_pac_dir);
    size_t gl = strlen(game);
    while (gl > 1 && game[gl - 1] == '/') game[--gl] = 0;
    char parent[900];
    const char *sl = strrchr(game, '/');
    if (sl) {
        size_t n = (size_t)(sl - game + 1);
        if (n >= sizeof(parent)) n = sizeof(parent) - 1;
        memcpy(parent, game, n); parent[n] = 0;
    } else snprintf(parent, sizeof(parent), "./");
    /* LOAD_REG_KEY=SOFTWARE\ルネ\冥刻学園受胎偏 -> last path component */
    char regname[256] = "";
    const char *rk = cfg_get("INHERITLOAD", "LOAD_REG_KEY");
    if (rk && *rk) {
        const char *last = strrchr(rk, '\\');
        const char *sfx = strrchr(rk, '/');
        if (sfx && (!last || sfx > last)) last = sfx;
        const char *comp = last ? last + 1 : rk;
        vm_cp932_to_utf8((const unsigned char *)comp, (int)strlen(comp),
                         regname, sizeof(regname));
        if (inherit_try_prev(parent, regname, g_prev_save_dir, sizeof(g_prev_save_dir)))
            return g_prev_save_dir;
        /* registry key uses 偏 while game folders may use 編 / 学/學 variants */
        static const char *alt[] = {
            "冥刻学園受胎編", "冥刻学園受胎偏", "冥刻学园受胎偏",
            "冥刻学园受胎编", "冥刻學園受胎偏", "冥刻學園受胎編", NULL
        };
        for (int i = 0; alt[i]; i++)
            if (inherit_try_prev(parent, alt[i], g_prev_save_dir, sizeof(g_prev_save_dir)))
                return g_prev_save_dir;
    }
    /* generic sibling scan: any sibling game folder with save/inheritdata.* */
    DIR *pd = opendir(parent);
    if (pd) {
        struct dirent *de;
        while ((de = readdir(pd))) {
            if (de->d_name[0] == '.') continue;
            char cand[900];
            snprintf(cand, sizeof(cand), "%s%s", parent, de->d_name);
            if (!strcmp(cand, game)) continue;
            if (inherit_try_prev(parent, de->d_name, g_prev_save_dir, sizeof(g_prev_save_dir)))
                break;
        }
        closedir(pd);
    }
    if (!g_prev_save_dir[0] && inherit_dir_has_files(g_save_dir))
        snprintf(g_prev_save_dir, sizeof(g_prev_save_dir), "%s", g_save_dir);
    return g_prev_save_dir;
}

static void inherit_read_summary(const char *path, char *out, size_t osz) {
    if (!out || !osz) return;
    out[0] = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return;
    unsigned char b[0x190];
    memset(b, 0, sizeof(b));
    size_t n = fread(b, 1, sizeof(b), f);
    fclose(f);
    if (n > 0x10) {
        size_t l = 0;
        while (0x10 + l < n && l < 0x180 && b[0x10 + l]) l++;
        if (l > 0) vm_cp932_to_utf8(b + 0x10, (int)l, out, osz);
    }
    if (!out[0]) snprintf(out, osz, "(inherit data)");
}

static int inh_cmp(const void *a, const void *b) {
    return ((const InhLoadEnt *)a)->slot - ((const InhLoadEnt *)b)->slot;
}

static int inherit_load_prepare(void) {
    g_inh_load_n = 0;
    g_inh_load_open = 0;
    const char *dir = inherit_load_prev_dir();
    if (!dir || !*dir) return 0;
    DIR *d = opendir(dir);
    if (!d) return 0;
    struct dirent *de;
    while ((de = readdir(d))) {
        int slot = inherit_name_slot(de->d_name);
        if (slot < 0 || g_inh_load_n >= INH_LOAD_MAX) continue;
        InhLoadEnt *e = &g_inh_load[g_inh_load_n++];
        memset(e, 0, sizeof(*e));
        e->slot = slot;
        snprintf(e->path, sizeof(e->path), "%s%s", dir, de->d_name);
        inherit_read_summary(e->path, e->summary, sizeof(e->summary));
    }
    closedir(d);
    qsort(g_inh_load, (size_t)g_inh_load_n, sizeof(g_inh_load[0]), inh_cmp);
    if (getenv("SIM_TRACE")) {
        lune_logf("[inherit] prev save dir=%s files=%d\n",
                dir && *dir ? dir : "(none)", g_inh_load_n);
        for (int i = 0; i < g_inh_load_n; i++)
            lune_logf("[inherit]   slot=%03d %s\n", g_inh_load[i].slot, g_inh_load[i].path);
    }
    return g_inh_load_n;
}

/* Official G40/0019 inheritance restores only the prefix variables stored
   at 0x190 ($glo[256]) and 0x290 ($map[100]); scene/script state is not
   loaded from the previous title. */
static int inherit_load_apply_slot(int idx) {
    if (idx < 0 || idx >= g_inh_load_n) return 0;
    FILE *f = fopen(g_inh_load[idx].path, "rb");
    if (!f) return 0;
    unsigned char b[0x2f4];
    size_t n = fread(b, 1, sizeof(b), f);
    fclose(f);
    if (n < sizeof(b)) {
        if (getenv("SIM_TRACE"))
            lune_logf("[inherit] short/invalid inherit file %s (%zu bytes)\n",
                    g_inh_load[idx].path, n);
        return 0;
    }
    for (int i = 0; i < 256; i++) vm_var_set(2, i, b[0x190 + i]);
    for (int i = 0; i < 100; i++) vm_var_set(3, i, b[0x290 + i]);
    if (getenv("SIM_TRACE"))
        lune_logf("[inherit] loaded slot=%03d glo7=%d glo8=%d map0=%d file=%s\n",
                g_inh_load[idx].slot, vm_var_get(2, 7), vm_var_get(2, 8),
                vm_var_get(3, 0), g_inh_load[idx].path);
    return 1;
}

static void draw_inherit_load_ui(Event *ev, int sel) {
    (void)ev;
    if (sel < 0) sel = 0;
    if (sel >= g_inh_load_n) sel = g_inh_load_n > 0 ? g_inh_load_n - 1 : 0;
    SDL_SetRenderDrawBlendMode(g_ren, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(g_ren, 0, 0, 0, 190);
    SDL_FRect full = { 0, 0, (float)WIN_W, (float)WIN_H };
    SDL_RenderFillRect(g_ren, &full);
    draw_text("前作の引き継ぎデータを選択", 430, 95, (SDL_Color){255, 240, 200, 255});
    int gx = 90, gy = 150, cw = 220, ch = 230, gap = 12;
    for (int i = 0; i < g_inh_load_n; i++) {
        int cx = gx + (i % 5) * (cw + gap);
        int cy = gy + (i / 5) * (ch + gap);
        SDL_SetRenderDrawColor(g_ren, 28, 34, 48, 230);
        SDL_FRect r = { (float)cx, (float)cy, (float)cw, (float)ch };
        SDL_RenderFillRect(g_ren, &r);
        SDL_Color bd = (i == sel) ? (SDL_Color){255, 210, 90, 255} : (SDL_Color){130, 140, 160, 255};
        SDL_SetRenderDrawColor(g_ren, bd.r, bd.g, bd.b, 255);
        SDL_RenderRect(g_ren, &r);
        char no[32];
        snprintf(no, sizeof(no), "No.%03d", g_inh_load[i].slot);
        draw_text(no, (float)(cx + 12), (float)(cy + 12), bd);
        char cut[200];
        snprintf(cut, sizeof(cut), "%s", g_inh_load[i].summary);
        size_t l = strlen(cut);
        if (l > 56) { l = 56; while (l > 0 && ((unsigned char)cut[l] & 0xc0) == 0x80) l--; cut[l] = 0; }
        draw_text(cut, (float)(cx + 12), (float)(cy + 48), (SDL_Color){230, 230, 230, 255});
        draw_text("前作クリアデータ", (float)(cx + 12), (float)(cy + 198), (SDL_Color){160, 170, 190, 255});
    }
    draw_text("[クリック/ENTER] 読み込む  [ESC/右クリック] やめる", 370, 655,
              (SDL_Color){220, 224, 235, 255});
}

/* ---- official system save (savedata.000, 2,063,470 bytes) ----
   Raw dump of the engine's persistent flag/variable object: at file
   offsets 0x000/0x100/0x200/0x9d0 sit the full $sta[256] / $sys[256] /
   $hsc[2000] / $cgv[5000] banks (the last two are the CG / scene seen
   tables), followed by the 2000x1024 read-text bit matrix and the
   audio/system state blocks B..K.  The official exe reads slot 0 at
   startup and writes it on shutdown. */
#define SYSDATA_LEN 2063470u
static unsigned char *g_sysdata_raw;
static size_t g_sysdata_len = SYSDATA_LEN; /* keep longer official padding
    (e.g. 2,064,074-byte savedata.000 from the 2018 巨乳 build = this format
    + 604 zero bytes) intact when loading and writing it back. */

/* Display settings live in the engine state blob ($sys bank, savedata.000
   offsets 0x100..0x102; official renderer 0x41b240 / 0x4575a0):
     0x100 = fullscreen flag (0 window, 1 fullscreen)
     0x101 = resolution group (0 = 4:3 list, 1 = 16:9 list)
     0x102 = selected mode index inside the active list
   Keep them mirrored with our SYSTEM-menu variables and the savedata buffer
   so the official exe reads the same fullscreen/resolution we saved. */
static void sysdata_sync_display(void) {
    int grp = g_set_screen_group ? 1 : 0;
    int idx = grp ? g_set_wsmode : g_set_nsmode;
    int cnt = grp ? g_wres_n : g_nres_n;
    if (idx < 0) idx = 0;
    if (cnt > 0 && idx >= cnt) idx = cnt - 1;
    vm_var_set(5, 0, g_set_screen_full ? 1 : 0);
    vm_var_set(5, 1, grp);
    vm_var_set(5, 2, idx);
    if (g_sysdata_raw) {
        g_sysdata_raw[0x100] = (unsigned char)(g_set_screen_full ? 1 : 0);
        g_sysdata_raw[0x101] = (unsigned char)grp;
        g_sysdata_raw[0x102] = (unsigned char)idx;
    }
}

static void sysdata_apply_display(void) {
    if (!g_sysdata_raw) return;
    int full = g_sysdata_raw[0x100] ? 1 : 0;
    int grp = g_sysdata_raw[0x101] ? 1 : 0;
    int idx = g_sysdata_raw[0x102];
    int cnt = grp ? g_wres_n : g_nres_n;
    if (idx < 0) idx = 0;
    if (cnt > 0 && idx >= cnt) idx = cnt - 1;
    g_set_screen_full = full;
    g_set_screen_group = grp;
    if (grp) g_set_wsmode = idx;
    else g_set_nsmode = idx;
    sysdata_sync_display();
}

static long long path_mtime_ns(const char *path) {
    struct stat st;
    if (!path || stat(path, &st) != 0) return -1;
#ifdef __linux__
    return (long long)st.st_mtim.tv_sec * 1000000000LL + st.st_mtim.tv_nsec;
#else
    return (long long)st.st_mtime * 1000000000LL;
#endif
}

/* If the official exe (or a newer official save) wrote savedata.000 after our
   sidecar config, prefer the display state stored in the official save. */
static int sysdata_display_authoritative(void) {
    if (!g_sysdata_raw) return 0;
    char lp[720], sp[720];
    snprintf(lp, sizeof(lp), "%slune_system.cfg", g_save_dir);
    slot_paths(0, sp, sizeof(sp), NULL, 0);
    long long lm = path_mtime_ns(lp);
    long long sm = path_mtime_ns(sp);
    return lm < 0 || (sm >= 0 && sm > lm);
}

/* Player name state inside the system save (official layout):
     +0x1f70be  10 x 16-byte active names ($alpha..$epsilon)
     +0x1f715e  10 x 16-byte default names (PLAYER_NAME01..10)
     +0x1f71fe  10 x u32 flags (active != default) */
#define SYS_PNAME_OFF_ACTIVE  0x1f70beu
#define SYS_PNAME_OFF_DEFAULT 0x1f715eu
#define SYS_PNAME_OFF_FLAGS   0x1f71feu
#define SYS_PNAME_MAX 10

static void sysdata_apply_player_names(void) {
    if (!g_sysdata_raw || g_sysdata_len < SYS_PNAME_OFF_FLAGS + 40) return;
    for (int i = 0; i < SYS_PNAME_MAX; i++) {
        const unsigned char *b = g_sysdata_raw + SYS_PNAME_OFF_DEFAULT + (size_t)i * 16;
        if (b[0]) {
            int n = 0; while (n < 16 && b[n]) n++;
            char utf[64] = "";
            vm_cp932_to_utf8(b, n, utf, sizeof(utf));
            if (utf[0]) vm_player_default_name_set(i, utf);
        }
    }
    for (int i = 0; i < SYS_PNAME_MAX; i++) {
        const unsigned char *b = g_sysdata_raw + SYS_PNAME_OFF_ACTIVE + (size_t)i * 16;
        if (b[0]) {
            int n = 0; while (n < 16 && b[n]) n++;
            char utf[64] = "";
            vm_cp932_to_utf8(b, n, utf, sizeof(utf));
            if (utf[0]) vm_player_name_set(i, utf);
        } else {
            vm_player_name_set(i, vm_player_default_name(i));
        }
    }
}

static void sysdata_put_name16(unsigned char *dst, const char *utf8) {
    char cp[64];
    memset(dst, 0, 16);
    if (!utf8 || !*utf8) return;
    vm_utf8_to_cp932(utf8, cp, sizeof(cp));
    size_t n = strlen(cp);
    if (n > 15) n = 15;
    memcpy(dst, cp, n);
}

static void sysdata_sync_player_names(void) {
    if (!g_sysdata_raw || g_sysdata_len < SYS_PNAME_OFF_FLAGS + 40) return;
    for (int i = 0; i < SYS_PNAME_MAX; i++) {
        const char *def = vm_player_default_name(i);
        const char *act = vm_player_name(i);
        sysdata_put_name16(g_sysdata_raw + SYS_PNAME_OFF_DEFAULT + (size_t)i * 16, def);
        sysdata_put_name16(g_sysdata_raw + SYS_PNAME_OFF_ACTIVE + (size_t)i * 16, act);
        unsigned char *f = g_sysdata_raw + SYS_PNAME_OFF_FLAGS + (size_t)i * 4;
        unsigned int flag = strcmp(act, def) != 0 ? 1u : 0u;
        f[0] = (unsigned char)(flag & 0xff);
        f[1] = (unsigned char)((flag >> 8) & 0xff);
        f[2] = (unsigned char)((flag >> 16) & 0xff);
        f[3] = (unsigned char)((flag >> 24) & 0xff);
    }
}

static void sysdata_load(void) {
    char path[720];
    slot_paths(0, path, sizeof(path), NULL, 0);
    FILE *f = fopen(path, "rb");
    if (f) {
        long fsz = -1;
        if (fseek(f, 0, SEEK_END) == 0) fsz = ftell(f);
        fseek(f, 0, SEEK_SET);
        size_t rlen = (fsz >= (long)SYSDATA_LEN && fsz <= (long)(SYSDATA_LEN + 4096))
                          ? (size_t)fsz : SYSDATA_LEN;
        unsigned char *b = (unsigned char *)malloc(rlen);
        if (b && fread(b, 1, rlen, f) == rlen) {
            g_sysdata_raw = b;
            g_sysdata_len = rlen;
        } else free(b);
        fclose(f);
    }
    if (g_sysdata_raw) {
        for (int i = 0; i < 256; i++) vm_var_set(4, i, g_sysdata_raw[i]);
        for (int i = 0; i < 256; i++) vm_var_set(5, i, g_sysdata_raw[0x100 + i]);
        vm_seen_load_system(g_sysdata_raw + 0x200, g_sysdata_raw + 0x9d0);
        vm_readtext_load_system(g_sysdata_raw + 0x1d58);
        sysdata_apply_player_names();
        if (getenv("SIM_TRACE"))
            lune_logf("[sysdata] loaded savedata.000 ($sta/$sys/$hsc/$cgv banks)\n");
    } else {
        for (int i = 0; i < 256; i++) vm_var_set(4, i, g_sysdata_def_sta[i]);
        for (int i = 0; i < 256; i++) vm_var_set(5, i, g_sysdata_def_sys[i]);
    }
}

static void sysdata_save(void) {
    char path[720];
    slot_paths(0, path, sizeof(path), NULL, 0);
    if (!g_sysdata_raw) {
        g_sysdata_raw = (unsigned char *)calloc(1, g_sysdata_len);
        if (!g_sysdata_raw) return;
        size_t nd = sizeof(g_sysdata_defs) / sizeof(g_sysdata_defs[0]);
        for (size_t i = 0; i < nd; i++)
            g_sysdata_raw[g_sysdata_defs[i].off] = g_sysdata_defs[i].val;
    }
    sysdata_sync_display();
    sysdata_sync_player_names();
    unsigned char *buf = g_sysdata_raw;
    for (int i = 0; i < 256; i++) buf[i] = (unsigned char)vm_var_get(4, i);
    for (int i = 0; i < 256; i++) buf[0x100 + i] = (unsigned char)vm_var_get(5, i);
    vm_seen_store_system(buf + 0x200, buf + 0x9d0);
    vm_readtext_store_system(buf + 0x1d58);
    FILE *f = fopen(path, "wb");
    if (!f) return;
    int ok = fwrite(buf, 1, g_sysdata_len, f) == g_sysdata_len;
    if (fflush(f) != 0) ok = 0;
#ifdef __SWITCH__
    if (fsync(fileno(f)) != 0) ok = 0;
#endif
    if (fclose(f) != 0) ok = 0;
    if (getenv("SIM_TRACE"))
        lune_logf("[sysdata] saved savedata.000 ok=%d\n", ok);
}

static int wr_u32f(FILE *f, uint32_t v) {
    unsigned char b[4] = { (unsigned char)v, (unsigned char)(v >> 8),
                           (unsigned char)(v >> 16), (unsigned char)(v >> 24) };
    return fwrite(b, 1, 4, f) == 4;
}
static int rd_u32f(FILE *f, uint32_t *v) {
    unsigned char b[4];
    if (fread(b, 1, 4, f) != 4) return 0;
    *v = (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
    return 1;
}
static int wr_strf(FILE *f, const char *s) {
    uint32_t n = s ? (uint32_t)strlen(s) : 0;
    if (n > 60000u) n = 60000u;
    if (!wr_u32f(f, n)) return 0;
    return n == 0 || fwrite(s, 1, n, f) == n;
}
static int rd_strf(FILE *f, char *out, size_t cap) {
    uint32_t n;
    if (!rd_u32f(f, &n) || n >= cap) return 0;
    if (n && fread(out, 1, n, f) != n) return 0;
    out[n] = 0;
    return 1;
}

/* do not clobber a save from another implementation without keeping a copy */
static void backup_foreign_save(const char *dat) {
    FILE *f = fopen(dat, "rb");
    if (!f) return;
    uint32_t m = 0;
    int ok = fread(&m, 4, 1, f) == 1;
    fseek(f, 0, SEEK_END);
    long total = ftell(f);
    fclose(f);
    if (ok && m == SAVE_MAGIC) return;
    if (total == (long)OFF_SAVE_LEN) return;
    char bak[720];
    snprintf(bak, sizeof(bak), "%s.orig", dat);
    FILE *chk = fopen(bak, "rb");
    if (chk) { fclose(chk); return; }
    FILE *in = fopen(dat, "rb");
    FILE *out = in ? fopen(bak, "wb") : NULL;
    if (in && out) {
        char buf[65536];
        size_t n;
        while ((n = fread(buf, 1, sizeof(buf), in)) > 0) fwrite(buf, 1, n, out);
    }
    if (in) fclose(in);
    if (out) {
        fflush(out);
#ifdef __SWITCH__
        fsync(fileno(out));
#endif
        fclose(out);
    }
}

static void utf8_trunc(char *s, size_t maxbytes) {
    size_t n = strlen(s);
    if (n <= maxbytes) return;
    size_t k = maxbytes;
    while (k > 0 && ((unsigned char)s[k] & 0xC0) == 0x80) k--;
    s[k] = 0;
}

static void save_thumbnail(int slot) {
    char bmp[720];
    slot_paths(slot, NULL, 0, bmp, sizeof(bmp));
    int tw = 128, th = 72;
    save_thumb_dims(&tw, &th);
    /* The pre-save game frame was already rendered by the GPU into a
       thumbnail-sized target texture when the SAVE UI opened; only this small
       tile is read back for the BMP file. */
    SDL_Surface *src = g_sl_thumbsrc ? read_texture_surface(g_sl_thumbsrc) : NULL;
    if (!src) {
        /* fallback (no GPU snapshot): read the current frame and scale */
        src = SDL_RenderReadPixels(g_ren, NULL);
        if (!src) return;
        SDL_Surface *dst = SDL_CreateSurface(tw, th, SDL_PIXELFORMAT_RGB24);
        if (dst) {
            SDL_SetSurfaceBlendMode(dst, SDL_BLENDMODE_NONE);
            SDL_BlitSurfaceScaled(src, NULL, dst, NULL, SDL_SCALEMODE_LINEAR);
            SDL_SaveBMP(dst, bmp);
            SDL_DestroySurface(dst);
        }
        SDL_DestroySurface(src);
        return;
    }
    SDL_Surface *dst = SDL_CreateSurface(tw, th, SDL_PIXELFORMAT_RGB24);
    if (dst) {
        SDL_SetSurfaceBlendMode(dst, SDL_BLENDMODE_NONE);
        SDL_BlitSurfaceScaled(src, NULL, dst, NULL, SDL_SCALEMODE_LINEAR);
        SDL_SaveBMP(dst, bmp);
        SDL_DestroySurface(dst);
    }
    SDL_DestroySurface(src);
}

static void off_systime_now(unsigned char *p) {
    time_t t = time(NULL);
    struct tm lt;
    localtime_r(&t, &lt);
    int vals[8] = { lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_wday, lt.tm_mday,
                    lt.tm_hour, lt.tm_min, lt.tm_sec, 0 };
    for (int i = 0; i < 8; i++) {
        p[i * 2] = (unsigned char)(vals[i] & 0xff);
        p[i * 2 + 1] = (unsigned char)((vals[i] >> 8) & 0xff);
    }
}

static uint64_t off_time_unix(const unsigned char *p) {
    int y = p[0] | (p[1] << 8), mo = p[2] | (p[3] << 8);
    int d = p[6] | (p[7] << 8);
    int h = p[8] | (p[9] << 8), mi = p[10] | (p[11] << 8);
    int s = p[12] | (p[13] << 8);
    struct tm tmv;
    memset(&tmv, 0, sizeof(tmv));
    tmv.tm_year = y - 1900; tmv.tm_mon = mo - 1; tmv.tm_mday = d ? d : 1;
    tmv.tm_hour = h; tmv.tm_min = mi; tmv.tm_sec = s; tmv.tm_isdst = -1;
    time_t t = mktime(&tmv);
    return t > 0 ? (uint64_t)t : 0;
}

static void save_summary_text(Event *ev, char *summary, size_t sz) {
    if (ev && ev->type == EV_TEXT) {
        if (ev->speaker[0]) snprintf(summary, sz, "%s: %s", ev->speaker, ev->text);
        else snprintf(summary, sz, "%s", ev->text);
    } else if (ev && ev->type == EV_CHOICE) {
        snprintf(summary, sz, "%s", ev->nopts > 0 ? ev->opt_text[0] : "");
    } else if (ev && ev->type == EV_WAIT) {
        snprintf(summary, sz, "%s", vm_cur_script());
    } else if (ev && ev->type == EV_MENU) {
        snprintf(summary, sz, "TITLE");
    } else {
        snprintf(summary, sz, "%s", vm_cur_script());
    }
    utf8_trunc(summary, 84);
}

/* Write an official 42,631-byte archive from current VM state to `dat`. */
static int write_official_path(const char *dat, const char *summary, int backup) {
    mkdir(g_save_dir, 0777);
    if (backup) backup_foreign_save(dat);
    FILE *f = fopen(dat, "wb");
    if (!f) return 0;
    unsigned char *buf = malloc(OFF_SAVE_LEN);
    int ok = 0;
    if (buf) {
        memcpy(buf, g_off_tmpl, OFF_SAVE_LEN);
        off_systime_now(buf);
        memset(buf + 0x10, 0, 0x180);
        vm_utf8_to_cp932(summary ? summary : "", (char *)buf + 0x10, 0x180);
        char bgm[64] = "";
        snprintf(bgm, sizeof(bgm), "%s", audio_bgm_name());
        vm_official_fill(buf, OFF_SAVE_LEN, bgm);
        ok = fwrite(buf, 1, OFF_SAVE_LEN, f) == OFF_SAVE_LEN;
        free(buf);
    }
    if (fflush(f) != 0) ok = 0;
#ifdef __SWITCH__
    // libnx fclose() 只 flush fsdev 缓冲；fsync() 确保 SD 卡真正落盘。
    if (fsync(fileno(f)) != 0) ok = 0;
#endif
    if (fclose(f) != 0) ok = 0;
    if (getenv("SIM_TRACE"))
        lune_logf("[save] file=%s ok=%d official=%u bg=%s bgm=%s sum=%s\n",
                dat, ok, OFF_SAVE_LEN, vm_bg_name(), audio_bgm_name(),
                summary ? summary : "");
    return ok;
}

static int write_official_slot_file(int slot, const char *summary, int backup) {
    char dat[720];
    slot_paths(slot, dat, sizeof(dat), NULL, 0);
    return write_official_path(dat, summary, backup);
}

static int on_internal_load(int slot) {
    char dat[720];
    slot_paths(slot, dat, sizeof(dat), NULL, 0);
    FILE *f = fopen(dat, "rb");
    if (!f) return 0;
    unsigned char *buf = malloc(OFF_SAVE_LEN);
    int ok = 0;
    if (buf && fread(buf, 1, OFF_SAVE_LEN, f) == OFF_SAVE_LEN)
        ok = vm_internal_restore(buf, OFF_SAVE_LEN);
    free(buf);
    fclose(f);
    if (getenv("SIM_TRACE"))
        lune_logf("[snapshot] internal restore slot=%03d ok=%d\n", slot, ok);
    return ok;
}

/* Engine-internal snapshots: 997 / 996 / 995 correspond to the exe writer
   0x4527f0 called before entering sub-scenes (e.g. miniscenario2/3).
   They use the same 42,631-byte format as regular saves but no thumbnail
   and no LOAD-list entry.  Returns 1 on success. */
static int save_internal_snapshot(int slot, Event *ev) {
    if (slot != 997 && slot != 996 && slot != 995) return 0;
    char summary[240] = "";
    save_summary_text(ev, summary, sizeof(summary));
    int ok = write_official_slot_file(slot, summary, 0);
    if (getenv("SIM_TRACE"))
        lune_logf("[snapshot] internal save slot=%03d ok=%d script=%s ip=%d\n",
                slot, ok, vm_cur_script(), 0);
    return ok;
}

static int save_slot(int slot, Event *ev, int have, int sel) {
    char summary[240] = "";
    save_summary_text(ev, summary, sizeof(summary));
    int ok = write_official_slot_file(slot, summary, 1);
    if (!ok) { push_toast("Q.save failed"); return 0; }
    save_thumbnail(slot);
    if (getenv("SIM_TRACE"))
        lune_logf("[save] have=%d ev=%d\n", have, ev ? (int)ev->type : -1);
    push_toast("Q.save ok");
    return 1;
}

static int peek_inherit_slot(int slot, char *summary, size_t sn) {
    char dat[720];
    inherit_path(slot, dat, sizeof(dat));
    FILE *f = fopen(dat, "rb");
    if (!f) return 0;
    unsigned char hdr[16], rb[0x180];
    if (fread(hdr, 1, 16, f) != 16) { fclose(f); return 0; }
    memset(rb, 0, sizeof(rb));
    size_t rn = fread(rb, 1, sizeof(rb), f);
    fclose(f);
    if (summary && sn) {
        vm_cp932_to_utf8(rb, (int)rn, summary, sn);
        if (!summary[0]) snprintf(summary, sn, "(inheritedata)");
    }
    return 1;
}

static int commit_inherit_slot(int slot, const char *summary_hint) {
    char dat[720];
    inherit_path(slot, dat, sizeof(dat));
    char summary[240] = "";
    snprintf(summary, sizeof(summary), "%s", (summary_hint && summary_hint[0]) ? summary_hint : "inherit data");
    int ok = write_official_path(dat, summary, 0);
    if (getenv("SIM_TRACE"))
        lune_logf("[snapshot] inherit save slot=%03d ok=%d file=%s\n", slot, ok, dat);
    return ok;
}

/* returns 0 = none, 1 = recognized save, 2 = foreign/old save */
static int peek_slot(int slot, char *summary, size_t sn, uint64_t *ts) {
    char dat[720];
    slot_paths(slot, dat, sizeof(dat), NULL, 0);
    FILE *f = fopen(dat, "rb");
    if (!f) return 0;
    uint32_t magic = 0, ver = 0;
    uint64_t t0 = 0;
    int ok = fread(&magic, 4, 1, f) == 1 && fread(&ver, 4, 1, f) == 1;
    if (ok && magic == SAVE_MAGIC && ver == SAVE_VERSION) {
        ok = fread(&t0, 8, 1, f) == 1 && rd_strf(f, summary, sn);
        fclose(f);
        if (!ok) return 2;
        if (ts) *ts = t0;
        return 1;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    if (sz == (long)OFF_SAVE_LEN) {
        unsigned char hdr[16], rb[0x180];
        fseek(f, 0, SEEK_SET);
        if (fread(hdr, 1, 16, f) != 16) { fclose(f); return 2; }
        memset(rb, 0, sizeof(rb));
        size_t rn = fread(rb, 1, sizeof(rb), f);
        if (summary && sn) {
            vm_cp932_to_utf8(rb, (int)rn, summary, sn);
            if (!summary[0]) snprintf(summary, sn, "(official save)");
        }
        if (ts) *ts = off_time_unix(hdr);
        fclose(f);
        return 1;
    }
    fclose(f);
    return 2;
}

/* at least one usable save slot exists?  Used to hide the title LOAD item
   while the save directory is empty (official title only lists LOAD once a
   savedata.### has been written). */
static int save_any_exists(void) {
    static Uint64 t_chk;
    static int cached;
    Uint64 now = SDL_GetTicks();
    if (t_chk && now - t_chk < 400) return cached;
    t_chk = now;
    int found = 0;
    for (int id = 1; id <= 110 && !found; id++) {
        char dat[720];
        slot_paths(id, dat, sizeof(dat), NULL, 0);
        FILE *f = fopen(dat, "rb");
        if (f) {
            fseek(f, 0, SEEK_END);
            if (ftell(f) > 0) found = 1;
            fclose(f);
        }
    }
    if (!found) {
        char dat[720];
        slot_paths(QUICK_SLOT, dat, sizeof(dat), NULL, 0);
        FILE *f = fopen(dat, "rb");
        if (f) {
            fseek(f, 0, SEEK_END);
            if (ftell(f) > 0) found = 1;
            fclose(f);
        }
    }
    cached = found;
    return found;
}

static int load_slot(int slot, Event *ev, int *have, int *sel,
                     int *auto_mode, int *skip_mode, Uint64 *ev_time, Uint64 now) {
    char dat[720], bmp[720];
    slot_paths(slot, dat, sizeof(dat), bmp, sizeof(bmp));
    FILE *f = fopen(dat, "rb");
    if (!f) { push_toast("Q.load: no save"); return 0; }
    uint32_t magic = 0;
    int ok = fread(&magic, 4, 1, f) == 1;
    char bgm[128] = "";
    uint64_t pos = 0;
    if (ok && magic == SAVE_MAGIC) {
        uint32_t ver = 0;
        uint64_t ts = 0;
        char summary[240] = "";
        ok = fread(&ver, 4, 1, f) == 1 && ver == SAVE_VERSION &&
             fread(&ts, 8, 1, f) == 1 && rd_strf(f, summary, sizeof(summary));
        if (ok) ok = vm_deserialize(f, ev, have, sel);
        if (ok) ok = rd_strf(f, bgm, sizeof(bgm)) && fread(&pos, 8, 1, f) == 1;
        if (ok) (void)vm_anim_deserialize(f);
        if (ok) {
            int mloaded = 0;
            vm_menu_deserialize(f, &mloaded);
            if (!mloaded && *have && ev->type == EV_MENU)
                vm_menu_restore_fallback();
            int eloaded = 0;
            vm_ext_deserialize(f, &eloaded);
            int cloaded = 0;
            vm_cg_deserialize(f, &cloaded);
        }
    } else {
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        if (sz == (long)OFF_SAVE_LEN) {
            unsigned char *ob = malloc(OFF_SAVE_LEN);
            if (ob) {
                fseek(f, 0, SEEK_SET);
                size_t rn = fread(ob, 1, OFF_SAVE_LEN, f);
                if (rn == OFF_SAVE_LEN) {
                    ok = vm_official_restore(ob, OFF_SAVE_LEN, bgm, sizeof(bgm));
                    if (ok) { memset(ev, 0, sizeof(*ev)); *have = 0; *sel = 0; }
                } else ok = 0;
                free(ob);
            } else ok = 0;
        } else ok = 0;
    }
    fclose(f);
    if (!ok) { push_toast("Q.load failed"); return 0; }
    audio_restore_bgm(bgm, pos);
    if (load_trans_wanted()) {
        /* opt-in block-wipe transition from pre-load screen to loaded scene */
        SDL_Texture *olds = NULL;
        if (g_old_snap_fresh && g_old_snap) { olds = g_old_snap; g_old_snap = NULL; }
        else if (g_old_snap) { SDL_DestroyTexture(g_old_snap); g_old_snap = NULL; }
        g_old_snap_fresh = 0;
        if (!olds) olds = capture_frame_texture_now();
        if (olds) load_transition_begin(olds);
    } else if (g_old_snap) {
        SDL_DestroyTexture(g_old_snap); g_old_snap = NULL; g_old_snap_fresh = 0;
    }
    g_shown_bg[0] = 0;
    g_bgtex = NULL;
    g_bg_kind = 0; g_prev_kind = 0; g_prev_tex = NULL; g_prev_bg[0] = 0; g_trans_type = 0;
    g_fx_shown[0] = 0;
    if (*have && ev->type == EV_WAIT) g_wait_until = now + (Uint64)ev->wait_ms;
    if (*sel < 0 || *sel >= 12) *sel = 0;
    *skip_mode = 0;
    *auto_mode = getenv("SIM_AUTO") ? 1 : 0;
    *ev_time = now;
    if (getenv("SIM_TRACE"))
        lune_logf("[save] load slot=%d file=%s bg=%s bgm=%s have=%d ev=%d\n",
                slot, dat, vm_bg_name(), bgm, *have, ev ? (int)ev->type : -1);
    push_toast("Q.load ok");
    return 1;
}

static int in_rect(float mx, float my, int x, int y, int w, int h);

/* ------------------------------------------------------------------ */
/* save / load slot screen (config driven by [SAVE] / [LOAD])          */
/* ------------------------------------------------------------------ */
/* Real game numbering (verified in Lutris captures):
   page 1..10 hold saves 001..010, 011..020, ... 091..100;
   the "オートセーブ" tab lists the 10 rolling auto-save slots 101..110. */
#define AUTO_SLOT_BASE 101
#define SLOT_SUM_LINES 2
#define SLOT_SUM_LINELEN 192
static char g_sl_lines[10][SLOT_SUM_LINES][SLOT_SUM_LINELEN];
static int g_sl_nlines[10];
static int g_sl_newest_id;   /* slot id with the newest timestamp (0 = none) */

static void cfg_ints_sec(const char *sec, const char *suffix, int *out, int max, int def) {
    for (int i = 0; i < max; i++) out[i] = def;
    char key[64];
    snprintf(key, sizeof(key), "%s_%s", sec, suffix);
    const char *v = cfg_get(sec, key);
    if (!v) return;
    const char *p = v;
    for (int i = 0; i < max && *p; i++) {
        out[i] = atoi(p);
        const char *c = strchr(p, ',');
        if (!c) break;
        p = c + 1;
    }
}

static const char *slot_pre(void) { return g_sl_open == 2 ? "SAVE" : "LOAD"; }

static void slot_id_list(int ids[10]) {
    for (int i = 0; i < 10; i++) {
        if (g_sl_auto) ids[i] = AUTO_SLOT_BASE + i;
        else ids[i] = g_sl_page * 10 + i + 1;
    }
}

/* wrap a save summary into at most 2 lines (real slot text area, ~324px) */
static void slot_wrap_summary(int i, const char *text, float maxw) {
    g_sl_nlines[i] = 0;
    if (!text || !*text || !g_font_slot) return;
    char line[SLOT_SUM_LINELEN];
    line[0] = 0;
    int ll = 0;
    const char *p = text;
    while (*p) {
        int n = utf8_len((unsigned char)*p);
        if (*p == '\n') {
            if (g_sl_nlines[i] < SLOT_SUM_LINES)
                snprintf(g_sl_lines[i][g_sl_nlines[i]++], SLOT_SUM_LINELEN, "%s", line);
            if (g_sl_nlines[i] >= SLOT_SUM_LINES) return;
            line[0] = 0; ll = 0; p++;
            continue;
        }
        char ch[8];
        memcpy(ch, p, (size_t)n);
        ch[n] = 0;
        char test[SLOT_SUM_LINELEN + 8];
        snprintf(test, sizeof(test), "%s%s", line, ch);
        int tw = 0, th = 0;
        TTF_GetStringSize(g_font_slot, test, 0, &tw, &th);
        if (tw > (int)maxw && ll > 0) {
            if (g_sl_nlines[i] >= SLOT_SUM_LINES) return;
            snprintf(g_sl_lines[i][g_sl_nlines[i]++], SLOT_SUM_LINELEN, "%s", line);
            if (g_sl_nlines[i] >= SLOT_SUM_LINES) return;
            snprintf(line, sizeof(line), "%s", ch);
            ll = (int)strlen(line);
        } else {
            snprintf(line, sizeof(line), "%s", test);
            ll = (int)strlen(line);
        }
        p += n;
    }
    if (line[0] && g_sl_nlines[i] < SLOT_SUM_LINES)
        snprintf(g_sl_lines[i][g_sl_nlines[i]++], SLOT_SUM_LINELEN, "%s", line);
}

static void slot_ui_free(void) {
    for (int i = 0; i < 10; i++) {
        if (g_sl_tex[i]) { SDL_DestroyTexture(g_sl_tex[i]); g_sl_tex[i] = NULL; }
    }
    if (g_sl_thumbsrc) { SDL_DestroyTexture(g_sl_thumbsrc); g_sl_thumbsrc = NULL; }
}

static void slots_reload(void) {
    for (int i = 0; i < 10; i++) {
        if (g_sl_tex[i]) { SDL_DestroyTexture(g_sl_tex[i]); g_sl_tex[i] = NULL; }
        g_sl_exists[i] = 0;
        g_sl_sum[i][0] = 0;
        g_sl_ts[i] = 0;
        g_sl_nlines[i] = 0;
    }
    int ids[10];
    slot_id_list(ids);
    for (int i = 0; i < 10; i++) {
        if (ids[i] < 0) continue;
        int st = peek_slot(ids[i], g_sl_sum[i], sizeof(g_sl_sum[i]), &g_sl_ts[i]);
        g_sl_exists[i] = st;
        if (st == 1) {
            char bmp[720];
            slot_paths(ids[i], NULL, 0, bmp, sizeof(bmp));
            SDL_Surface *surf = SDL_LoadBMP(bmp);
            if (surf) {
                g_sl_tex[i] = SDL_CreateTextureFromSurface(g_ren, surf);
                SDL_DestroySurface(surf);
            }
            int tp[8]; cfg_ints_sec(slot_pre(), "B_TEXT_POS", tp, 8, 0);
            int bs[16]; cfg_ints_sec(slot_pre(), "BASE_POS", bs, 16, 0);
            float maxw = (float)((bs[4] > 0 ? bs[4] : 544) - tp[0] - 20);
            slot_wrap_summary(i, g_sl_sum[i], maxw);
        } else if (st == 2) {
            snprintf(g_sl_sum[i], sizeof(g_sl_sum[i]), "(unsupported save)");
        }
    }
    /* NEW! badge: newest save in the current group (manual slots 001-100
       or auto-save slots 101-110), matching the real LOAD screen */
    g_sl_newest_id = 0;
    uint64_t best = 0;
    int base = g_sl_auto ? AUTO_SLOT_BASE : 1;
    int count = g_sl_auto ? 10 : 100;
    for (int id = base; id < base + count; id++) {
        char tmp[240];
        uint64_t ts = 0;
        if (peek_slot(id, tmp, sizeof(tmp), &ts) == 1 && ts > best) {
            best = ts;
            g_sl_newest_id = id;
        }
    }
}

static void slot_ui_close(void) {
    if (!g_sl_open || g_sl_closing) return;
    g_sl_closing = 1;
    g_sl_anim_from = g_sl_alpha;
    g_sl_anim_to = 0.0f;
    g_sl_anim_dur = 500;
    g_sl_anim_t0 = SDL_GetTicks();
}

static void slot_ui_finish_close(void) {
    g_sl_open = 0;
    g_sl_closing = 0;
    g_sl_alpha = 0.0f;
    g_sl_need_thumb = 0;
    if (g_old_snap) { SDL_DestroyTexture(g_old_snap); g_old_snap = NULL; }
    g_old_snap_fresh = 0;
    g_sl_del_armed = 0;
    g_sl_del_dialog = 0;
    g_sl_del_id = 0;
    slot_ui_free();
}

static void slot_ui_open(int mode) {
    g_sl_open = mode;
    g_sl_page = 0;
    g_sl_auto = 0;
    g_sl_cursor = 0;
    g_sl_alpha = 0.0f;
    g_sl_closing = 0;
    g_sl_del_armed = 0;
    g_sl_del_dialog = 0;
    g_sl_del_id = 0;
    g_sl_anim_from = 0.0f;
    g_sl_anim_to = 1.0f;
    g_sl_anim_dur = 350;
    g_sl_anim_t0 = SDL_GetTicks();
    side_menu_close_immediate();
    if (mode == 2) {
        /* grab the game frame on the next draw, before the slot UI is
           painted (and with the side menu already closed) */
        g_sl_need_thumb = 1;
    } else if (mode == 1 && load_trans_wanted()) {
        /* clean pre-load screenshot for the optional block transition */
        if (g_old_snap) { SDL_DestroyTexture(g_old_snap); g_old_snap = NULL; }
        g_old_snap_fresh = 0;
        g_want_old_snap = 1;
    }
    slots_reload();
}

static void slot_ui_update(Uint64 now) {
    if (!g_sl_open) return;
    float p = g_sl_anim_dur ? (float)(now - g_sl_anim_t0) / (float)g_sl_anim_dur : 1.0f;
    if (p < 0) p = 0;
    if (p > 1) p = 1;
    g_sl_alpha = g_sl_anim_from + (g_sl_anim_to - g_sl_anim_from) * p;
    if (g_sl_closing && p >= 1.0f) slot_ui_finish_close();
}

static void slot_ui_delete(int idx, int quiet) {
    int ids[10];
    slot_id_list(ids);
    if (idx < 0 || idx >= 10 || ids[idx] < 0) return;
    if (g_sl_exists[idx] == 0) { if (!quiet) push_toast("no save to delete"); return; }
    char dat[720], bmp[720];
    slot_paths(ids[idx], dat, sizeof(dat), bmp, sizeof(bmp));
    remove(dat);
    remove(bmp);
    slots_reload();
    if (!quiet) push_toast("deleted save");
}

static void slot_delete_by_id(int id) {
    if (id <= 0) return;
    char dat[720], bmp[720];
    slot_paths(id, dat, sizeof(dat), bmp, sizeof(bmp));
    remove(dat);
    remove(bmp);
}

/* open the real-game confirmation dialog for the slot under the cursor */
static void slot_delete_ask(int idx) {
    int ids[10];
    slot_id_list(ids);
    if (idx < 0 || idx >= 10 || ids[idx] < 0) return;
    if (g_sl_exists[idx] == 0) { push_toast("no save to delete"); return; }
    g_sl_del_id = ids[idx];
    g_sl_del_dialog = 1;
}

static void slot_delete_confirm_yes(void) {
    if (!g_sl_del_dialog) return;
    slot_delete_by_id(g_sl_del_id);
    g_sl_del_dialog = 0;
    g_sl_del_id = 0;
    slots_reload();
    push_toast("deleted save");
}

static void slot_ui_draw_content(Uint8 ga) {
    const char *pre = slot_pre();
    char nm[64];
    snprintf(nm, sizeof(nm), "sys_%s_base", g_sl_open == 2 ? "save" : "load");
    UiTex *base = ui_tex_get(g_ren, nm, 0);
    if (base && base->tex)
        ui_draw_scaled(base, (float)base->px, (float)base->pt, (float)base->w, (float)base->h);
    snprintf(nm, sizeof(nm), "sys_%s_button", g_sl_open == 2 ? "save" : "load");
    UiTex *sheet = ui_tex_get(g_ren, nm, 0);
    if (!sheet || !sheet->tex) return;

    /* page buttons + auto + delete + return from [SAVE]/[LOAD] config */
    int pg[16], au[8], dl[8], rt[8], bs[16], tp[8], thp[8], ths[8];
    cfg_ints_sec(pre, "PAGE_POS", pg, 16, 0);
    cfg_ints_sec(pre, "AUTO_POS", au, 8, 0);
    cfg_ints_sec(pre, "DEL_POS", dl, 8, 0);
    cfg_ints_sec(pre, "RETURN_POS", rt, 8, 0);
    cfg_ints_sec(pre, "BASE_POS", bs, 16, 0);
    cfg_ints_sec(pre, "B_TEXT_POS", tp, 8, 0);
    cfg_ints_sec(pre, "B_THUM_POS", thp, 8, 0);
    int nw[8];
    cfg_ints_sec(pre, "B_NEW_POS", nw, 8, 0);
    int tw = 128, th = 72;
    const char *tsz = cfg_get(pre, "SAVE_THUM_SIZE");
    if (tsz) sscanf(tsz, "%d,%d", &tw, &th);

    int page_max = cfg_int("SAVE", pre[0] == 'S' ? "SAVE_PAGE_MAX" : "SAVE_PAGE_MAX", 10);
    /* LOAD uses LOAD_PAGE_MAX */
    if (g_sl_open == 1) page_max = cfg_int(pre, "LOAD_PAGE_MAX", page_max);
    if (page_max < 1) page_max = 10;
    if (page_max > 10) page_max = 10;
    int cnt = pg[6] > 0 ? pg[6] : page_max;
    if (cnt > 10) cnt = 10;
    for (int k = 0; k < cnt; k++) {
        int active = (!g_sl_auto && g_sl_page == k);
        int dx = pg[0] + k * (pg[9] > 0 ? pg[9] : pg[4]);
        int hov = !g_sl_del_dialog && in_rect(g_mouse_x, g_mouse_y, dx, pg[1], pg[4], pg[5]);
        int st = hov ? (g_mouse_down ? 2 : 1) : (active ? 1 : 0);
        float sx = (float)(pg[2] + k * (pg[11] > 0 ? pg[11] : pg[4]));
        float sy = (float)(pg[3] + st * pg[5]);
        ui_draw_crop(sheet, sx, sy, (float)pg[4], (float)pg[5],
                     (float)dx, (float)pg[1], (float)pg[4], (float)pg[5]);
    }
    if (au[4] > 0) {
        int hov;
        hov = !g_sl_del_dialog && in_rect(g_mouse_x, g_mouse_y, au[0], au[1], au[4], au[5]);
        ui_draw_crop(sheet, (float)au[2],
                     (float)(au[3] + (hov ? (g_mouse_down ? 2 : 1) : (g_sl_auto ? 1 : 0)) * au[5]),
                     (float)au[4], (float)au[5], (float)au[0], (float)au[1],
                     (float)au[4], (float)au[5]);
        hov = !g_sl_del_dialog && in_rect(g_mouse_x, g_mouse_y, dl[0], dl[1], dl[4], dl[5]);
        ui_draw_crop(sheet, (float)dl[2],
                     (float)(dl[3] + (hov ? (g_mouse_down ? 2 : 1)
                                          : (g_sl_del_armed ? 1 : 0)) * dl[5]),
                     (float)dl[4], (float)dl[5], (float)dl[0], (float)dl[1],
                     (float)dl[4], (float)dl[5]);
        hov = !g_sl_del_dialog && in_rect(g_mouse_x, g_mouse_y, rt[0], rt[1], rt[4], rt[5]);
        ui_draw_crop(sheet, (float)rt[2],
                     (float)(rt[3] + (hov ? (g_mouse_down ? 2 : 1) : 0) * rt[5]),
                     (float)rt[4], (float)rt[5], (float)rt[0], (float)rt[1],
                     (float)rt[4], (float)rt[5]);
    }

    int cols = bs[8] > 0 ? bs[8] : 2, rows = bs[7] > 0 ? bs[7] : 5;
    int rowstep = bs[10] > 0 ? bs[10] : bs[5];
    int colstep = bs[13] > 0 ? bs[13] : bs[4];
    for (int i = 0; i < cols * rows && i < 10; i++) {
        int col = i % cols, row = i / cols;
        int dx = bs[0] + col * colstep;
        int dy = bs[1] + row * rowstep;
        int sel = (i == g_sl_cursor);
        (void)sel;
        int hov = !g_sl_del_dialog && in_rect(g_mouse_x, g_mouse_y, dx, dy, bs[4], bs[5]);
        /* the original only highlights the slot under the mouse (plus
           pressed state); there is no persistent keyboard cursor highlight */
        int st = hov ? (g_mouse_down ? 2 : 1) : 0;
        ui_draw_crop(sheet, (float)bs[2], (float)(bs[3] + st * bs[5]),
                     (float)bs[4], (float)bs[5], (float)dx, (float)dy,
                     (float)bs[4], (float)bs[5]);
        if (g_sl_tex[i]) {
            SDL_SetTextureBlendMode(g_sl_tex[i], SDL_BLENDMODE_BLEND);
            SDL_SetTextureAlphaMod(g_sl_tex[i], ga);
            SDL_FRect dst = { (float)(dx + thp[0]), (float)(dy + thp[1]), (float)tw, (float)th };
            SDL_RenderTexture(g_ren, g_sl_tex[i], NULL, &dst);
            SDL_SetTextureAlphaMod(g_sl_tex[i], 255);
        }
        int ids[10];
        slot_id_list(ids);
        /* Real slot text layout (measured from Lutris capture):
             dx+200, dy+10 : "No.xxx"         (16px serif)
             dx+211, dy+27 : date / placeholder (20px serif)
             dx+211, dy+48 : summary, <=2 lines, 20px step (20px serif)
           Text stays white in normal, hovered and pressed states. */
        SDL_Color colw = { 255, 255, 255, ga };
        int tx = dx + tp[0], ty = dy + tp[1];
        if (nw[4] > 0 && g_sl_newest_id && ids[i] == g_sl_newest_id &&
            g_sl_exists[i] == 1) {
            ui_draw_crop(sheet, (float)nw[2], (float)nw[3], (float)nw[4], (float)nw[5],
                         (float)(dx + nw[0]), (float)(dy + nw[1]),
                         (float)nw[4], (float)nw[5]);
        }
        char lab[32];
        snprintf(lab, sizeof(lab), "No.%03d", ids[i]);
        draw_text_font(g_font_slot_no, lab, (float)tx, (float)ty, colw);
        char db[64];
        if (g_sl_exists[i] == 1 && g_sl_ts[i]) {
            time_t tt = (time_t)g_sl_ts[i];
            struct tm *tmv = localtime(&tt);
            db[0] = 0;
            if (tmv) strftime(db, sizeof(db), "%Y/%m/%d %H:%M", tmv);
        } else {
            snprintf(db, sizeof(db), "----/--/-- --:--");
        }
        draw_text_font(g_font_slot, db, (float)(tx + 11), (float)(dy + 27), colw);
        if (g_sl_exists[i] == 1) {
            /* keep wrapped summary inside the slot frame (clip, like the
               original list widget) */
            SDL_Rect clip = { dx + 2, dy + 2, bs[4] - 4, bs[5] - 4 };
            SDL_SetRenderClipRect(g_ren, &clip);
            for (int k = 0; k < g_sl_nlines[i]; k++)
                draw_text_font(g_font_slot, g_sl_lines[i][k],
                               (float)(tx + 11), (float)(dy + 48 + k * 20), colw);
            SDL_SetRenderClipRect(g_ren, NULL);
        } else if (g_sl_exists[i] == 2) {
            draw_text_font(g_font_slot, g_sl_sum[i], (float)(tx + 11), (float)(dy + 48), colw);
        }
    }
    (void)ths;
    if (g_sl_del_dialog) slot_delete_dialog_draw(ga);
}

/* ---- delete confirmation dialog (layout measured from real capture) ----
   Outer frame 453..826 x 270..429; message ink centered at ~(641,316);
   YES box 521..624, NO box 655..758, both y 368..393. */
static void dialog_draw_box(int bx, int by, const char *label, Uint8 ga) {
    const int bw = 104, bh = 26;
    int hov = in_rect(g_mouse_x, g_mouse_y, (float)bx, (float)by, (float)bw, (float)bh);
    int press = hov && g_mouse_down;
    /* the box interior is a darker translucent slab over the gradient */
    int fa = press ? 48 : (hov ? 84 : 128);
    fill_rect((float)(bx + 1), (float)(by + 1), (float)(bw - 2), (float)(bh - 2),
              0, 0, 0, (Uint8)fa);
    Uint8 bc = hov ? 255 : 216;
    fill_rect((float)bx, (float)by, (float)bw, 1.0f, bc, bc, bc, ga);
    fill_rect((float)bx, (float)(by + bh - 1), (float)bw, 1.0f, bc, bc, bc, ga);
    fill_rect((float)bx, (float)by, 1.0f, (float)bh, bc, bc, bc, ga);
    fill_rect((float)(bx + bw - 1), (float)by, 1.0f, (float)bh, bc, bc, bc, ga);

    /* serif capitals, extra ~5.5px letter spacing, centered in the box */
    SDL_Color col = { 255, 255, 255, ga };
    const float spacing = label[0] == 'Y' ? 6.5f : 4.5f;
    float tw = 0.0f;
    int n = (int)strlen(label);
    for (int i = 0; i < n; i++) {
        char ch[2] = { label[i], 0 };
        int cw = 0, chh = 0;
        TTF_GetStringSize(g_font_dialog_btn, ch, 0, &cw, &chh);
        tw += (float)cw + (i + 1 < n ? spacing : 0.0f);
    }
    float x = (float)bx + ((float)bw - tw) * 0.5f;
    float y = (float)by - 7.0f;
    for (int i = 0; i < n; i++) {
        char ch[2] = { label[i], 0 };
        int cw = 0, chh = 0;
        draw_text_cached(g_font_dialog_btn, ch, x, y, col);
        TTF_GetStringSize(g_font_dialog_btn, ch, 0, &cw, &chh);
        x += (float)cw + spacing;
    }
}

static void slot_delete_dialog_draw(Uint8 ga) {
    enum { DX = 453, DY = 270, DW = 374, DH = 160 };
    /* translucent dark panel, vertical gradient from black to ~#565656 */
    SDL_BlendMode prev_bm = SDL_BLENDMODE_BLEND;
    SDL_GetRenderDrawBlendMode(g_ren, &prev_bm);
    SDL_SetRenderDrawBlendMode(g_ren, SDL_BLENDMODE_BLEND);
    float a = 200.0f / 255.0f * ((float)ga / 255.0f);
    for (int y = DY + 1; y < DY + DH - 1; y++) {
        float level = 0.617f * (float)(y - 283);
        if (level < 0.0f) level = 0.0f;
        if (level > 255.0f) level = 255.0f;
        Uint8 c = (Uint8)(level + 0.5f);
        SDL_SetRenderDrawColor(g_ren, c, c, c, (Uint8)(a * 255.0f + 0.5f));
        SDL_FRect r = { (float)(DX + 1), (float)y, (float)(DW - 2), 1.0f };
        SDL_RenderFillRect(g_ren, &r);
    }
    /* 1px frame */
    Uint8 fc = 216;
    fill_rect((float)DX, (float)DY, (float)DW, 1.0f, fc, fc, fc, ga);
    fill_rect((float)DX, (float)(DY + DH - 1), (float)DW, 1.0f, fc, fc, fc, ga);
    fill_rect((float)DX, (float)DY, 1.0f, (float)DH, fc, fc, fc, ga);
    fill_rect((float)(DX + DW - 1), (float)DY, 1.0f, (float)DH, fc, fc, fc, ga);

    /* message */
    const char *msg = "データを削除します。";
    int mw = 0, mh = 0;
    TTF_GetStringSize(g_font_dialog_msg, msg, 0, &mw, &mh);
    SDL_Color col = { 255, 255, 255, ga };
    draw_text_cached(g_font_dialog_msg, msg, 648.0f - (float)mw * 0.5f, 299.0f, col);

    /* YES / NO */
    dialog_draw_box(521, 368, "YES", ga);
    dialog_draw_box(655, 368, "NO", ga);
    SDL_SetRenderDrawBlendMode(g_ren, prev_bm);
}

/* ---- system confirmation dialog (exit / back to title) ----
   Official uses pre-rendered sys_message_base_01 ("ゲームを終了します。")
   and sys_message_base_02 ("タイトル画面に戻ります。") plus the
   sys_message_button sheet (2 cols YES/NO x 3 state rows).  Placement and
   button geometry come from the [MESSAGE] config section. */
static int confirm_layout(int *mx0, int *my0, int *bx, int *by, int *bw, int *bh, int *nx) {
    if (mx0) *mx0 = cfg_int("MESSAGE", "MES_POS_X", 450);
    if (my0) *my0 = cfg_int("MESSAGE", "MES_POS_Y", 267);
    if (bx) *bx = cfg_int("MESSAGE", "MES_B_POS_X", 69);
    if (by) *by = cfg_int("MESSAGE", "MES_B_POS_Y", 99);
    if (bw) *bw = cfg_int("MESSAGE", "MES_B_WIDTH", 108);
    if (bh) *bh = cfg_int("MESSAGE", "MES_B_HEIGHT", 30);
    if (nx) *nx = cfg_int("MESSAGE", "MES_B_NEXT_X", 134);
    return 1;
}
static int confirm_hit(float mx, float my) {
    int mx0, my0, bx, by, bw, bh, nx;
    confirm_layout(&mx0, &my0, &bx, &by, &bw, &bh, &nx);
    if (in_rect(mx, my, mx0 + bx, my0 + by, bw, bh)) return 0;
    if (in_rect(mx, my, mx0 + bx + nx, my0 + by, bw, bh)) return 1;
    return -1;
}
static void confirm_open(int kind) {
    if (g_confirm_kind) return;
    g_confirm_kind = kind;
    g_confirm_press = -1;
    g_confirm_slot = 0;
    g_confirm_action = 0;
    g_side_pressed = 0;
    if (getenv("SIM_TRACE")) lune_logf("[confirm] open kind=%d\n", kind);
}
static void confirm_open_action(int kind, int slot, int action) {
    if (g_confirm_kind) return;
    confirm_open(kind);
    g_confirm_slot = slot;
    g_confirm_action = action;
    if ((action == 2 || action == 3) && load_trans_wanted()) {
        if (g_old_snap) { SDL_DestroyTexture(g_old_snap); g_old_snap = NULL; }
        g_old_snap_fresh = 0;
        g_want_old_snap = 1;
    }
}
static void confirm_no(void) {
    if (getenv("SIM_TRACE")) lune_logf("[confirm] NO kind=%d\n", g_confirm_kind);
    g_confirm_kind = 0;
    g_confirm_action = 0;
    g_confirm_press = -1;
    g_mouse_down = 0;
    if (g_sl_open == 1 && load_trans_wanted()) {
        /* back to LOAD screen: re-grab clean frame on next render */
        g_old_snap_fresh = 0;
        g_want_old_snap = 1;
    } else {
        g_old_snap_fresh = 0;
    }
}
static void confirm_yes(void) {
    int kind = g_confirm_kind;
    if (getenv("SIM_TRACE")) lune_logf("[confirm] YES kind=%d\n", kind);
    g_confirm_kind = 0;
    g_confirm_press = -1;
    g_mouse_down = 0;
    if (kind == 2) g_want_title = 1;
    else if (kind == 1) g_want_exit = 1;
    else if (kind == 3 || kind == 4 || kind == 5) {
        g_pending_action = g_confirm_action;
        g_pending_slot = g_confirm_slot;
    }
    g_confirm_action = 0;
}
static void draw_confirm_dialog(void) {
    int mx0, my0, bx, by, bw, bh, nx;
    confirm_layout(&mx0, &my0, &bx, &by, &bw, &bh, &nx);
    const char *base = "sys_message_base_01";
    if (g_confirm_kind == 2) base = "sys_message_base_02";
    else if (g_confirm_kind == 3) base = "sys_message_base_03";
    else if (g_confirm_kind == 4 || g_confirm_kind == 5) base = "sys_message_base_04";
    draw_asset_in_canvas(base, 0, (float)mx0, (float)my0);
    UiTex *sheet = ui_tex_get(g_ren, "sys_message_button", 0);
    if (!sheet || !sheet->tex) return;
    int hov = confirm_hit(g_mouse_x, g_mouse_y);
    for (int i = 0; i < 2; i++) {
        int dx = mx0 + bx + (i ? nx : 0);
        int dy = my0 + by;
        int st = (hov == i) ? ((g_confirm_press == i && g_mouse_down) ? 2 : 1) : 0;
        float sx = (float)(i * bw);
        float sy = (float)(st * bh);
        if (sy + (float)bh > (float)sheet->h) sy = 0.0f;
        ui_draw_crop(sheet, sx, sy, (float)bw, (float)bh,
                     (float)dx, (float)dy, (float)bw, (float)bh);
    }
}

static SDL_Texture *g_sl_rt;

static void slot_ui_draw(void) {
    if (!g_sl_open || g_sl_alpha <= 0.001f) return;
    Uint8 ga = (Uint8)(g_sl_alpha * 255.0f + 0.5f);
    if (ga >= 255) {
        slot_ui_draw_content(255);
        return;
    }
    if (!g_sl_rt) {
        g_sl_rt = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_ARGB8888,
                                    SDL_TEXTUREACCESS_TARGET, WIN_W, WIN_H);
        if (!g_sl_rt) { slot_ui_draw_content(255); return; }
    }
    SDL_Texture *prev_tgt = SDL_GetRenderTarget(g_ren);
    if (!SDL_SetRenderTarget(g_ren, g_sl_rt)) { slot_ui_draw_content(255); return; }
    SDL_SetRenderDrawColor(g_ren, 0, 0, 0, 0);
    SDL_RenderClear(g_ren);
    slot_ui_draw_content(255);
    SDL_SetRenderTarget(g_ren, prev_tgt);
    SDL_SetTextureBlendMode(g_sl_rt, SDL_BLENDMODE_BLEND);
    SDL_SetTextureAlphaMod(g_sl_rt, ga);
    SDL_FRect dst = { 0, 0, (float)WIN_W, (float)WIN_H };
    SDL_RenderTexture(g_ren, g_sl_rt, NULL, &dst);
    SDL_SetTextureAlphaMod(g_sl_rt, 255);
}

static void slot_ui_activate(int idx, Event *ev, int *have, int *sel,
                             int *auto_mode, int *skip_mode, Uint64 *ev_time) {
    int ids[10];
    slot_id_list(ids);
    if (idx < 0 || idx >= 10) return;
    int id = ids[idx];
    if (id < 0) return;
    if (g_sl_open == 1) {
        if (g_sl_exists[idx] == 0) { push_toast("no data"); return; }
        if (g_sl_exists[idx] == 2) { push_toast("unsupported save format"); return; }
        if (g_set_mes_confirm[1]) {
            confirm_open_action(4, id, 2);
            return;
        }
        if (load_slot(id, ev, have, sel, auto_mode, skip_mode, ev_time, SDL_GetTicks()))
            slot_ui_finish_close();
    } else {
        int can = (*have && ev && (ev->type == EV_TEXT || ev->type == EV_CHOICE ||
                                   ev->type == EV_WAIT || ev->type == EV_MENU));
        if (!can) { push_toast("cannot save here"); return; }
        if (g_set_mes_confirm[0] && g_sl_exists[idx] != 0) {
            confirm_open_action(3, id, 1);
            return;
        }
        if (save_slot(id, ev, *have, *sel)) {
            slots_reload();
            if (getenv("SIM_TRACE")) lune_logf("[slotui] saved slot=%d idx=%d\n", id, idx);
        }
    }
}

static void slot_ui_click(float mx, float my, Event *ev, int *have, int *sel,
                          int *auto_mode, int *skip_mode, Uint64 *ev_time) {
    const char *pre = slot_pre();
    int pg[16], au[8], dl[8], rt[8], bs[16];
    cfg_ints_sec(pre, "PAGE_POS", pg, 16, 0);
    cfg_ints_sec(pre, "AUTO_POS", au, 8, 0);
    cfg_ints_sec(pre, "DEL_POS", dl, 8, 0);
    cfg_ints_sec(pre, "RETURN_POS", rt, 8, 0);
    cfg_ints_sec(pre, "BASE_POS", bs, 16, 0);
    if (g_sl_del_dialog) {
        if (in_rect(mx, my, 521, 368, 104, 26)) {
            slot_delete_confirm_yes();
        } else if (in_rect(mx, my, 655, 368, 104, 26)) {
            /* NO: close dialog, keep the delete mode armed (verified in real game) */
            g_sl_del_dialog = 0;
            g_sl_del_id = 0;
        }
        return;
    }
    if (rt[4] > 0 && in_rect(mx, my, rt[0], rt[1], rt[4], rt[5])) { slot_ui_close(); return; }
    if (au[4] > 0 && in_rect(mx, my, au[0], au[1], au[4], au[5])) {
        g_sl_auto = 1; g_sl_cursor = 0; slots_reload(); return;
    }
    if (dl[4] > 0 && in_rect(mx, my, dl[0], dl[1], dl[4], dl[5])) {
        g_sl_del_armed = !g_sl_del_armed;
        return;
    }
    int cnt = pg[6] > 0 ? pg[6] : 10;
    for (int k = 0; k < cnt; k++) {
        int px = pg[0] + k * (pg[9] > 0 ? pg[9] : pg[4]);
        if (in_rect(mx, my, px, pg[1], pg[4], pg[5])) {
            g_sl_auto = 0; g_sl_page = k; g_sl_cursor = 0; slots_reload(); return;
        }
    }
    int cols = bs[8] > 0 ? bs[8] : 2, rows = bs[7] > 0 ? bs[7] : 5;
    int rowstep = bs[10] > 0 ? bs[10] : bs[5];
    int colstep = bs[13] > 0 ? bs[13] : bs[4];
    for (int i = 0; i < cols * rows && i < 10; i++) {
        int dx = bs[0] + (i % cols) * colstep;
        int dy = bs[1] + (i / cols) * rowstep;
        if (in_rect(mx, my, dx, dy, bs[4], bs[5])) {
            g_sl_cursor = i;
            if (g_sl_del_armed) { slot_delete_ask(i); return; }
            slot_ui_activate(i, ev, have, sel, auto_mode, skip_mode, ev_time);
            return;
        }
    }
}

static void slot_ui_hover(float mx, float my) {
    const char *pre = slot_pre();
    int bs[16];
    cfg_ints_sec(pre, "BASE_POS", bs, 16, 0);
    int cols = bs[8] > 0 ? bs[8] : 2, rows = bs[7] > 0 ? bs[7] : 5;
    int rowstep = bs[10] > 0 ? bs[10] : bs[5];
    int colstep = bs[13] > 0 ? bs[13] : bs[4];
    for (int i = 0; i < cols * rows && i < 10; i++) {
        int dx = bs[0] + (i % cols) * colstep;
        int dy = bs[1] + (i / cols) * rowstep;
        if (in_rect(mx, my, dx, dy, bs[4], bs[5])) { g_sl_cursor = i; return; }
    }
}

/* read TWB_* group-2 entries from [MESSAGEWINDOW] into clickable bar buttons */
static void load_bar_buttons(void) {
    g_bar_n = 0;
    int twm_w = cfg_int("MESSAGEWINDOW", "TWM_WIDTH_02", 1280);
    int twm_h = cfg_int("MESSAGEWINDOW", "TWM_HEIGHT_02", 78);
    int bar_x = (WIN_W - twm_w) / 2;
    int bar_y = WIN_H - twm_h;
    g_bar_w = twm_w; g_bar_h = twm_h; g_bar_gx = bar_x; g_bar_gy = bar_y;
    g_bottom_off = (float)twm_h; g_bottom_anim = 0; g_bottom_hover = 0;
    int n = cfg_count("MESSAGEWINDOW");
    for (int i = 0; i < n && g_bar_n < 32; i++) {
        const char *k = cfg_key_at("MESSAGEWINDOW", i);
        const char *v = cfg_val_at("MESSAGEWINDOW", i);
        if (!k || !v || strncmp(k, "TWB_", 4) != 0) continue;
        int f[8];
        if (sscanf(v, "%d,%d,%d,%d,%d,%d,%d,%d",
                   &f[0], &f[1], &f[2], &f[3], &f[4], &f[5], &f[6], &f[7]) != 8)
            continue;
        if (!f[0] || f[1] != 2 || f[6] <= 0 || f[7] <= 0) continue;
        BarBtn *b = &g_bar_btns[g_bar_n++];
        snprintf(b->action, sizeof(b->action), "%s", k + 4);
        b->x = bar_x + f[2]; b->y = bar_y + f[3];
        b->sx = f[4]; b->sy = f[5]; b->w = f[6]; b->h = f[7];
    }
}

/* 2018 build TEXT_BUTTON_TYPE_02=0: persistent toolbar (TWB group 0).
   Coordinates are offsets inside the message-window canvas. */
static void load_persistent_buttons(void) {
    g_ptb_n = 0;
    if (cfg_int("MESSAGEWINDOW", "TEXT_BUTTON_TYPE_02", 4) != 0) return;
    int mwx = cfg_int("MESSAGEWINDOW", "MW_DRAW_POS_X", 0);
    int mwy = cfg_int("MESSAGEWINDOW", "MW_DRAW_POS_Y", 463);
    int n = cfg_count("MESSAGEWINDOW");
    for (int i = 0; i < n && g_ptb_n < 16; i++) {
        const char *k = cfg_key_at("MESSAGEWINDOW", i);
        const char *v = cfg_val_at("MESSAGEWINDOW", i);
        if (!k || !v || strncmp(k, "TWB_", 4) != 0) continue;
        int f[8];
        if (sscanf(v, "%d,%d,%d,%d,%d,%d,%d,%d",
                   &f[0], &f[1], &f[2], &f[3], &f[4], &f[5], &f[6], &f[7]) != 8)
            continue;
        if (!f[0] || f[1] != 0 || f[6] <= 0 || f[7] <= 0) continue;
        if (strcasecmp(k + 4, "CLOSE") == 0) continue;
        BarBtn *b = &g_ptb_btns[g_ptb_n++];
        memset(b, 0, sizeof(*b));
        snprintf(b->action, sizeof(b->action), "%s", k + 4);
        b->x = mwx + f[2]; b->y = mwy + f[3];
        b->sx = f[4]; b->sy = f[5]; b->w = f[6]; b->h = f[7];
    }
    if (getenv("SIM_TRACE")) {
        lune_logf("[menu] persistent toolbar buttons=%d\n", g_ptb_n);
        for (int i = 0; i < g_ptb_n; i++)
            lune_logf("  [ptb] %s @%d,%d src=%d,%d %dx%d\n",
                    g_ptb_btns[i].action, g_ptb_btns[i].x, g_ptb_btns[i].y,
                    g_ptb_btns[i].sx, g_ptb_btns[i].sy,
                    g_ptb_btns[i].w, g_ptb_btns[i].h);
    }
}

/* 2018 build TEXT_BUTTON_TYPE_01=2: top hover menu (TWB group 1). */
static void load_top_buttons(void) {
    g_top_n = 0;
    g_top_h = cfg_int("MESSAGEWINDOW", "TWM_HEIGHT_01", 48);
    if (g_top_h < 1) g_top_h = 48;
    int n = cfg_count("MESSAGEWINDOW");
    for (int i = 0; i < n && g_top_n < 16; i++) {
        const char *k = cfg_key_at("MESSAGEWINDOW", i);
        const char *v = cfg_val_at("MESSAGEWINDOW", i);
        if (!k || !v || strncmp(k, "TWB_", 4) != 0) continue;
        int f[8];
        if (sscanf(v, "%d,%d,%d,%d,%d,%d,%d,%d",
                   &f[0], &f[1], &f[2], &f[3], &f[4], &f[5], &f[6], &f[7]) != 8)
            continue;
        if (!f[0] || f[1] != 1 || f[6] <= 0 || f[7] <= 0) continue;
        if (strcasecmp(k + 4, "SCENE_BACK") == 0) continue;
        BarBtn *b = &g_top_btns[g_top_n++];
        memset(b, 0, sizeof(*b));
        snprintf(b->action, sizeof(b->action), "%s", k + 4);
        b->x = f[2]; b->y = f[3];
        b->sx = f[4]; b->sy = f[5]; b->w = f[6]; b->h = f[7];
    }
    if (getenv("SIM_TRACE")) {
        lune_logf("[menu] top hover menu h=%d buttons=%d\n", g_top_h, g_top_n);
        for (int i = 0; i < g_top_n; i++)
            lune_logf("  [top] %s @%d,%d src=%d,%d %dx%d\n",
                    g_top_btns[i].action, g_top_btns[i].x, g_top_btns[i].y,
                    g_top_btns[i].sx, g_top_btns[i].sy,
                    g_top_btns[i].w, g_top_btns[i].h);
    }
}

/* read TWB_* group-1 entries from [MESSAGEWINDOW]: right-edge vertical menu.
   TEXT_BUTTON_TYPE_01=3 anchors the TWM_*_01 canvas (126x720) to right/bottom. */
static void load_side_buttons(void) {
    g_side_n = 0;
    int btype = cfg_int("MESSAGEWINDOW", "TEXT_BUTTON_TYPE_01", 3);
    if (btype == 2) {
        g_side_gx = WIN_W; g_side_gy = 0; g_side_gw = 0; g_side_gh = 0;
        load_top_buttons();
        return;
    }
    int twm_w = cfg_int("MESSAGEWINDOW", "TWM_WIDTH_01", 126);
    int twm_h = cfg_int("MESSAGEWINDOW", "TWM_HEIGHT_01", 720);
    g_side_gx = WIN_W - twm_w;
    g_side_gy = WIN_H - twm_h;
    g_side_gw = twm_w; g_side_gh = twm_h;
    int n = cfg_count("MESSAGEWINDOW");
    for (int i = 0; i < n && g_side_n < 8; i++) {
        const char *k = cfg_key_at("MESSAGEWINDOW", i);
        const char *v = cfg_val_at("MESSAGEWINDOW", i);
        if (!k || !v || strncmp(k, "TWB_", 4) != 0) continue;
        int f[8];
        if (sscanf(v, "%d,%d,%d,%d,%d,%d,%d,%d",
                   &f[0], &f[1], &f[2], &f[3], &f[4], &f[5], &f[6], &f[7]) != 8)
            continue;
        if (!f[0] || f[1] != 1 || f[6] <= 0 || f[7] <= 0) continue;
        SideBtn *b = &g_side_btns[g_side_n++];
        snprintf(b->action, sizeof(b->action), "%s", k + 4);
        b->x = g_side_gx + f[2]; b->y = g_side_gy + f[3];
        b->sx = f[4]; b->sy = f[5]; b->w = f[6]; b->h = f[7];
    }
    if (getenv("SIM_TRACE")) {
        lune_logf("[menu] side group=%dx%d at (%d,%d) buttons=%d\n",
                g_side_gw, g_side_gh, g_side_gx, g_side_gy, g_side_n);
        for (int i = 0; i < g_side_n; i++)
            lune_logf("  [side] %s @%d,%d src=%d,%d %dx%d\n",
                    g_side_btns[i].action, g_side_btns[i].x, g_side_btns[i].y,
                    g_side_btns[i].sx, g_side_btns[i].sy,
                    g_side_btns[i].w, g_side_btns[i].h);
    }
}

/* right-edge menu hover / fade (exe 0x422b70 polls TWB groups; 0x422720
   animates group 1 opacity out over 200 ms, group 2 slides up from below) */
static void side_menu_close_immediate(void) {
    g_side_open = 0; g_side_alpha = 0.0f; g_side_fading = 0; g_side_hover = -1;
}

static int side_menu_hit(float mx, float my) {
    for (int i = 0; i < g_side_n; i++) {
        SideBtn *b = &g_side_btns[i];
        if (!ui_action_visible(b->action)) continue;
        int vw = b->x + b->w > WIN_W ? WIN_W - b->x : b->w;
        if (mx >= b->x && mx < b->x + vw && my >= b->y && my < b->y + b->h)
            return i;
    }
    return -1;
}

static void side_menu_click(void) {
    if (g_side_hover < 0 || g_side_hover >= g_side_n) return;
    const char *a = g_side_btns[g_side_hover].action;
    if (!ui_action_visible(a)) return;
    if (strcasecmp(a, "SAVE") == 0) {
        side_menu_close_immediate();
        slot_ui_open(2);
    } else if (strcasecmp(a, "LOAD") == 0) {
        side_menu_close_immediate();
        slot_ui_open(1);
    } else if (strcasecmp(a, "SYSTEM") == 0 || strcasecmp(a, "SYSTEM2") == 0) {
        system_menu_open(0);
    } else if (strcasecmp(a, "TITLE") == 0) {
        side_menu_close_immediate();
        confirm_open(2);
    } else if (strcasecmp(a, "EXIT") == 0) {
        side_menu_close_immediate();
        confirm_open(1);
    }
    if (getenv("SIM_TRACE")) lune_logf("[menu] click %s\n", a);
}

static int quick_save_exists(void) {
    char dat[720];
    slot_paths(QUICK_SLOT, dat, sizeof(dat), NULL, 0);
    FILE *f = fopen(dat, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    int ok = ftell(f) > 0;
    fclose(f);
    return ok;
}

static void ui_action(const char *action, Event *ev, int *have, int *sel,
                      int *auto_mode, int *skip_mode, Uint64 *ev_time, Uint64 now) {
    if (!action) return;
    if (strcasecmp(action, "QSAVE") == 0) {
        if (save_slot(QUICK_SLOT, ev, *have, *sel)) {
            if (g_set_mes_confirm[2]) {
                g_sysnotice_kind = 6;
                g_sysnotice_until = now + 1200;
            }
        }
    } else if (strcasecmp(action, "QLOAD") == 0) {
        if (g_set_mes_confirm[3] && quick_save_exists()) {
            confirm_open_action(5, QUICK_SLOT, 3);
        } else {
            load_slot(QUICK_SLOT, ev, have, sel, auto_mode, skip_mode, ev_time, now);
        }
    } else if (strcasecmp(action, "SKIP") == 0) {
        *skip_mode = !*skip_mode;
        if (*skip_mode) *auto_mode = 0;
        *ev_time = now;
    } else if (strcasecmp(action, "AUTO") == 0) {
        *auto_mode = !*auto_mode;
        if (*auto_mode) *skip_mode = 0;
        *ev_time = now;
    } else if (strcasecmp(action, "SYSTEM") == 0 || strcasecmp(action, "SYSTEM2") == 0) {
        g_sys_open = !g_sys_open;
    } else if (strcasecmp(action, "VOICE") == 0) {
        if (*have && ev->type == EV_TEXT && ev->voice[0])
            audio_on_sound(SND_VOICE_PLAY, ev->voice, 0);
    } else if (strcasecmp(action, "BACKLOG") == 0) {
        /* Startup info / title / system-screen / status overlay contexts must
           not open the backlog. */
        if (ext_twb_allowed(ev, *have)) {
            g_log_open = 1;
            g_log_page = 0;
        }
    } else if (strcasecmp(action, "CLOSE") == 0) {
        g_text_hidden = !g_text_hidden;
    }
    if (getenv("SIM_TRACE"))
        lune_logf("[ui] action=%s have=%d skip=%d auto=%d\n",
                action, *have, *skip_mode, *auto_mode);
}

static int ext_twb_allowed(const Event *ev, int have) {
    if (!have || !ev) return 0;
    if (g_before_title) return 0;
    if (g_confirm_kind) return 0;
    if (g_sl_open || g_sys_open || g_log_open || g_text_hidden) return 0;
    if (title_menu_state(ev, have)) return 0;
    if (extra_ui_active()) return 0;
    if (ev->type == EV_END || ev->type == EV_STATUS || ev->type == EV_NAME || ev->type == EV_INHERIT_LOAD || ev->type == EV_MOVIE) return 0;
    return 1;
}

static void twb_action(const char *a, Event *ev, int *have, int *sel,
                       int *auto_mode, int *skip_mode, Uint64 *ev_time, Uint64 now) {
    if (!a) return;
    if (strcasecmp(a, "SAVE") == 0) {
        slot_ui_open(2);
    } else if (strcasecmp(a, "LOAD") == 0) {
        slot_ui_open(1);
    } else if (strcasecmp(a, "SYSTEM") == 0 || strcasecmp(a, "SYSTEM2") == 0) {
        system_menu_open(1);
    } else if (strcasecmp(a, "TITLE") == 0) {
        confirm_open(2);
    } else if (strcasecmp(a, "EXIT") == 0) {
        confirm_open(1);
    } else if (strcasecmp(a, "BGV_FLAG_CHANGE") == 0) {
        /* handled by engine audio state; nothing to do here */
    } else {
        ui_action(a, ev, have, sel, auto_mode, skip_mode, ev_time, now);
    }
    if (getenv("SIM_TRACE"))
        lune_logf("[twb] action=%s\n", a);
}

static void on_sys_action(int kind, const char *arg) {
    if (kind == SYS_EXIT) {
        confirm_open(1);
    } else if (kind == SYS_OPEN_URL) {
        char msg[192];
        snprintf(msg, sizeof(msg), "URL: http://%s", arg ? arg : "");
        push_toast(msg);
        if (getenv("SIM_TRACE")) lune_logf("[sys] open url http://%s\n", arg ? arg : "");
    } else if (kind == SYS_OPEN_LOAD) {
        slot_ui_open(1);
    } else if (kind == SYS_OPEN_SAVE) {
        slot_ui_open(2);
    }
}

static void log_push(const Event *ev) {
    if (!ev || !ev->text[0]) return;
    if (ev->type != EV_TEXT && ev->type != EV_CHOICE) return;
    if (g_log_n > 0) {
        LogEnt *last = &g_log[g_log_n - 1];
        if (strcmp(last->speaker, ev->speaker) == 0 && strcmp(last->text, ev->text) == 0)
            return;
    }
    if (g_log_n >= LOG_MAX) {
        memmove(&g_log[0], &g_log[1], sizeof(LogEnt) * (LOG_MAX - 1));
        g_log_n = LOG_MAX - 1;
    }
    LogEnt *e = &g_log[g_log_n++];
    snprintf(e->speaker, sizeof(e->speaker), "%s", ev->speaker);
    snprintf(e->text, sizeof(e->text), "%s", ev->text);
}

static int log_page_size(void) {
    int m = cfg_int("BACKLOG", "BACKLOG_MAX", 4);
    if (m < 1) m = 1;
    if (m > 8) m = 8;
    return m;
}

static int log_max_page(void) {
    int ps = log_page_size();
    if (g_log_n <= ps) return 0;
    return (g_log_n - 1) / ps;
}

static void draw_backlog(void) {
    UiTex *base = ui_tex_get(g_ren, "sys_backlog_base", 0);
    if (base && base->tex)
        ui_draw_scaled(base, (float)base->px, (float)base->pt, (float)base->w, (float)base->h);
    else
        fill_rect(0, 0, WIN_W, WIN_H, 8, 8, 10, 255);

    int px = cfg_int("BACKLOG", "BACKLOG_POS_X", 94);
    int py = cfg_int("BACKLOG", "BACKLOG_POS_Y", 100);
    int nx = cfg_int("BACKLOG", "BACKLOG_NEXT_X", 0);
    int ny = cfg_int("BACKLOG", "BACKLOG_NEXT_Y", 160);
    int nmx = cfg_int("BACKLOG", "BACKLOG_NAME_X", 0);
    int nmy = cfg_int("BACKLOG", "BACKLOG_NAME_Y", -30);
    int ps = log_page_size();
    if (ps < 1) ps = 1;
    if (g_log_page > log_max_page()) g_log_page = log_max_page();
    if (g_log_page < 0) g_log_page = 0;
    int end = g_log_n - g_log_page * ps;
    int start = end - ps;
    if (start < 0) start = 0;
    for (int i = start; i < end && i < g_log_n; i++) {
        int j = i - start;
        float bx = (float)(px + j * nx);
        float by = (float)(py + j * ny);
        LogEnt *e = &g_log[i];
        if (e->speaker[0])
            draw_text_shadow(e->speaker, bx + (float)nmx, by + (float)nmy,
                             (SDL_Color){255, 222, 170, 255});
        int tw = WIN_W - px - 150;
        if (tw < 200) tw = 200;
        draw_wrapped(e->text, bx, by, (float)tw, 32.0f,
                     (SDL_Color){245, 242, 235, 255});
    }
    char hint[128];
    snprintf(hint, sizeof(hint), "PAGE %d/%d  [WHEEL / UP / DOWN] scroll  [ESC / RIGHT CLICK] close",
             g_log_page + 1, log_max_page() + 1);
    draw_text_small(hint, 94, 690, (SDL_Color){170, 160, 150, 255});
}

static void draw_side_menu(void) {
    if (g_sys_open || extra_ui_active() || !g_side_open || g_side_alpha <= 0.001f) return;
    ui_global_alpha = g_side_alpha;
    char nm[64];
    win_asset(nm, sizeof(nm), "sys_window_menu_a");
    draw_asset_in_canvas(nm, 0, (float)g_side_gx, (float)g_side_gy);
    win_asset(nm, sizeof(nm), "sys_window_button");
    UiTex *btn = ui_tex_get(g_ren, nm, 0);
    if (btn && btn->tex) {
        for (int i = 0; i < g_side_n; i++) {
            SideBtn *b = &g_side_btns[i];
            if (!ui_action_visible(b->action)) continue;
            int row = (i == g_side_hover) ? (g_side_pressed ? 2 : 1) : 0;
            float sy = (float)b->sy + (float)(row * b->h);
            ui_draw_crop(btn, (float)b->sx, sy, (float)b->w, (float)b->h,
                         (float)b->x, (float)b->y, (float)b->w, (float)b->h);
        }
    }
    ui_global_alpha = 1.0f;
}

/* per-frame hover / transition update for the two message-window button groups */
static void ui_groups_update(int active, Uint64 now) {
    /* group 1: right-edge vertical menu (instant appear, 200ms fade out) */
    int in_side = active && g_mouse_x >= (float)g_side_gx && g_mouse_x < (float)WIN_W &&
                  g_mouse_y >= (float)g_side_gy && g_mouse_y < (float)(g_side_gy + g_side_gh);
    if (!active) {
        side_menu_close_immediate();
    } else if (in_side) {
        if (!g_side_open) { g_side_open = 1; g_side_fading = 0; }
        g_side_alpha = 1.0f;
    } else if (g_side_open) {
        if (!g_side_fading) { g_side_fading = 1; g_side_fade_t0 = now; }
        float p = (float)(now - g_side_fade_t0) / 200.0f;
        if (p >= 1.0f) { g_side_open = 0; g_side_fading = 0; g_side_alpha = 0.0f; }
        else g_side_alpha = 1.0f - p;
    }
    g_side_hover = g_side_open ? side_menu_hit(g_mouse_x, g_mouse_y) : -1;

    /* group 2: bottom toolbar; slides up from below (200 ms ease-out) when the
       cursor enters the bottom strip, hides immediately on leave */
    int in_bar = active && g_bar_n > 0 && g_mouse_y >= (float)g_bar_gy && g_mouse_y < (float)WIN_H;
    if (in_bar) {
        if (!g_bottom_hover) {
            g_bottom_hover = 1;
            g_bottom_anim = 1;
            g_bottom_t0 = now;
            g_bottom_off = (float)g_bar_h;
        }
        if (g_bottom_anim) {
            float p = (float)(now - g_bottom_t0) / 200.0f;
            if (p < 0) p = 0;
            if (p > 1) p = 1;
            float e = 1.0f - (1.0f - p) * (1.0f - p);
            g_bottom_off = (float)g_bar_h * (1.0f - e);
            if (p >= 1.0f) { g_bottom_anim = 0; g_bottom_off = 0.0f; }
        }
    } else {
        g_bottom_hover = 0;
        g_bottom_anim = 0;
        g_bottom_off = (float)g_bar_h;
    }
}

static int in_rect(float mx, float my, int x, int y, int w, int h) {
    return mx >= x && mx <= x + w && my >= y && my <= y + h;
}

/* ------------------------------------------------------------------ */
/* debug helpers: input injection (SIM_INPUT) and debug overlay        */
/* ------------------------------------------------------------------ */
static const char *mouse_btn_name(int b) {
    switch (b) {
    case SDL_BUTTON_LEFT: return "LEFT";
    case SDL_BUTTON_MIDDLE: return "MIDDLE";
    case SDL_BUTTON_RIGHT: return "RIGHT";
    default: return "BTN";
    }
}

static SDL_Keycode key_from_name(const char *s) {
    if (!s || !*s) return SDLK_UNKNOWN;
    if (!strcasecmp(s, "space")) return SDLK_SPACE;
    if (!strcasecmp(s, "enter") || !strcasecmp(s, "return")) return SDLK_RETURN;
    if (!strcasecmp(s, "esc") || !strcasecmp(s, "escape")) return SDLK_ESCAPE;
    if (!strcasecmp(s, "up")) return SDLK_UP;
    if (!strcasecmp(s, "down")) return SDLK_DOWN;
    if (!strcasecmp(s, "left")) return SDLK_LEFT;
    if (!strcasecmp(s, "right")) return SDLK_RIGHT;
    if (!strcasecmp(s, "pageup")) return SDLK_PAGEUP;
    if (!strcasecmp(s, "pagedown")) return SDLK_PAGEDOWN;
    if (!strcasecmp(s, "home")) return SDLK_HOME;
    if (!strcasecmp(s, "end")) return SDLK_END;
    if (!strcasecmp(s, "delete") || !strcasecmp(s, "del")) return SDLK_DELETE;
    if (!strcasecmp(s, "backspace")) return SDLK_BACKSPACE;
    if (!strcasecmp(s, "tab")) return SDLK_TAB;
    if (!strcasecmp(s, "f3")) return SDLK_F3;
    if (s[1] == 0 && (unsigned char)s[0] > 0x20 && (unsigned char)s[0] < 0x7f) {
        unsigned char c = (unsigned char)s[0];
        if (c >= 'A' && c <= 'Z') c = (unsigned char)(c - 'A' + 'a');
        return (SDL_Keycode)c;
    }
    return SDLK_UNKNOWN;
}

typedef struct {
    int kind;
    float a, b;
    uint64_t at;
    int done;
    char key[64];
} InjEvent;
enum { INJ_NONE = 0, INJ_MOVE, INJ_CLICK, INJ_RCLICK, INJ_MDOWN, INJ_MUP, INJ_KEY, INJ_WHEEL, INJ_QUIT, INJ_TEXT };
static InjEvent g_inj[512];
static int g_inj_n;
/* Test automation: SIM_CHOICES="a,b,c,..." picks the given option index at
   each successive EV_CHOICE (after a short settle), and SIM_SKIP=1 starts in
   fast-skip mode.  Used to walk story branches without manual clicking. */
static int g_sim_choices[96];
static int g_sim_choices_n;
static int g_sim_choices_i;
static void parse_sim_choices(const char *spec) {
    if (!spec || !*spec) return;
    char buf[512];
    snprintf(buf, sizeof(buf), "%s", spec);
    char *save = NULL;
    for (char *t = strtok_r(buf, ",", &save); t && g_sim_choices_n < 96;
         t = strtok_r(NULL, ",", &save)) {
        while (*t == ' ') t++;
        g_sim_choices[g_sim_choices_n++] = atoi(t);
    }
}


/* SIM_INPUT="move:320,180@200;click:320,180@600;key:SPACE@900;wheel:0,-1@1200;quit@2000" */
static void parse_inject(const char *spec) {
    if (!spec || !*spec) return;
    char buf[16384];
    snprintf(buf, sizeof(buf), "%s", spec);
    char *save = NULL;
    for (char *tok = strtok_r(buf, ";", &save); tok && g_inj_n < 512;
         tok = strtok_r(NULL, ";", &save)) {
        while (*tok == ' ') tok++;
        char *at = strchr(tok, '@');
        uint64_t t = 0;
        if (at) { *at = 0; t = (uint64_t)strtoull(at + 1, NULL, 10); }
        InjEvent *ie = &g_inj[g_inj_n];
        memset(ie, 0, sizeof(*ie));
        ie->at = t;
        if (!strncmp(tok, "key:", 4)) {
            ie->kind = INJ_KEY;
            snprintf(ie->key, sizeof(ie->key), "%s", tok + 4);
        } else if (!strncmp(tok, "text:", 5)) {
            ie->kind = INJ_TEXT;
            snprintf(ie->key, sizeof(ie->key), "%s", tok + 5);
        } else if (!strncmp(tok, "move:", 5)) {
            ie->kind = INJ_MOVE;
            if (sscanf(tok + 5, "%f,%f", &ie->a, &ie->b) != 2) continue;
        } else if (!strncmp(tok, "rclick:", 7)) {
            ie->kind = INJ_RCLICK;
            if (sscanf(tok + 7, "%f,%f", &ie->a, &ie->b) != 2) continue;
        } else if (!strncmp(tok, "click:", 6)) {
            ie->kind = INJ_CLICK;
            if (sscanf(tok + 6, "%f,%f", &ie->a, &ie->b) != 2) continue;
        } else if (!strncmp(tok, "down:", 5)) {
            ie->kind = INJ_MDOWN;
            if (sscanf(tok + 5, "%f,%f", &ie->a, &ie->b) != 2) continue;
        } else if (!strncmp(tok, "up:", 3)) {
            ie->kind = INJ_MUP;
            if (sscanf(tok + 3, "%f,%f", &ie->a, &ie->b) != 2) continue;
        } else if (!strncmp(tok, "wheel:", 6)) {
            ie->kind = INJ_WHEEL;
            if (sscanf(tok + 6, "%f,%f", &ie->a, &ie->b) != 2) continue;
        } else if (!strcmp(tok, "quit")) {
            ie->kind = INJ_QUIT;
        } else {
            continue;
        }
        g_inj_n++;
    }
}

static void logical_to_window(float lx, float ly, float *wx, float *wy) {
    if (g_ren && SDL_RenderCoordinatesToWindow(g_ren, lx, ly, wx, wy)) return;
    *wx = lx; *wy = ly;
}

/* SDL window pixel coordinates -> 1280x720 logical canvas coordinates
   (accounts for window resizing and letterboxing) */
static void event_to_logical(SDL_Event *e) {
    float lx = 0, ly = 0;
    if (!g_ren) return;
    if (e->type == SDL_EVENT_MOUSE_MOTION) {
        if (SDL_RenderCoordinatesFromWindow(g_ren, e->motion.x, e->motion.y, &lx, &ly)) {
            e->motion.x = lx; e->motion.y = ly;
        }
    } else if (e->type == SDL_EVENT_MOUSE_BUTTON_DOWN || e->type == SDL_EVENT_MOUSE_BUTTON_UP) {
        if (SDL_RenderCoordinatesFromWindow(g_ren, e->button.x, e->button.y, &lx, &ly)) {
            e->button.x = lx; e->button.y = ly;
        }
    } else if (e->type == SDL_EVENT_MOUSE_WHEEL) {
        if (SDL_RenderCoordinatesFromWindow(g_ren, e->wheel.mouse_x, e->wheel.mouse_y, &lx, &ly)) {
            e->wheel.mouse_x = lx; e->wheel.mouse_y = ly;
        }
    }
}

#ifdef __SWITCH__
/* ---- Switch：操作模式尺寸同步 + 原生触摸转鼠标 ---------------------------- */
static int g_sw_mode = -1;
static Uint32 g_touch_finger = 0;
static int g_touch_active = 0, g_touch_wait_release = 0;
static float g_touch_last_nx = 0.f, g_touch_last_ny = 0.f;
static void sw_pad_hide_cursor(void);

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
    int mode = (int)appletGetOperationMode();
    if (mode != g_sw_mode) {
        g_sw_mode = mode;
        lune_logf("[nx] operation mode=%d native=%dx%d\n", mode, nw, nh);
    }
    int ww = 0, wh = 0;
    SDL_GetWindowSize(g_win, &ww, &wh);
    if (ww == nw && wh == nh) return;
    SDL_SetWindowSize(g_win, nw, nh);
    lune_logf("[nx] window %dx%d -> %dx%d\n", ww, wh, nw, nh);
}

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
            int ww = 1280, wh = 720;
            SDL_GetWindowSize(g_win, &ww, &wh);
            if (ww <= 0) ww = 1280;
            if (wh <= 0) wh = 720;
            int px = (int)(g_touch_last_nx * ww + 0.5f);
            int py = (int)(g_touch_last_ny * wh + 0.5f);
            if (px < 0) px = 0; if (px >= ww) px = ww - 1;
            if (py < 0) py = 0; if (py >= wh) py = wh - 1;
            SDL_Event ev;
            SDL_zero(ev);
            ev.type = SDL_EVENT_MOUSE_BUTTON_UP;
            ev.button.windowID = SDL_GetWindowID(g_win);
            ev.button.button = SDL_BUTTON_LEFT;
            ev.button.down = false;
            ev.button.clicks = 1;
            ev.button.x = (float)px; ev.button.y = (float)py;
            SDL_PushEvent(&ev);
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
    int px = (int)(nx * ww + 0.5f), py = (int)(ny * wh + 0.5f);
    if (px < 0) px = 0; if (px >= ww) px = ww - 1;
    if (py < 0) py = 0; if (py >= wh) py = wh - 1;
    if (!g_touch_active) {
        g_touch_active = 1;
        g_touch_last_nx = nx; g_touch_last_ny = ny;
        sw_pad_hide_cursor();
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = SDL_EVENT_MOUSE_MOTION;
        ev.motion.windowID = SDL_GetWindowID(g_win);
        ev.motion.x = (float)px; ev.motion.y = (float)py;
        SDL_PushEvent(&ev);
        SDL_zero(ev);
        ev.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
        ev.button.windowID = SDL_GetWindowID(g_win);
        ev.button.button = SDL_BUTTON_LEFT;
        ev.button.down = true;
        ev.button.clicks = 1;
        ev.button.x = (float)px; ev.button.y = (float)py;
        SDL_PushEvent(&ev);
    } else if (nx != g_touch_last_nx || ny != g_touch_last_ny) {
        g_touch_last_nx = nx; g_touch_last_ny = ny;
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = SDL_EVENT_MOUSE_MOTION;
        ev.motion.windowID = SDL_GetWindowID(g_win);
        ev.motion.state = SDL_BUTTON_LMASK;
        ev.motion.x = (float)px; ev.motion.y = (float)py;
        SDL_PushEvent(&ev);
    }
}
static PadState g_pad_state;
static int g_pad_inited = 0;
static float g_pad_cx = 0.5f, g_pad_cy = 0.5f;
static int g_pad_visible = 0, g_pad_armed = 1;
static int g_pad_left_down = 0, g_pad_right_down = 0;
static Uint64 g_pad_last_ms = 0, g_pad_last_scroll = 0;

static void sw_pad_deadzone(Sint16 rx, Sint16 ry, float *ox, float *oy) {
    const float dz = 0.15f;
    float x = (float)rx / 32767.0f, y = (float)ry / 32767.0f;
    float mag = sqrtf(x * x + y * y);
    if (mag <= dz) { *ox = *oy = 0.0f; return; }
    if (mag > 1.0f) { x /= mag; y /= mag; mag = 1.0f; }
    float k = ((mag - dz) / (1.0f - dz)) / mag;
    *ox = x * k; *oy = y * k;
}
static void sw_pad_motion(void) {
    if (!g_win) return;
    int ww = 1280, wh = 720;
    SDL_GetWindowSize(g_win, &ww, &wh);
    SDL_Event ev; SDL_zero(ev);
    ev.type = SDL_EVENT_MOUSE_MOTION;
    ev.motion.windowID = SDL_GetWindowID(g_win);
    ev.motion.x = g_pad_cx * (float)(ww > 0 ? ww - 1 : 0);
    ev.motion.y = g_pad_cy * (float)(wh > 0 ? wh - 1 : 0);
    ev.motion.state = (g_pad_left_down ? SDL_BUTTON_LMASK : 0) | (g_pad_right_down ? SDL_BUTTON_RMASK : 0);
    SDL_PushEvent(&ev);
}
static void sw_pad_button(int button, int down) {
    if (!g_win) return;
    sw_pad_motion();
    int ww = 1280, wh = 720;
    SDL_GetWindowSize(g_win, &ww, &wh);
    SDL_Event ev; SDL_zero(ev);
    ev.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    ev.button.windowID = SDL_GetWindowID(g_win);
    ev.button.button = (Uint8)button;
    ev.button.down = down ? true : false;
    ev.button.clicks = 1;
    ev.button.x = g_pad_cx * (float)(ww > 0 ? ww - 1 : 0);
    ev.button.y = g_pad_cy * (float)(wh > 0 ? wh - 1 : 0);
    SDL_PushEvent(&ev);
}
static void sw_pad_key(SDL_Keycode key, SDL_Scancode sc, int down) {
    SDL_Event ev; SDL_zero(ev);
    ev.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    ev.key.key = key;
    ev.key.scancode = sc;
    ev.key.down = down ? true : false;
    ev.key.mod = down ? SDL_KMOD_LCTRL : 0;
    SDL_PushEvent(&ev);
}
static void sw_pad_hide_cursor(void) { g_pad_visible = 0; g_pad_armed = 0; }
static void sw_pad_poll(void) {
    if (!g_win) return;
    if (!g_pad_inited) {
        padConfigureInput(1, HidNpadStyleSet_NpadStandard);
        padInitializeDefault(&g_pad_state);
        g_pad_inited = 1;
    }
    padUpdate(&g_pad_state);
    static int conn_logged = -1;
    int conn = padIsConnected(&g_pad_state) ? 1 : 0;
    if (conn != conn_logged) { conn_logged = conn; lune_logf("[SW_PAD] connected=%d\n", conn); }
    if (!conn) return;
    HidAnalogStickState L = padGetStickPos(&g_pad_state, 0);
    HidAnalogStickState R = padGetStickPos(&g_pad_state, 1);
    float lx = 0, ly = 0, rx = 0, ry = 0;
    sw_pad_deadzone((Sint16)L.x, (Sint16)L.y, &lx, &ly);
    sw_pad_deadzone((Sint16)R.x, (Sint16)R.y, &rx, &ry);
    ly = -ly; ry = -ry;
    float mag = sqrtf(lx * lx + ly * ly);
    if (g_pad_armed) { if (mag > 0.0f) g_pad_visible = 1; }
    else if (mag > 0.5f) { g_pad_armed = 1; g_pad_visible = 1; }

    Uint64 now = SDL_GetTicks();
    if (g_pad_last_ms == 0) g_pad_last_ms = now;
    float dt = (float)(now - g_pad_last_ms) / 1000.0f;
    g_pad_last_ms = now;
    if (dt > 0.033f) dt = 0.033f;
    if (!g_pad_left_down && !g_pad_right_down && g_pad_visible && (lx != 0 || ly != 0)) {
        float dx = lx * 0.55f * dt, dy = ly * 0.55f * dt;
        float sm = sqrtf(dx * dx + dy * dy);
        if (sm > 0.015f) { dx *= 0.015f / sm; dy *= 0.015f / sm; }
        float nx = g_pad_cx + dx, ny = g_pad_cy + dy;
        if (nx < 0) nx = 0; if (nx > 1) nx = 1;
        if (ny < 0) ny = 0; if (ny > 1) ny = 1;
        if ((nx - g_pad_cx) * (nx - g_pad_cx) + (ny - g_pad_cy) * (ny - g_pad_cy) >= 0.002f * 0.002f) {
            g_pad_cx = nx; g_pad_cy = ny;
            sw_pad_motion();
        }
    }
    if (ry != 0.0f && now - g_pad_last_scroll >= 110) {
        int dy = ry < 0.0f ? 1 : -1;
        int ww = 1280, wh = 720;
        SDL_GetWindowSize(g_win, &ww, &wh);
        SDL_Event ev; SDL_zero(ev);
        ev.type = SDL_EVENT_MOUSE_WHEEL;
        ev.wheel.windowID = SDL_GetWindowID(g_win);
        ev.wheel.y = (float)dy;
        ev.wheel.direction = SDL_MOUSEWHEEL_NORMAL;
        ev.wheel.mouse_x = g_pad_cx * (float)(ww > 0 ? ww - 1 : 0);
        ev.wheel.mouse_y = g_pad_cy * (float)(wh > 0 ? wh - 1 : 0);
        SDL_PushEvent(&ev);
        g_pad_last_scroll = now;
    }

    Uint64 bd = padGetButtonsDown(&g_pad_state), bu = padGetButtonsUp(&g_pad_state);
    if ((bd | bu) & (HidNpadButton_A | HidNpadButton_B)) {
        if (bd & (HidNpadButton_A | HidNpadButton_B)) { g_pad_armed = 1; g_pad_visible = 1; }
        if (bd & (HidNpadButton_A | HidNpadButton_B)) { static int btn_logged = 0; if (!btn_logged) { btn_logged = 1; lune_logf("[SW_PAD] button down 0x%llx\n", (unsigned long long)bd); } }
        if (g_pad_visible) {
            if (bd & HidNpadButton_A) { g_pad_left_down = 1; sw_pad_button(SDL_BUTTON_LEFT, 1); }
            if (bu & HidNpadButton_A) { g_pad_left_down = 0; sw_pad_button(SDL_BUTTON_LEFT, 0); }
            if (bd & HidNpadButton_B) { g_pad_right_down = 1; sw_pad_button(SDL_BUTTON_RIGHT, 1); }
            if (bu & HidNpadButton_B) { g_pad_right_down = 0; sw_pad_button(SDL_BUTTON_RIGHT, 0); }
        }
    }
    if (bd & HidNpadButton_Y) sw_pad_key(SDLK_LCTRL, SDL_SCANCODE_LCTRL, 1);
    if (bu & HidNpadButton_Y) sw_pad_key(SDLK_LCTRL, SDL_SCANCODE_LCTRL, 0);
}
static unsigned char *g_cur_rgba = NULL;
static int g_cur_w = 0, g_cur_h = 0, g_cur_hx = 0, g_cur_hy = 0, g_cur_state = 0;
static SDL_Texture *g_cur_tex = NULL;
static SDL_Renderer *g_cur_ren = NULL;
static uint32_t sw_cur_u32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static int sw_cur_load(void) {
    if (g_cur_state) return g_cur_state == 1;
    g_cur_state = 2;
    FILE *f = fopen("romfs:/default.cur", "rb");
    if (!f) f = fopen("sdmc:/switch/vnrun/default.cur", "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END); long len = ftell(f); fseek(f, 0, SEEK_SET);
    if (len < 22) { fclose(f); return 0; }
    unsigned char *d = (unsigned char *)malloc((size_t)len);
    if (!d || fread(d, 1, (size_t)len, f) != (size_t)len) { free(d); fclose(f); return 0; }
    fclose(f);
    uint16_t type = (uint16_t)(d[2] | (d[3] << 8));
    uint16_t count = (uint16_t)(d[4] | (d[5] << 8));
    if (type != 2 || count == 0 || 6 + (size_t)count * 16 > (size_t)len) { free(d); return 0; }
    int best = 0, bestArea = -1;
    for (int i = 0; i < (int)count; ++i) {
        const unsigned char *e = d + 6 + i * 16;
        int w = e[0] ? e[0] : 256, h = e[1] ? e[1] : 256;
        if (w * h > bestArea) { bestArea = w * h; best = i; }
    }
    const unsigned char *e = d + 6 + best * 16;
    int hotX = e[4] | (e[5] << 8), hotY = e[6] | (e[7] << 8);
    uint32_t off = sw_cur_u32(e + 12);
    if ((size_t)off + 40 > (size_t)len) { free(d); return 0; }
    const unsigned char *bmp = d + off;
    int w = (int)sw_cur_u32(bmp + 4), bh = (int)sw_cur_u32(bmp + 8);
    uint16_t bpp = (uint16_t)(bmp[14] | (bmp[15] << 8));
    uint32_t comp = sw_cur_u32(bmp + 16);
    if (sw_cur_u32(bmp) != 40 || comp != 0 || bpp != 32) { free(d); return 0; }
    int h = bh / 2;
    if (w <= 0 || h <= 0) { free(d); return 0; }
    size_t xorBytes = (size_t)w * (size_t)h * 4;
    size_t maskPitch = ((((size_t)w + 7) / 8) + 3) / 4 * 4;
    size_t maskBytes = maskPitch * (size_t)h;
    if ((size_t)off + 40 + xorBytes + maskBytes > (size_t)len) { free(d); return 0; }
    const unsigned char *xorPix = bmp + 40, *mask = xorPix + xorBytes;
    unsigned char *rgba = (unsigned char *)malloc((size_t)w * (size_t)h * 4);
    if (!rgba) { free(d); return 0; }
    for (int y = 0; y < h; ++y) {
        int sy = h - 1 - y;
        const unsigned char *src = xorPix + (size_t)sy * (size_t)w * 4;
        const unsigned char *mrow = mask + (size_t)sy * maskPitch;
        unsigned char *dst = rgba + (size_t)y * (size_t)w * 4;
        for (int x = 0; x < w; ++x) {
            unsigned char b = src[x*4], g = src[x*4+1], r = src[x*4+2], a = src[x*4+3];
            int masked = (mrow[x >> 3] >> (7 - (x & 7))) & 1;
            if (masked) a = 0; else if (a == 0) a = 255;
            dst[x*4] = r; dst[x*4+1] = g; dst[x*4+2] = b; dst[x*4+3] = a;
        }
    }
    free(d);
    g_cur_rgba = rgba; g_cur_w = w; g_cur_h = h; g_cur_hx = hotX; g_cur_hy = hotY;
    g_cur_state = 1;
    lune_logf("[CURSOR] default.cur loaded: %dx%d hotspot=(%d,%d)\n", w, h, hotX, hotY);
    return 1;
}
static void sw_pad_draw(SDL_Renderer *ren) {
    if (!ren || !g_pad_visible) return;
    /* 光标直接按渲染器逻辑坐标 (1280x720) 绘制；不要再改 viewport/scale，
       否则会打断 SDL 的 logical presentation，在 Switch 上表现为画面刷新闪烁。 */
    int ww = 1280, wh = 720;
    if (g_win) SDL_GetWindowSize(g_win, &ww, &wh);
    if (ww <= 0) ww = 1280;
    if (wh <= 0) wh = 720;
    const float sx = (float)WIN_W / (float)ww, sy = (float)WIN_H / (float)wh;
    const float lx = g_pad_cx * (float)WIN_W, ly = g_pad_cy * (float)WIN_H;
    if (sw_cur_load()) {
        if (!g_cur_tex || g_cur_ren != ren) {
            if (g_cur_tex) SDL_DestroyTexture(g_cur_tex);
            g_cur_ren = ren;
            g_cur_tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, g_cur_w, g_cur_h);
            if (g_cur_tex) {
                SDL_UpdateTexture(g_cur_tex, NULL, g_cur_rgba, g_cur_w * 4);
                SDL_SetTextureBlendMode(g_cur_tex, SDL_BLENDMODE_BLEND);
                SDL_SetTextureScaleMode(g_cur_tex, SDL_SCALEMODE_NEAREST);
            }
        }
        if (g_cur_tex) {
            SDL_FRect dst = {
                lx - (float)g_cur_hx * sx, ly - (float)g_cur_hy * sy,
                (float)g_cur_w * sx, (float)g_cur_h * sy
            };
            SDL_SetTextureColorMod(g_cur_tex, 255, 255, 255);
            SDL_SetTextureAlphaMod(g_cur_tex, 255);
            SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
            int drew = SDL_RenderTexture(ren, g_cur_tex, NULL, &dst);
            { static int draw_logged = 0; if (!draw_logged) { draw_logged = 1; lune_logf("[CURSOR] SDL draw at (%.1f,%.1f) dst %.1fx%.1f ok=%d\n", lx, ly, dst.w, dst.h, drew); } }
            if (drew) return;
        }
    }
    float w = 12.0f * sx, h = 12.0f * sy;
    SDL_FRect b = { lx - w * 0.75f, ly - h * 0.75f, w * 1.5f, h * 1.5f };
    SDL_FRect f = { lx - w * 0.5f, ly - h * 0.5f, w, h };
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 200); SDL_RenderFillRect(ren, &b);
    SDL_SetRenderDrawColor(ren, 255, 255, 255, 255); SDL_RenderFillRect(ren, &f);
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255); SDL_RenderRect(ren, &f);
}
#endif

static void inj_push_motion(float x, float y) {
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = SDL_EVENT_MOUSE_MOTION;
    logical_to_window(x, y, &ev.motion.x, &ev.motion.y);
    SDL_PushEvent(&ev);
}

static void inj_push_button(float x, float y, int btn, int down) {
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
    logical_to_window(x, y, &ev.button.x, &ev.button.y);
    ev.button.button = (Uint8)btn;
    ev.button.down = down ? true : false;
    SDL_PushEvent(&ev);
}

static void inj_push_key(SDL_Keycode k, int down) {
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
    ev.key.key = k;
    ev.key.scancode = SDL_GetScancodeFromKey(k, NULL);
    ev.key.down = down ? true : false;
    SDL_PushEvent(&ev);
}

static void inj_push_wheel(float dx, float dy) {
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = SDL_EVENT_MOUSE_WHEEL;
    ev.wheel.x = dx;
    ev.wheel.y = dy;
    logical_to_window(g_mouse_x, g_mouse_y, &ev.wheel.mouse_x, &ev.wheel.mouse_y);
    SDL_PushEvent(&ev);
}

static void inject_pump(Uint64 now) {
    for (int i = 0; i < g_inj_n; i++) {
        InjEvent *ie = &g_inj[i];
        if (ie->done || now < ie->at) continue;
        ie->done = 1;
        switch (ie->kind) {
        case INJ_MOVE:
            inj_push_motion(ie->a, ie->b);
            break;
        case INJ_CLICK:
        case INJ_RCLICK: {
            int btn = (ie->kind == INJ_CLICK) ? SDL_BUTTON_LEFT : SDL_BUTTON_RIGHT;
            inj_push_motion(ie->a, ie->b);
            inj_push_button(ie->a, ie->b, btn, 1);
            inj_push_button(ie->a, ie->b, btn, 0);
            break;
        }
        case INJ_MDOWN:
            inj_push_motion(ie->a, ie->b);
            inj_push_button(ie->a, ie->b, SDL_BUTTON_LEFT, 1);
            break;
        case INJ_MUP:
            inj_push_button(ie->a, ie->b, SDL_BUTTON_LEFT, 0);
            break;
        case INJ_KEY: {
            SDL_Keycode k = key_from_name(ie->key);
            if (k != SDLK_UNKNOWN) {
                inj_push_key(k, 1);
                inj_push_key(k, 0);
            }
            break;
        }
        case INJ_TEXT: {
            SDL_Event te;
            SDL_zero(te);
            te.type = SDL_EVENT_TEXT_INPUT;
            te.text.text = ie->key;
            SDL_PushEvent(&te);
            break;
        }
        case INJ_WHEEL:
            inj_push_wheel(ie->a, ie->b);
            break;
        case INJ_QUIT: {
            /* test-hook quit: bypass the interactive window-close confirm */
            g_want_exit = 1;
            break;
        }
        default:
            break;
        }
    }
}

/* ---- G20/0262 shake slot runtime (10 layers) ---------------------------
   Exe 0x45a9b0/0x45aaf0/0x45ab50: each slot plays a 4*dur ms bounce.
   With mode6==0 (all script uses), phases are:
     0..dur        out = (curX,curY) * t          cur = start (A,B)
     dur..3*dur    out = (f13,f17)*t + (A,B)     (cur = -/+ span)
     3*dur..4*dur  out = (f15,f19)*t + (C,D)     (cur = +/- span, halved if count==1)
   f13/f15 = ±(|A|+|C|), f17/f19 = ±(|B|+|D|). */
typedef struct { unsigned serial; Uint64 t0; float ox, oy; int active; } ShakeRt;
static ShakeRt g_shake_rt[10];

static int ispan_abs(int v) { return v < 0 ? -v : v; }
static void shake_eval(const ShakeRt *rt, int xs, int xe, int ys, int ye,
                       int dur, int count, int mode6, double el, float *ox, float *oy) {
    *ox = *oy = 0.0f;
    if (dur <= 0 || mode6 != 0) return;
    int f13 = 0, f15 = 0, f17 = 0, f19 = 0;
    if (xs < xe) { f13 = ispan_abs(xs) + ispan_abs(xe); f15 = -f13; }
    else if (xs > xe) { f15 = ispan_abs(xs) + ispan_abs(xe); f13 = -f15; }
    if (ys < ye) { f17 = ispan_abs(ys) + ispan_abs(ye); f19 = -f17; }
    else if (ys > ye) { f19 = ispan_abs(ys) + ispan_abs(ye); f17 = -f19; }
    double d = (double)dur;
    if (el < d) {
        double t = el / d;
        *ox = (float)(xs * t);
        *oy = (float)(ys * t);
    } else if (el < 3.0 * d) {
        double t = (el - d) / (2.0 * d);
        *ox = (float)(f13 * t + xs);
        *oy = (float)(f17 * t + ys);
    } else if (el < 4.0 * d) {
        double t = (el - 3.0 * d) / d;
        int cx = f15, cy = f19;
        if (count == 1) { cx /= 2; cy /= 2; }
        *ox = (float)(cx * t + xe);
        *oy = (float)(cy * t + ye);
    }
    (void)rt;
}

static void shake_tick(Uint64 now) {
    for (int i = 0; i < 10; i++) {
        int active = 0, xs = 0, xe = 0, ys = 0, ye = 0, dur = 0, count = 0, mode6 = 0;
        unsigned ser = 0;
        int on = vm_shake_slot_get(i, &active, &xs, &xe, &ys, &ye, &dur, &count, &mode6, &ser);
        ShakeRt *rt = &g_shake_rt[i];
        if (!on || !active) { rt->active = 0; rt->ox = rt->oy = 0; rt->serial = ser; continue; }
        if (rt->serial != ser || !rt->active) {
            rt->serial = ser; rt->active = 1;
            rt->t0 = now;
        }
        double el = (double)(now - rt->t0) / 1000.0;
        if (el >= 4.0 * (double)dur) {
            rt->active = 0; rt->ox = rt->oy = 0;
            continue;
        }
        shake_eval(rt, xs, xe, ys, ye, dur, count, mode6, el, &rt->ox, &rt->oy);
    }
}
static float shake_x(int i) { return (i >= 0 && i < 10) ? g_shake_rt[i].ox : 0.0f; }
static float shake_y(int i) { return (i >= 0 && i < 10) ? g_shake_rt[i].oy : 0.0f; }

/* ---- G20/012c blocking movie playback (libav decode) ------------------- */
static void movie_play_modal(const char *name) {
    if (!name || !*name) return;
    if (getenv("SIM_MOVIE_SKIP") || getenv("SIM_SKIP") || getenv("SIM_FAST_SKIP")) {
        if (getenv("SIM_TRACE")) lune_logf("[movie] skip %s (SIM_SKIP)\n", name);
        return;
    }
    char path[1400];
    snprintf(path, sizeof(path), "%smovie/%s", g_pac_dir, name);
    FILE *tf = fopen(path, "rb");
    if (!tf) {
        snprintf(path, sizeof(path), "%s%s", g_pac_dir, name);
        tf = fopen(path, "rb");
    }
    if (!tf) {
        lune_logf("[movie] not found: %s\n", name);
        return;
    }
    fclose(tf);
    char err[256];
    Movie *mv = movie_open(path, err, sizeof(err));
    if (!mv) {
        lune_logf("[movie] open failed %s: %s\n", path, err);
        return;
    }
    int w = movie_width(mv), h = movie_height(mv);
    int aframes = movie_audio_prepare(mv);
    int pcm_total = 0;
    const int16_t *pcm = movie_audio_data(mv, &pcm_total);
    (void)aframes;
    if (getenv("SIM_TRACE"))
        lune_logf("[movie] play %s (%dx%d, audio=%d frames, dur=%.2fs)\n",
                path, w, h, pcm_total, movie_duration(mv));
    SDL_Texture *tex = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_RGBA32,
                                         SDL_TEXTUREACCESS_STREAMING, w, h);
    if (!tex) { movie_close(mv); return; }
    const char *shot_after_s = getenv("SIM_MOVIE_AT");
    long shot_at = shot_after_s ? atol(shot_after_s) : -1;
    const char *shot_path = getenv("SIM_MOVIE_SHOT");
    audio_movie_clear();
    Uint64 t0 = SDL_GetTicks();
    int pushed = 0, eof = 0, have_frame = 0, drawn_once = 0, skipped = 0;
    double fpts = 0.0, last_pts = 0.0;
    int frames_shown = 0;
    for (;;) {
        Uint64 now = SDL_GetTicks();
        double el = (double)(now - t0) / 1000.0;
        inject_pump(now);
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_QUIT) { SDL_PushEvent(&e); skipped = 1; break; }
            if (e.type == SDL_EVENT_KEY_DOWN &&
                (e.key.key == SDLK_ESCAPE || e.key.key == SDLK_RETURN ||
                 e.key.key == SDLK_SPACE || e.key.key == SDLK_KP_ENTER)) { skipped = 1; break; }
            if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) { skipped = 1; break; }
        }
        if (skipped) break;
        if (shot_at >= 0 && now - t0 >= (Uint64)shot_at) {
            if (shot_path && *shot_path) {
                SDL_Surface *ss = SDL_RenderReadPixels(g_ren, NULL);
                if (ss) {
                    SDL_Surface *rgb = SDL_ConvertSurface(ss, SDL_PIXELFORMAT_RGB24);
                    SDL_SaveBMP(rgb ? rgb : ss, shot_path);
                    if (rgb) SDL_DestroySurface(rgb);
                    SDL_DestroySurface(ss);
                }
            }
            break;
        }
        /* audio pushed ~150ms ahead of playback clock */
        if (pcm && pcm_total > 0) {
            int want = (int)((el + 0.15) * 44100.0);
            if (want > pcm_total) want = pcm_total;
            while (pushed < want) {
                int n = want - pushed;
                if (n > 2048) n = 2048;
                audio_movie_push(pcm + (size_t)pushed * 2u, n);
                pushed += n;
            }
        }
        int drew = 0;
        for (;;) {
            if (!have_frame) {
                if (eof) break;
                int r = movie_video_next(mv, &fpts);
                if (r > 0) have_frame = 1;
                else { eof = 1; break; }
            }
            if (el + 0.002 >= fpts || !drawn_once) {
                SDL_UpdateTexture(tex, NULL, movie_video_rgba(mv), w * 4);
                have_frame = 0; drawn_once = 1; drew = 1;
                last_pts = fpts; frames_shown++;
            } else break;
        }
        if (drew || frames_shown == 0) {
            if (frames_shown > 0) {
                SDL_SetRenderTarget(g_ren, NULL);
                SDL_SetRenderDrawColor(g_ren, 0, 0, 0, 255);
                SDL_RenderClear(g_ren);
                SDL_FRect dst = { 0, 0, (float)WIN_W, (float)WIN_H };
                SDL_RenderTexture(g_ren, tex, NULL, &dst);
                SDL_RenderPresent(g_ren);
            }
        }
        if (eof && !have_frame && drawn_once && el >= last_pts) break;
        if (eof && !drawn_once) break;
        SDL_Delay(2);
    }
    if (skipped) audio_movie_clear();
    if (getenv("SIM_TRACE"))
        lune_logf("[movie] done %s shown=%d skipped=%d elapsed=%.2fs\n",
                name, frames_shown, skipped, (double)(SDL_GetTicks() - t0) / 1000.0);
    SDL_DestroyTexture(tex);
    movie_close(mv);
}

/* G40/0x3c provisional EXTRAs gallery page renderer (view script):
   full-page asset (page_on preferred) + nav text fallback if asset missing. */
/* G40/0x3c / 0x46 CG GALLERY page renderer (layout/rules reversed from the
   2016 exe 0x440220 / 0x43f9c0 and verified frame-by-frame against the
   Lutris gallery recording):
     - page base asset = script asset[2] (cgmodeXX, all thumbnails greyscale);
       script asset[3] (cgmodeXX_on) supplies colour/highlight crops.
     - type 10 cells (180x104 rect from G40/0x46 names list):
         seen = names present in seen CG table ([HCG]); total = names count
         seen == 0            -> draw script asset[0] (nodata, opaque) over cell
         0 < seen < total     -> draw script asset[1] (incomplete alpha overlay)
         hover && seen > 0    -> colour crop of cgmodeXX_on at cell rect first
         count label "%2d/%2d" (VIEW_GRAPHIC_COUNT xoff/yoff/font/colour)
     - type 1 nav buttons (PREVIOUS/RETURN/NEXT): hover -> bright crop from
       cgmodeXX_on at the item rect.
     - 達成率 number: floor(seen CG / total [HCG] * 100) printed "%3d" using
       sys_number digit cells (VIEW_CG_PERCENT x,y; VIEW_NUMBER_SIZE w,h);
       label and % sign are baked in the page asset. */
static int g_gal_view;
static char g_gal_view_names[1400];
static int g_gal_view_variant;

static const char *gal_view_current(void) {
    static char nm[96];
    const char *p = g_gal_view_names;
    int want = g_gal_view_variant, k = 0;
    while (p && *p) {
        const char *c = strchr(p, ',');
        size_t l = c ? (size_t)(c - p) : strlen(p);
        if (k == want) {
            if (l >= sizeof(nm)) l = sizeof(nm) - 1;
            memcpy(nm, p, l); nm[l] = 0;
            while (l > 0 && (nm[l-1] == ' ' || nm[l-1] == '\r')) nm[--l] = 0;
            return nm;
        }
        k++;
        if (!c) break;
        p = c + 1;
    }
    nm[0] = 0;
    return nm;
}

static int gal_view_variant_count(void) {
    const char *p = g_gal_view_names;
    int n = 0;
    while (p && *p) {
        n++;
        const char *c = strchr(p, ',');
        if (!c) break;
        p = c + 1;
    }
    return n > 0 ? n : 1;
}

static int gal_open_at(float mx, float my) {
    int n = vm_gallery_count();
    for (int i = n - 1; i >= 0; i--) {
        int tp = 0, x1 = 0, y1 = 0, x2 = 0, y2 = 0;
        char nm[1400] = "";
        if (!vm_gallery_item(i, &tp, &x1, &y1, &x2, &y2, nm, sizeof(nm))) continue;
        if (tp != 10 || x2 <= x1 || y2 <= y1) continue;
        if (mx < (float)x1 || mx > (float)x2 || my < (float)y1 || my > (float)y2) continue;
        int seen = 0, total = 0;
        vm_gallery_counts(i, &seen, &total);
        if (seen <= 0) return 1; /* locked cell: consume click */
        snprintf(g_gal_view_names, sizeof(g_gal_view_names), "%s", nm);
        g_gal_view_variant = 0;
        g_gal_view = 1;
        if (getenv("SIM_TRACE")) lune_logf("[gallery] open viewer %s\n", nm);
        return 1;
    }
    return 0;
}

static int gal_music_click(float mx, float my) {
    int n = vm_gallery_count();
    for (int i = n - 1; i >= 0; i--) {
        int tp = 0, x1 = 0, y1 = 0, x2 = 0, y2 = 0;
        char nm[128] = "";
        if (!vm_gallery_item(i, &tp, &x1, &y1, &x2, &y2, nm, sizeof(nm))) continue;
        if (tp != 0x1e && tp != 0x1f) continue;
        if (x2 <= x1 || y2 <= y1) continue;
        if (mx < (float)x1 || mx > (float)x2 || my < (float)y1 || my > (float)y2) continue;
        if (tp == 0x1e) {
            if (getenv("SIM_TRACE")) lune_logf("[music] play %s\n", nm);
            audio_on_sound(SND_BGM_STOP, NULL, 0);
            audio_on_sound(SND_BGM_PLAY, nm, 0);
        } else {
            if (getenv("SIM_TRACE")) lune_logf("[music] stop\n");
            audio_on_sound(SND_BGM_STOP, NULL, 0);
        }
        return 1;
    }
    return 0;
}

static void draw_gallery(void) {
    if (!vm_gallery_active()) return;
    const char *base_n = vm_gallery_asset(2);
    const char *on_n = vm_gallery_asset(3);
    const char *nodata_n = vm_gallery_asset(0);
    const char *inc_n = vm_gallery_asset(1);
    UiTex *base = (base_n && base_n[0]) ? ui_tex_get(g_ren, base_n, 0) : NULL;
    if (base && base->tex) {
        ui_draw_crop(base, 0.0f, 0.0f, (float)base->w, (float)base->h,
                     0.0f, 0.0f, (float)base->w, (float)base->h);
    } else {
        SDL_SetRenderDrawColor(g_ren, 14, 14, 18, 255);
        SDL_FRect full = {0, 0, (float)WIN_W, (float)WIN_H};
        SDL_RenderFillRect(g_ren, &full);
    }
    UiTex *on = (on_n && on_n[0]) ? ui_tex_get(g_ren, on_n, 0) : NULL;
    UiTex *nd = (nodata_n && nodata_n[0]) ? ui_tex_get(g_ren, nodata_n, 0) : NULL;
    UiTex *ic = (inc_n && inc_n[0]) ? ui_tex_get(g_ren, inc_n, 0) : NULL;
    int n = vm_gallery_count();
    for (int i = 0; i < n; i++) {
        int tp = 0, x1 = 0, y1 = 0, x2 = 0, y2 = 0;
        char nm[1400] = "";
        if (!vm_gallery_item(i, &tp, &x1, &y1, &x2, &y2, nm, sizeof(nm))) continue;
        int w = x2 - x1, h = y2 - y1;
        if (w <= 0 || h <= 0 || tp == 2) continue;
        int hov = g_mouse_x >= (float)x1 && g_mouse_x < (float)(x1 + w) &&
                  g_mouse_y >= (float)y1 && g_mouse_y < (float)(y1 + h);
        if (tp == 10) {
            int seen = 0, total = 0;
            vm_gallery_counts(i, &seen, &total);
            if (hov && seen > 0 && on && on->tex)
                ui_draw_crop(on, (float)x1, (float)y1, (float)w, (float)h,
                             (float)x1, (float)y1, (float)w, (float)h);
            if (seen == 0) {
                if (nd && nd->tex)
                    ui_draw_crop(nd, 0.0f, 0.0f, (float)nd->w, (float)nd->h,
                                 (float)x1, (float)y1, (float)w, (float)h);
            } else if (seen < total && ic && ic->tex) {
                ui_draw_crop(ic, 0.0f, 0.0f, (float)ic->w, (float)ic->h,
                             (float)x1, (float)y1, (float)w, (float)h);
            }
            char lab[32];
            snprintf(lab, sizeof(lab), "%d/%d", seen, total);
            unsigned c = g_vcfg.count_color;
            SDL_Color col = { (Uint8)((c >> 16) & 0xff), (Uint8)((c >> 8) & 0xff),
                              (Uint8)(c & 0xff), 255 };
            draw_text_font(g_font_gal, lab,
                           (float)(x1 + g_vcfg.count_xoff),
                           (float)(y1 + g_vcfg.count_yoff), col);
        } else if (tp == 20) {
            /* HSCENE (scene recollection) thumbnail:
               locked -> asset[0] nodata tile over the cell (official
                         0x440654 fallback blit);
               unlocked -> bright crop from the page _on asset (official
                           0x900110 scene object, name registered for click). */
            int seen = 0, total = 0;
            vm_gallery_counts(i, &seen, &total);
            if (seen) {
                if (hov && on && on->tex)
                    ui_draw_crop(on, (float)x1, (float)y1, (float)w, (float)h,
                                 (float)x1, (float)y1, (float)w, (float)h);
            } else if (nd && nd->tex) {
                ui_draw_crop(nd, 0.0f, 0.0f, (float)nd->w, (float)nd->h,
                             (float)x1, (float)y1, (float)w, (float)h);
            }
        } else if (tp == 22) {
            /* STORY FLOW node: unlock is [HSC] seen table (script-driven:
               loading any node script marks its [HSC] entry, as does
               G50/0004; 100% button uses G50/0003).  Unseen -> notpassed
               stamp overlay (asset[0]); seen -> colored crop from
               flowmodeXX_on on hover. */
            int seen = 0, total = 0;
            vm_gallery_counts(i, &seen, &total);
            if (!seen) {
                if (nd && nd->tex)
                    ui_draw_crop(nd, 0.0f, 0.0f, (float)nd->w, (float)nd->h,
                                 (float)x1, (float)y1, (float)w, (float)h);
            } else if (hov && on && on->tex) {
                ui_draw_crop(on, (float)x1, (float)y1, (float)w, (float)h,
                             (float)x1, (float)y1, (float)w, (float)h);
            }
        } else if (tp == 0x1e) {
            const char *cur = audio_bgm_name();
            int playing = cur && cur[0] && strcmp(cur, nm) == 0;
            if ((hov || playing) && on && on->tex)
                ui_draw_crop(on, (float)x1, (float)y1, (float)w, (float)h,
                             (float)x1, (float)y1, (float)w, (float)h);
        } else if (tp == 0x1f) {
            if (hov && on && on->tex)
                ui_draw_crop(on, (float)x1, (float)y1, (float)w, (float)h,
                             (float)x1, (float)y1, (float)w, (float)h);
        } else if (tp == 1) {
            if (hov && on && on->tex)
                ui_draw_crop(on, (float)x1, (float)y1, (float)w, (float)h,
                             (float)x1, (float)y1, (float)w, (float)h);
        }
    }
    if (g_gal_view) {
        /* Official viewer: pure fullscreen CG, no overlaid chrome. */
        SDL_SetRenderDrawColor(g_ren, 0, 0, 0, 255);
        SDL_FRect full = { 0, 0, (float)WIN_W, (float)WIN_H };
        SDL_RenderFillRect(g_ren, &full);
        const char *vn = gal_view_current();
        if (vn && vn[0]) {
            char layers[4][64];
            int nl = ui_file_layers(vn, layers);
            if (nl > 0) {
                UiTex *first = ui_tex_get(g_ren, layers[0], 0);
                float cw = (first && first->cw > 0) ? (float)first->cw : (float)WIN_W;
                float chh = (first && first->ch > 0) ? (float)first->ch : (float)WIN_H;
                float scx = (float)WIN_W / cw, scy = (float)WIN_H / chh;
                for (int li = 0; li < nl; li++) {
                    UiTex *lt = ui_tex_get(g_ren, layers[li], 0);
                    if (!lt || !lt->tex) continue;
                    SDL_SetTextureAlphaMod(lt->tex, 255);
                    ui_draw_crop(lt, 0, 0, (float)lt->w, (float)lt->h,
                                 (float)lt->px * scx, (float)lt->pt * scy,
                                 (float)lt->w * scx, (float)lt->h * scy);
                }
            } else {
                UiTex *vt = ui_tex_get(g_ren, vn, 0);
                if (vt && vt->tex)
                    ui_draw_scaled(vt, 0, 0, (float)WIN_W, (float)WIN_H);
            }
        }
        return;
    }
    /* completion percentage drawn with the sys_number 0-9 digit atlas.
       Official 0x4400b0 only paints it for CG gallery pages; HSCENE
       pages (hsmodeXX) show no counter in the top-right corner. */
    if (!base_n || strncmp(base_n, "cgmode", 6) != 0) return;
    int pct = vm_cg_percent();
    if (pct < 0) pct = 0;
    if (pct > 999) pct = 999;
    UiTex *num = ui_tex_get(g_ren, "sys_number", 0);
    if (num && num->tex) {
        char pb[8];
        snprintf(pb, sizeof(pb), "%3d", pct);
        int nw = g_vcfg.num_w, nh = g_vcfg.num_h;
        for (int i = 0; i < 3 && pb[i]; i++) {
            if (pb[i] < '0' || pb[i] > '9') continue;
            int d = pb[i] - '0';
            float sx = (float)(d * 20);
            float sw = 20.0f;
            if (sx + sw > (float)num->w) sw = (float)num->w - sx;
            if (sw <= 0) continue;
            ui_draw_crop(num, sx, 0.0f, sw, 26.0f,
                         (float)(g_vcfg.pct_x + i * nw), (float)g_vcfg.pct_y,
                         (float)nw * sw / 20.0f, (float)nh);
        }
    }
}

static void draw_vm_overlays(int hide_hud, int hide_icons, int hide_time) {
    /* G20/0x1f4 / 0x1f5: TIME HUD banner (time_1_x_y) anchored top-left
       (logo + action counter + item circles); hidden by the modal status
       overlay (EV_STATUS) which shows only the scene + silhouettes */
    const char *tn = vm_time_name();
    UiTex *tt = NULL;
    if (!hide_time && vm_time_show() && tn && tn[0]) {
        tt = ui_tex_get(g_ren, tn, 0);
        if (tt && tt->tex)
            ui_draw_scaled(tt, (float)tt->px, (float)tt->pt,
                           (float)tt->w, (float)tt->h);
    }
    /* G20/0x1ff / 0x200: stamina gauge (精力ゲージ), value 0..100 from the
       named variable ($glo040).  Verified against the real map capture:
       frame at (253,54) from map_button (200,0,323,46); pink fill strip
       (200,46,261,14) clipped to round(261*val/100) placed at (302,78). */
    if (vm_glow_show() && !hide_hud) {
        /* displayed value may be mid-tween (G20/0x200 animates over 2 s) */
        float val = vm_glow_value_f();
        if (val < 0.0f) val = 0.0f;
        if (val > 100.0f) val = 100.0f;
        UiTex *ms = ui_tex_get(g_ren, "map_button", 0);
        if (ms && ms->tex) {
            ui_draw_crop(ms, 200.0f, 0.0f, 323.0f, 46.0f,
                         253.0f, 54.0f, 323.0f, 46.0f);
            int fw = (int)(val * 0.01f * 261.0f + 0.5f);
            if (fw > 261) fw = 261;
            if (fw > 0)
                ui_draw_crop(ms, 200.0f, 46.0f, (float)fw, 14.0f,
                             302.0f, 78.0f, (float)fw, 14.0f);
        }
    }
    /* persistent map HUD buttons added by G50/0xca/cb (UseItem) and
       0xcc/cd (status): 100x100 cells of map_button, states at y=0/100/200;
       active look is the yellow-outlined row 1, hover/pressed row 2. */
    if (!hide_hud && !hide_icons) {
        UiTex *ms = NULL;
        for (int wi = 0; wi < 2; wi++) {
            if (!vm_hud_show(wi)) continue;
            int bx = 0, by = 0, bw = 0, bh = 0;
            if (!vm_hud_rect(wi, &bx, &by, &bw, &bh) || bw <= 0 || bh <= 0) continue;
            if (!ms) ms = ui_tex_get(g_ren, "map_button", 0);
            if (!ms || !ms->tex) break;
            int hov = g_mouse_x >= (float)bx && g_mouse_x < (float)(bx + bw) &&
                      g_mouse_y >= (float)by && g_mouse_y < (float)(by + bh);
            int st = hov ? 2 : 1;
            float sx = (float)(wi == 0 ? 0 : 100);
            float sy = (float)(st * 100);
            if (sy + (float)bh > (float)ms->h) sy = 0.0f;
            ui_draw_crop(ms, sx, sy, (float)bw, (float)bh,
                         (float)bx, (float)by, (float)bw, (float)bh);
        }
    }
    /* G20/0x1fe: EFX overlay image (e.g. Ecs_Navi_001..005) top-left */
    const char *ef = vm_efx_name();
    if (ef && ef[0]) {
        UiTex *et = ui_tex_get(g_ren, ef, 0);
        if (et && et->tex)
            ui_draw_scaled(et, (float)et->px, (float)et->pt,
                           (float)et->w, (float)et->h);
    }
}

/* persistent HUD UseItem(0)/status(1) buttons visible & clickable while
   the map HUD is shown outside menus (G50/0xca..0xcd; scripts 90_MAP00). */
static int g_hud_press = -1;
static int hud_button_hit(float mx, float my, const Event *ev, int have) {
    if (vm_dummy_block()) return -1; /* G20/0x66 transparent click blocker active */
    if (g_sl_open || g_sys_open || g_log_open || g_text_hidden) return -1;
    if (have && ev && (ev->type == EV_TEXT || ev->type == EV_STATUS || ev->type == EV_CHOICE))
        return -1; /* hidden with text / while a modal screen is up */
    if (have && ev && ev->type == EV_MENU && menu_has_special()) return -1;
    for (int wi = 0; wi < 2; wi++) {
        if (!vm_hud_show(wi)) continue;
        int bx = 0, by = 0, bw = 0, bh = 0;
        if (!vm_hud_rect(wi, &bx, &by, &bw, &bh) || bw <= 0 || bh <= 0) continue;
        if (mx >= (float)bx && mx <= (float)(bx + bw) &&
            my >= (float)by && my <= (float)(by + bh)) return wi;
    }
    return -1;
}

static void draw_flash_overlay(void) {
    float r = 1, g = 1, b = 1, a = 0;
    if (!vm_flash_get(&r, &g, &b, &a)) return;
    if (a <= 0.001f) return;
    SDL_SetRenderDrawBlendMode(g_ren, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(g_ren, (Uint8)(r * 255.0f), (Uint8)(g * 255.0f),
                           (Uint8)(b * 255.0f), (Uint8)(a * 255.0f));
    SDL_FRect full = { 0, 0, (float)WIN_W, (float)WIN_H };
    SDL_RenderFillRect(g_ren, &full);
}

/* official scene chunk6 +0x4c/+0x50 / record +0x21 xoff need the sprite
   canvas size; exe 0x41a2f0 reads it from the character/sprite table. */
static void asset_size_cb(const char *name, int *w, int *h) {
    *w = 0; *h = 0;
    if (!name || !name[0] || !g_ren) return;
    if (strncmp(name, "fm_", 3) == 0) {
        char layers[4][64];
        char cb[96];
        const char *dn = chara_clothes_name(name, cb, sizeof(cb));
        int nl = ui_chara_layers(dn, layers);
        if (nl <= 0 && dn != name) nl = ui_chara_layers(name, layers);
        if (nl > 0) {
            UiTex *t = ui_tex_get(g_ren, layers[0], 0);
            if (t && t->tex) {
                *w = t->cw > 0 ? t->cw : t->w;
                *h = t->ch > 0 ? t->ch : t->h;
                return;
            }
        }
    }
    UiTex *t = ui_tex_get(g_ren, name, 0);
    if (t && t->tex) {
        *w = t->cw > 0 ? t->cw : t->w;
        *h = t->ch > 0 ? t->ch : t->h;
    }
}

#include "charaview.inc"


/* ---- G00/0014 name input modal (official "名前の入力" dialog) ----
   Dialog templates 103/104/133/134/132 selected by payload mode 0..4:
     mode 0: 1 field (巨乳: single protagonist name)
     mode 1: 氏 / 名 (冥刻)
     mode 2: 氏 / 名 / 渾名
     mode 3: 氏 / 名 / 渾名１ / 渾名２
     mode 4: 氏 / 名 / three heroine nicknames (5 fields)
   Buttons: 決定 (validate 1..5 full-width chars each, persist to
   savedata.000) and デフォルト (restore PLAYER_NAME01..05 defaults). */
typedef struct {
    int open, mode, nfields, focus, error;
    char fields[5][64];
    char labels[5][64];
    SDL_FRect box, field[5], btn_ok, btn_def;
    float prompt_y, error_y;
} NameUi;
static NameUi g_name_ui;

static void name_ui_layout(void) {
    int mode = g_name_ui.mode;
    int n = mode + 1;
    int W = (mode <= 1) ? 560 : 480;
    int prompt_lines = (mode <= 1) ? 1 : 2;
    int prompt_h = prompt_lines * 30 + 10;
    int fields_h;
    if (mode == 0) fields_h = 38;
    else if (mode == 1) fields_h = 28 + 38;
    else fields_h = n * 70 - 10;
    int btn_h = (mode <= 1) ? 40 : 90;
    int H = 34 + 18 + prompt_h + fields_h + 8 + 50 + btn_h + 18;
    int x = (WIN_W - W) / 2, y = (WIN_H - H) / 2;
    g_name_ui.box = (SDL_FRect){ (float)x, (float)y, (float)W, (float)H };
    int iy = y + 34 + 18;
    g_name_ui.prompt_y = (float)iy;
    iy += prompt_h;
    int inner_x = x + 22, inner_w = W - 44;
    if (mode == 0) {
        g_name_ui.field[0] = (SDL_FRect){ (float)inner_x, (float)iy, (float)inner_w, 38.0f };
        iy += 38;
    } else if (mode == 1) {
        int gap = 18, fw = (inner_w - gap) / 2;
        g_name_ui.field[0] = (SDL_FRect){ (float)inner_x, (float)(iy + 28), (float)fw, 38.0f };
        g_name_ui.field[1] = (SDL_FRect){ (float)(inner_x + fw + gap), (float)(iy + 28), (float)fw, 38.0f };
        iy += 28 + 38;
    } else {
        for (int i = 0; i < n; i++) {
            g_name_ui.field[i] = (SDL_FRect){ (float)inner_x, (float)(iy + 24), (float)inner_w, 36.0f };
            iy += 70;
        }
        iy -= 10;
    }
    iy += 8;
    g_name_ui.error_y = (float)iy;
    iy += 50;
    if (mode <= 1) {
        int gap = 14, bw = (inner_w - gap) / 2;
        g_name_ui.btn_ok = (SDL_FRect){ (float)inner_x, (float)iy, (float)bw, 40.0f };
        g_name_ui.btn_def = (SDL_FRect){ (float)(inner_x + bw + gap), (float)iy, (float)bw, 40.0f };
    } else {
        g_name_ui.btn_def = (SDL_FRect){ (float)inner_x, (float)iy, (float)inner_w, 40.0f };
        g_name_ui.btn_ok = (SDL_FRect){ (float)inner_x, (float)(iy + 50), (float)inner_w, 40.0f };
    }
}

static void name_ui_open(int mode) {
    if (mode < 0) mode = 0;
    if (mode > 4) mode = 0;
    g_name_ui.mode = mode;
    g_name_ui.nfields = mode + 1;
    g_name_ui.open = 1;
    g_name_ui.focus = 0;
    g_name_ui.error = 0;
    for (int i = 0; i < 5; i++) g_name_ui.labels[i][0] = 0;
    if (mode == 1) {
        snprintf(g_name_ui.labels[0], 64, "氏");
        snprintf(g_name_ui.labels[1], 64, "名");
    } else if (mode == 2) {
        snprintf(g_name_ui.labels[0], 64, "氏");
        snprintf(g_name_ui.labels[1], 64, "名");
        snprintf(g_name_ui.labels[2], 64, "渾名");
    } else if (mode == 3) {
        snprintf(g_name_ui.labels[0], 64, "氏");
        snprintf(g_name_ui.labels[1], 64, "名");
        snprintf(g_name_ui.labels[2], 64, "渾名１");
        snprintf(g_name_ui.labels[3], 64, "渾名２");
    } else if (mode == 4) {
        snprintf(g_name_ui.labels[0], 64, "氏");
        snprintf(g_name_ui.labels[1], 64, "名");
        snprintf(g_name_ui.labels[2], 64, "朝霞からの呼び名");
        snprintf(g_name_ui.labels[3], 64, "月乃からの呼び名");
        snprintf(g_name_ui.labels[4], 64, "夕希からの呼び名");
    }
    for (int i = 0; i < g_name_ui.nfields; i++)
        snprintf(g_name_ui.fields[i], sizeof(g_name_ui.fields[i]), "%s", vm_player_name(i));
    name_ui_layout();
    SDL_StartTextInput(g_win);
    if (getenv("SIM_TRACE"))
        lune_logf("[nameui] open mode=%d fields=%d\n", mode, g_name_ui.nfields);
}

static void name_ui_close(void) {
    if (g_name_ui.open) SDL_StopTextInput(g_win);
    g_name_ui.open = 0;
}

static void name_ui_set_defaults(void) {
    for (int i = 0; i < g_name_ui.nfields; i++)
        snprintf(g_name_ui.fields[i], sizeof(g_name_ui.fields[i]), "%s", vm_player_default_name(i));
    g_name_ui.error = 0;
}

static void name_ui_confirm(int *have) {
    for (int i = 0; i < g_name_ui.nfields; i++) {
        if (!vm_player_name_valid(g_name_ui.fields[i])) {
            g_name_ui.error = 1;
            if (getenv("SIM_TRACE"))
                lune_logf("[nameui] invalid field %d: %s\n", i, g_name_ui.fields[i]);
            return;
        }
    }
    for (int i = 0; i < g_name_ui.nfields; i++)
        vm_player_name_set(i, g_name_ui.fields[i]);
    name_ui_close();
    if (have) *have = 0;
    sysdata_save();
    if (getenv("SIM_TRACE"))
        lune_logf("[nameui] confirmed\n");
}

static void name_ui_append(const char *t) {
    if (!t || !*t || !g_name_ui.open) return;
    char *dst = g_name_ui.fields[g_name_ui.focus];
    size_t l = strlen(dst);
    for (const unsigned char *p = (const unsigned char *)t; *p && l + 2 < sizeof(g_name_ui.fields[0]); p++) {
        if (*p < 0x20 || *p == 0x7f) continue;
        dst[l++] = (char)*p;
    }
    dst[l] = 0;
    g_name_ui.error = 0;
}

static void name_ui_backspace(void) {
    char *s = g_name_ui.fields[g_name_ui.focus];
    size_t l = strlen(s);
    if (!l) return;
    l--;
    while (l > 0 && ((unsigned char)s[l] & 0xC0) == 0x80) l--;
    s[l] = 0;
    g_name_ui.error = 0;
}

static void name_ui_event(const SDL_Event *e, int *have) {
    if (!g_name_ui.open) return;
    if (e->type == SDL_EVENT_TEXT_INPUT) {
        name_ui_append(e->text.text);
        return;
    }
    if (e->type == SDL_EVENT_KEY_DOWN) {
        SDL_Keycode k = e->key.key;
        if ((e->key.mod & SDL_KMOD_CTRL) && k == SDLK_V) {
            char *cb = SDL_GetClipboardText();
            if (cb) { name_ui_append(cb); SDL_free(cb); }
            return;
        }
        if (k == SDLK_BACKSPACE) { name_ui_backspace(); return; }
        if (k == SDLK_RETURN || k == SDLK_KP_ENTER) { name_ui_confirm(have); return; }
        if (k == SDLK_TAB || k == SDLK_DOWN || k == SDLK_UP) {
            int dir = (k == SDLK_UP || (k == SDLK_TAB && (e->key.mod & SDL_KMOD_SHIFT))) ? -1 : 1;
            g_name_ui.focus = (g_name_ui.focus + dir + g_name_ui.nfields) % g_name_ui.nfields;
            g_name_ui.error = 0;
        }
        return;
    }
    if (e->type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        if (e->button.button != SDL_BUTTON_LEFT) return;
        float mx = e->button.x, my = e->button.y;
        for (int i = 0; i < g_name_ui.nfields; i++) {
            SDL_FRect r = g_name_ui.field[i];
            if (in_rect(mx, my, (int)r.x, (int)r.y, (int)r.w, (int)r.h)) {
                g_name_ui.focus = i;
                g_name_ui.error = 0;
                return;
            }
        }
        SDL_FRect d = g_name_ui.btn_def, o = g_name_ui.btn_ok;
        if (in_rect(mx, my, (int)d.x, (int)d.y, (int)d.w, (int)d.h)) {
            name_ui_set_defaults();
            return;
        }
        if (in_rect(mx, my, (int)o.x, (int)o.y, (int)o.w, (int)o.h)) {
            name_ui_confirm(have);
            return;
        }
    }
}

static void name_ui_apply_sim(const char *spec, int mode, int *have) {
    if (mode < 0 || mode > 4) mode = 0;
    int n = mode + 1;
    char buf[512];
    snprintf(buf, sizeof(buf), "%s", spec ? spec : "");
    char *sv = NULL, *tok = strtok_r(buf, ",", &sv);
    char vals[5][64];
    for (int i = 0; i < n; i++) {
        const char *def = vm_player_default_name(i);
        const char *v = (tok && *tok) ? tok : def;
        if (!vm_player_name_valid(v)) v = def;
        snprintf(vals[i], sizeof(vals[i]), "%s", v ? v : "");
        tok = strtok_r(NULL, ",", &sv);
    }
    for (int i = 0; i < n; i++) vm_player_name_set(i, vals[i]);
    if (have) *have = 0;
    sysdata_save();
    if (getenv("SIM_TRACE"))
        lune_logf("[nameui] SIM_NAME mode=%d applied\n", mode);
}

static void name_ui_draw_button(SDL_FRect r, const char *label, int is_default) {
    int hov = in_rect(g_mouse_x, g_mouse_y, (int)r.x, (int)r.y, (int)r.w, (int)r.h);
    int press = hov && g_mouse_down;
    Uint8 base = press ? 200 : (hov ? 232 : 225);
    fill_rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2, 90, 90, 90, 255);
    fill_rect(r.x, r.y, r.w, r.h, base, base, base, 255);
    if (is_default) {
        fill_rect(r.x + 1, r.y + 1, r.w - 2, 1, 0, 120, 215, 255);
        fill_rect(r.x + 1, r.y + r.h - 2, r.w - 2, 1, 0, 120, 215, 255);
        fill_rect(r.x + 1, r.y + 1, 1, r.h - 2, 0, 120, 215, 255);
        fill_rect(r.x + r.w - 2, r.y + 1, 1, r.h - 2, 0, 120, 215, 255);
    }
    int tw = 0, th = 0;
    TTF_GetStringSize(g_font_choice, label, 0, &tw, &th);
    draw_text_cached(g_font_choice, label, r.x + (r.w - (float)tw) * 0.5f,
                     r.y + (r.h - (float)th) * 0.5f, (SDL_Color){20, 20, 20, 255});
}

static void draw_name_dialog(void) {
    if (!g_name_ui.open) return;
    name_ui_layout();
    int mode = g_name_ui.mode;
    float bx = g_name_ui.box.x, by = g_name_ui.box.y, bw = g_name_ui.box.w, bh = g_name_ui.box.h;
    fill_rect(bx + 5, by + 5, bw, bh, 0, 0, 0, 110);
    fill_rect(bx - 1, by - 1, bw + 2, bh + 2, 45, 45, 45, 255);
    fill_rect(bx, by, bw, bh, 240, 240, 240, 255);
    fill_rect(bx, by, bw, 34, 10, 36, 106, 255);
    {
        int tw = 0, th = 0;
        TTF_GetStringSize(g_font_choice, "名前の入力", 0, &tw, &th);
        draw_text_cached(g_font_choice, "名前の入力", bx + 12, by + (34 - (float)th) * 0.5f,
                         (SDL_Color){255, 255, 255, 255});
    }
    SDL_Color black = { 20, 20, 20, 255 };
    if (mode <= 1) {
        draw_text_cached(g_font_choice, "主人公の名前を設定してください。（全角5文字）",
                         bx + 22, g_name_ui.prompt_y, black);
    } else {
        draw_text_cached(g_font_choice, "主人公の名前を設定してください。",
                         bx + 22, g_name_ui.prompt_y, black);
        draw_text_cached(g_font_choice, "（全角5文字）",
                         bx + 22, g_name_ui.prompt_y + 30.0f, black);
    }
    for (int i = 0; i < g_name_ui.nfields; i++) {
        SDL_FRect r = g_name_ui.field[i];
        if (g_name_ui.labels[i][0]) {
            float ly = (mode == 1) ? (r.y - 27.0f) : (r.y - 25.0f);
            draw_text_cached(g_font_choice, g_name_ui.labels[i], r.x, ly, black);
        }
        fill_rect(r.x - 1, r.y - 1, r.w + 2, r.h + 2,
                  g_name_ui.focus == i ? 0 : 110,
                  g_name_ui.focus == i ? 120 : 110,
                  g_name_ui.focus == i ? 215 : 110, 255);
        if (g_name_ui.focus == i)
            fill_rect(r.x - 2, r.y - 2, r.w + 4, r.h + 4, 0, 120, 215, 255);
        fill_rect(r.x, r.y, r.w, r.h, 255, 255, 255, 255);
        SDL_Rect clip = { (int)r.x + 2, (int)r.y + 2, (int)r.w - 4, (int)r.h - 4 };
        SDL_SetRenderClipRect(g_ren, &clip);
        int tw = 0, th = 0;
        TTF_GetStringSize(g_font_choice, g_name_ui.fields[i], 0, &tw, &th);
        draw_text_cached(g_font_choice, g_name_ui.fields[i], r.x + 9.0f,
                         r.y + (r.h - (float)th) * 0.5f, black);
        if (g_name_ui.focus == i && (SDL_GetTicks() / 500u) % 2u == 0u) {
            float cx = r.x + 9.0f + (float)tw + 1.0f;
            fill_rect(cx, r.y + 6.0f, 2.0f, r.h - 12.0f, 20, 20, 20, 255);
        }
        SDL_SetRenderClipRect(g_ren, NULL);
    }
    if (g_name_ui.error) {
        SDL_Color red = { 190, 0, 0, 255 };
        draw_text_font(g_font_slot_no, "名前が正しく設定されていません。",
                       bx + 22, g_name_ui.error_y, red);
        draw_text_font(g_font_slot_no, "全角５文字以内で設定してください。",
                       bx + 22, g_name_ui.error_y + 20.0f, red);
    }
    name_ui_draw_button(g_name_ui.btn_ok, "決定", 1);
    name_ui_draw_button(g_name_ui.btn_def, "デフォルト", 0);
}

/* ---- renderer backend selection --------------------------------------
   Priority: Vulkan > OpenGL ES 3 > OpenGL ES 2 > OpenGL > software.
   The window is created with SDL_WINDOW_OPENGL so GL context attributes
   (ES profile, major 2/3) are honoured by SDL_CreateRenderer("opengles2").
   Override with SIM_RENDERER=vulkan|gles3|gles2|opengl|software (or an
   SDL_RENDER_DRIVER hint, which is forwarded to SDL's own ordering). */
static char g_renderer_label[32] = "none";

static SDL_Renderer *try_render_driver(SDL_Window *win, const char *name, const char *label) {
    SDL_GL_ResetAttributes();
    SDL_Renderer *r = SDL_CreateRenderer(win, name);
    if (r) {
        /* Present synced to vblank: without vsync Switch shows torn/partial
           frames while popups slide/fade (ghosted toolbar or text bands). */
        if (!SDL_SetRenderVSync(r, 1)) {
            SDL_SetRenderVSync(r, 0);
        }
        snprintf(g_renderer_label, sizeof(g_renderer_label), "%s", label);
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
    int prof = 0, vmaj = 0, vmin = 0;
    SDL_GL_GetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, &prof);
    SDL_GL_GetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, &vmaj);
    SDL_GL_GetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, &vmin);
    if (prof != SDL_GL_CONTEXT_PROFILE_ES || vmaj < major) {
        lune_logf("[render] %s unavailable (got %s profile=0x%x %d.%d)\n",
                label, SDL_GetRendererName(r), prof, vmaj, vmin);
        SDL_DestroyRenderer(r);
        return NULL;
    }
    snprintf(g_renderer_label, sizeof(g_renderer_label), "%s", label);
    return r;
}

static SDL_Renderer *create_best_renderer(SDL_Window *win) {
    const char *gflag = getenv("SIM_FORCE_GLES");
#ifdef __SWITCH__
    { FILE *gf = fopen("sdmc:/switch/lune_gles3.flag", "rb"); if (gf) { fclose(gf); setenv("SIM_FORCE_GLES", "1", 1); gflag = "1"; } }
#endif
    if (gflag && *gflag) return try_render_gles(win, 3, "gles3");
    const char *sim = getenv("SIM_RENDERER");
    if (sim && *sim) {
        if (!strcasecmp(sim, "vulkan")) return try_render_driver(win, "vulkan", "vulkan");
        if (!strcasecmp(sim, "gles3")) return try_render_gles(win, 3, "gles3");
        if (!strcasecmp(sim, "gles2")) return try_render_gles(win, 2, "gles2");
        if (!strcasecmp(sim, "opengl")) return try_render_driver(win, "opengl", "opengl");
        if (!strcasecmp(sim, "software")) return try_render_driver(win, "software", "software");
        SDL_GL_ResetAttributes();
        SDL_Renderer *r = SDL_CreateRenderer(win, NULL);
        if (r) snprintf(g_renderer_label, sizeof(g_renderer_label), "%s", SDL_GetRendererName(r));
        return r;
    }
    const char *sdl_drv = getenv("SDL_RENDER_DRIVER");
    if (sdl_drv && *sdl_drv) {
        SDL_GL_ResetAttributes();
        SDL_Renderer *r = SDL_CreateRenderer(win, NULL);
        if (r) {
            snprintf(g_renderer_label, sizeof(g_renderer_label), "%s", SDL_GetRendererName(r));
            return r;
        }
    }
    SDL_Renderer *r;
    if ((r = try_render_driver(win, "vulkan", "vulkan"))) return r;
    if ((r = try_render_gles(win, 3, "gles3"))) return r;
    if ((r = try_render_gles(win, 2, "gles2"))) return r;
    if ((r = try_render_driver(win, "opengl", "opengl"))) return r;
    if ((r = try_render_driver(win, "software", "software"))) return r;
    return NULL;
}

/* ---- G20/0x0008 effect layer ------------------------------------------
   mode 2 (+ tall image) = vertical scroll of the title opening art:
   args[2] is the signed start Y offset (negative), args[5] the duration in
   ms.  The image scrolls up to y=0 (content moves downwards on screen, i.e.
   "从下向上卷动") and removes itself once the duration elapses; the bg the
   script switched to underneath (title2) matches the last frame. */
static int fx_is_scroll(void) {
    const int *fa = vm_fx_args();
    return fa && fa[0] == 2;
}

static int fx_scroll_eval(Uint64 now, UiTex **out_tex, float *out_y) {
    const char *fxn = vm_fx_name();
    if (!fxn || !fxn[0] || !fx_is_scroll()) return 0;
    const int *fa = vm_fx_args();
    float dur = (fa && fa[5] > 0) ? (float)fa[5] : 1500.0f;
    if (strcmp(fxn, g_fx_shown) != 0) {
        snprintf(g_fx_shown, sizeof(g_fx_shown), "%s", fxn);
        g_fx_t0 = now;
    }
    float el = (float)(now - g_fx_t0);
    if (el >= dur) {
        vm_fx_end();
        g_fx_shown[0] = 0;
        return 0;
    }
    UiTex *ft = ui_tex_get(g_ren, fxn, 0);
    if (!ft || !ft->tex) return 0;
    float p = el / dur;
    if (p < 0) p = 0;
    if (p > 1) p = 1;
    float sh = (float)ft->h * ((float)WIN_W / (float)ft->w);
    float y0 = (float)(int16_t)(fa[2] & 0xffff);
    if (y0 > 0) y0 = 0;
    if (y0 < -(sh - (float)WIN_H)) y0 = -(sh - (float)WIN_H);
    if (out_tex) *out_tex = ft;
    if (out_y) *out_y = y0 * (1.0f - p);
    return 1;
}

/* Drawn topmost (above menu/logo/dialog) so the title UI only becomes
   visible when the scroll finishes, as in the original. */
static void draw_fx_scroll_top(Uint64 now) {
    UiTex *ft = NULL;
    float y = 0;
    if (!fx_scroll_eval(now, &ft, &y) || !ft || !ft->tex) return;
    float sh = (float)ft->h * ((float)WIN_W / (float)ft->w);
    SDL_SetTextureAlphaMod(ft->tex, 255);
    SDL_SetTextureBlendMode(ft->tex, SDL_BLENDMODE_BLEND);
    SDL_FRect dst = { 0.0f, y, (float)WIN_W, sh };
    SDL_RenderTexture(g_ren, ft->tex, NULL, &dst);
}

static int argv0_has_debug_tag(const char *a0) {
    if (!a0) return 0;
    const char *b = a0;
    for (const char *p = a0; *p; p++)
        if (*p == '/' || *p == '\\') b = p + 1;
    for (const char *p = b; p[0]; p++) {
        const char *q = p, *d = "debug";
        while (*q && *d) {
            char c = *q;
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            if (c != *d) break;
            q++; d++;
        }
        if (!*d) return 1;
    }
    return 0;
}

int main(int argc, char **argv) {
#ifdef __SWITCH__
    /* NRO 文件名后缀选择诊断开关：lune-debug.nro / lune_debug.nro 输出完整
       调试日志（nxlink stderr + trace）；普通 lune.nro 为干净版，仅保留错误。 */
    {
        int dbg = argv0_has_debug_tag(argc > 0 ? argv[0] : NULL);
        const char *ev = getenv("VN_DEBUG");
        if (ev && *ev && atoi(ev)) dbg = 1;
        setenv("VN_DEBUG", dbg ? "1" : "0", 1);
        if (dbg) { setenv("SIM_DEBUG", "1", 1); setenv("SIM_TRACE", "1", 1); }
        else { unsetenv("SIM_DEBUG"); unsetenv("SIM_TRACE"); }
    }
    Result rRomfs = romfsInit();
    g_vn_romfs_ok = R_SUCCEEDED(rRomfs) ? 1 : 0;
    if (R_FAILED(rRomfs))
        lune_logf("[nx] romfsInit failed: 0x%08x\n", rRomfs);
#endif
    {
        static char *nargv[8];
        int nn = 0;
        if (argc > 0) nargv[nn++] = argv[0];
        for (int ai = 1; ai < argc && nn < 7; ai++) {
            if (strncmp(argv[ai], "--renderer=", 11) == 0) {
                setenv("SIM_RENDERER", argv[ai] + 11, 1);
                lune_logf("[nx] --renderer=%s\n", argv[ai] + 11);
                continue;
            }
            nargv[nn++] = argv[ai];
        }
        nargv[nn] = NULL;
        argc = nn;
        argv = nargv;
    }
    char resolved_pac[1200];
    const char *pac = argc > 1 ? argv[1] : "srp.pac";
    {
        struct stat pst;
        if (stat(pac, &pst) == 0 && S_ISDIR(pst.st_mode)) {
            static const char *const cands[] = { "GameData/srp.pac", "srp.pac", "game/srp.pac" };
            for (size_t i = 0; i < sizeof(cands) / sizeof(cands[0]); i++) {
                snprintf(resolved_pac, sizeof(resolved_pac), "%s/%s", pac, cands[i]);
                if (stat(resolved_pac, &pst) == 0 && S_ISREG(pst.st_mode)) { pac = resolved_pac; break; }
            }
        }
    }
#ifdef __SWITCH__
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
#endif
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        return 1;
    }
    dbg_init();
#ifdef __SWITCH__
    lune_logf("[nx] lune build 2026-12-23-title-scroll sdl=%s\n", SDL_GetRevision());
#endif
    int win_w = WIN_W, win_h = WIN_H;
#ifdef __SWITCH__
    switch_native_size(&win_w, &win_h);
    lune_logf("[nx] Switch native window %dx%d (operation mode=%d)\n",
            win_w, win_h, (int)appletGetOperationMode());
#endif
    /* OPENGL flag is required for SDL's opengles2 renderer to honour the
       ES profile / major-version attributes (GLES3 vs GLES2).  Video
       drivers without GL support (e.g. dummy) refuse that flag, so fall
       back to a plain window where Vulkan/software can still be used. */
    SDL_Window *win = SDL_CreateWindow("Meikoku Gakuen - Tmr-Hiro ADV simulator",
                                       win_w, win_h, SDL_WINDOW_RESIZABLE | SDL_WINDOW_OPENGL);
    if (!win) {
        SDL_ClearError();
        win = SDL_CreateWindow("Meikoku Gakuen - Tmr-Hiro ADV simulator",
                               win_w, win_h, SDL_WINDOW_RESIZABLE);
    }
    if (!win) { fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError()); return 1; }
    g_win = win;
    g_ren = create_best_renderer(win);
    if (!g_ren) { fprintf(stderr, "SDL_CreateRenderer: %s\n", SDL_GetError()); return 1; }
    {
        int vs = -1;
        SDL_GetRenderVSync(g_ren, &vs);
        lune_logf("[render] backend=%s (%s) vsync=%d\n", g_renderer_label, SDL_GetRendererName(g_ren), vs);
    }
    SDL_SetRenderDrawBlendMode(g_ren, SDL_BLENDMODE_BLEND);
    SDL_SetRenderLogicalPresentation(g_ren, WIN_W, WIN_H, SDL_LOGICAL_PRESENTATION_LETTERBOX);
    g_frame_tex = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_ARGB8888,
                                    SDL_TEXTUREACCESS_TARGET, WIN_W, WIN_H);
    if (!g_frame_tex) { fprintf(stderr, "frame target failed\n"); return 1; }
    if (!TTF_Init()) return 1;
    patch_init(pac);
    char cfg_src[1200];
    if (!patch_config_source(cfg_src, sizeof(cfg_src)))
        snprintf(cfg_src, sizeof(cfg_src), "%s", pac);
    if (getenv("SIM_TRACE"))
        lune_logf("[patch] config source: %s\n", cfg_src);
    if (!cfg_init(cfg_src)) { fprintf(stderr, "config trailer not found in %s\n", cfg_src); return 1; }
    load_system_cfg();
    load_menu_cfg();
    init_save_dir(pac);
    settings_load();
    audio_apply_user_volumes();
    display_apply();
    load_bar_buttons();
    load_side_buttons();
    load_persistent_buttons();
    load_mapmenu_cfg();
    if (!load_fonts()) { fprintf(stderr, "no CJK font\n"); return 1; }
    if (!vm_init(pac)) { fprintf(stderr, "vm_init failed\n"); return 1; }
    sysdata_load();
    if (sysdata_display_authoritative()) {
        sysdata_apply_display();
        display_apply();
    } else {
        sysdata_sync_display();
    }
    sync_user_cfg();
    { const char *sw = getenv("SIM_WIN_STYLE"); if (sw && *sw) vm_set_win_style(atoi(sw)); }
    vm_set_info_cb(push_toast);
    vm_set_capture_cb(on_vm_capture);
    vm_set_internal_load_cb(on_internal_load);
    vm_set_asset_size_cb(asset_size_cb);
    audio_init(pac);
    vm_set_sound_cb(audio_on_sound);
    vm_set_sys_cb(on_sys_action);
    vm_set_trace_cb(dbg_trace);
    parse_inject(getenv("SIM_INPUT"));
    const char *entry = argc > 2 ? argv[2] : "start";
    if (!vm_set_entry(entry)) { fprintf(stderr, "no entry\n"); return 1; }

    Event ev;
    memset(&ev, 0, sizeof(ev));
    int have = 0;
    int sel = 0;
    int running = 1;
    int auto_mode = getenv("SIM_AUTO") ? 1 : 0;
    int skip_mode = getenv("SIM_SKIP") && atoi(getenv("SIM_SKIP")) ? 1 : 0;
    parse_sim_choices(getenv("SIM_CHOICES"));
    settings_recalc_auto();
    Uint64 ev_time = 0;
    int want_advance = 0;
    int want_choice = -1;
    int want_menu = -1;

    while (running) {
#ifdef __SWITCH__
        switch_pump_touch();
        switch_sync_window_size();
        sw_pad_poll();
        {
            static int last_ww = -1, last_wh = -1, last_ow = -1, last_oh = -1;
            int ww = 0, wh = 0, ow = 0, oh = 0;
            float rsx = 0, rsy = 0;
            if (g_win) SDL_GetWindowSize(g_win, &ww, &wh);
            if (g_ren) {
                SDL_GetCurrentRenderOutputSize(g_ren, &ow, &oh);
                SDL_GetRenderScale(g_ren, &rsx, &rsy);
            }
            if (ww != last_ww || wh != last_wh || ow != last_ow || oh != last_oh) {
                last_ww = ww; last_wh = wh; last_ow = ow; last_oh = oh;
                lune_logf("[nx] win=%dx%d out=%dx%d scale=%.2f,%.2f\n", ww, wh, ow, oh, rsx, rsy);
            }
        }
#endif
        SDL_Event e;
        {   /* test hook: SIM_LOAD_SLOT=N loads savedata.00N through the real
               load_slot() path right after startup (used to branch from the
               keepsake save slots without driving the LOAD UI). */
            static int sim_load_done = 0;
            const char *sls = getenv("SIM_LOAD_SLOT");
            if (!sim_load_done && sls && *sls) {
                sim_load_done = 1;
                int sl = atoi(sls);
                if (load_slot(sl, &ev, &have, &sel, &auto_mode, &skip_mode,
                              &ev_time, SDL_GetTicks())) {
                    if (getenv("SIM_SKIP") && atoi(getenv("SIM_SKIP")))
                        skip_mode = 1;
                    if (getenv("SIM_TRACE"))
                        lune_logf("[sim] auto-loaded slot=%d have=%d ev=%d\n",
                                sl, have, (int)ev.type);
                }
            }
        }
        g_ui_ev = &ev; g_ui_have = have;
        ui_tex_frame_tick();
        shake_tick(SDL_GetTicks());
        if (have && ev.type == EV_MOVIE) {
            movie_play_modal(ev.movie);
            have = 0; sel = 0;
        }
        if (have && ev.type == EV_NAME && !g_name_ui.open) {
            const char *sn = getenv("SIM_NAME");
            if (sn && *sn) name_ui_apply_sim(sn, ev.name_mode, &have);
            else name_ui_open(ev.name_mode);
        }
        if (have && ev.type == EV_INHERIT_LOAD && !g_inh_load_open) {
            if (inherit_load_prepare() <= 0) {
                if (getenv("SIM_TRACE"))
                    lune_logf("[inherit] no previous inheritdata found; skipping\n");
                vm_inherit_load_resolve(-1);
                have = 0; sel = 0;
            } else {
                const char *sih = getenv("SIM_INHERIT_SLOT");
                if (sih && *sih) {
                    int want = atoi(sih), pick = -1;
                    for (int i = 0; i < g_inh_load_n; i++)
                        if (g_inh_load[i].slot == want) { pick = i; break; }
                    if (pick < 0 && want >= 0 && want < g_inh_load_n) pick = want;
                    int slot = pick >= 0 ? g_inh_load[pick].slot : -1;
                    if (pick >= 0 && inherit_load_apply_slot(pick))
                        push_toast("inherit data loaded");
                    else slot = -1;
                    vm_inherit_load_resolve(slot);
                    have = 0; sel = 0;
                } else {
                    g_inh_load_open = 1;
                    sel = 0;
                    if (getenv("SIM_TRACE"))
                        lune_logf("[inherit] load UI open (%d files)\n", g_inh_load_n);
                }
            }
        }
        if (g_inj_n) inject_pump(SDL_GetTicks());
        {
            static int sim_close_done = 0;
            const char *sca = getenv("SIM_WIN_CLOSE_AT");
            if (!sim_close_done && sca && *sca &&
                SDL_GetTicks() >= (Uint64)strtoull(sca, NULL, 10)) {
                sim_close_done = 1;
                SDL_Event qe;
                SDL_zero(qe);
                qe.type = SDL_EVENT_QUIT;
                SDL_PushEvent(&qe);
            }
        }
        charaview_open_sync();
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_EVENT_MOUSE_MOTION || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                e.type == SDL_EVENT_MOUSE_BUTTON_UP || e.type == SDL_EVENT_MOUSE_WHEEL)
                event_to_logical(&e);
            if (g_name_ui.open) {
                if (e.type == SDL_EVENT_QUIT) { running = 0; continue; }
                name_ui_event(&e, &have);
                continue;
            }
            if (g_load_trans_active) {
                Uint64 tt = SDL_GetTicks();
                if (tt < g_load_trans_t0 + (Uint64)LTRANS_TOTAL_MS) continue;
                g_load_trans_active = 0;
            }
            /* G20/0008 title scroll covers the title menu: left click skips
               the opening scroll, other input is ignored until it finishes. */
            if (fx_is_scroll()) {
                if (e.type == SDL_EVENT_QUIT) running = 0;
                else if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN &&
                         e.button.button == SDL_BUTTON_LEFT) {
                    vm_fx_end();
                    g_fx_shown[0] = 0;
                }
                continue;
            }
            if (!g_confirm_kind && (vm_charaview_active() || g_cv_open)) { charaview_event(&e); continue; }
            switch (e.type) {
            case SDL_EVENT_KEY_DOWN:
                dbg_input("KEY   %-10s DOWN%s", SDL_GetKeyName(e.key.key), e.key.repeat ? " (rep)" : "");
                break;
            case SDL_EVENT_KEY_UP:
                dbg_input("KEY   %-10s UP", SDL_GetKeyName(e.key.key));
                break;
            case SDL_EVENT_MOUSE_MOTION:
                g_mouse_x = e.motion.x;
                g_mouse_y = e.motion.y;
                break;
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
                g_mouse_x = e.button.x; g_mouse_y = e.button.y;
                g_mouse_down = 1;
                dbg_input("MOUSE %-6s DOWN @ (%.0f, %.0f)", mouse_btn_name(e.button.button), e.button.x, e.button.y);
                dbg_click(e.button.x, e.button.y, e.button.button);
                break;
            case SDL_EVENT_MOUSE_BUTTON_UP:
                g_mouse_x = e.button.x; g_mouse_y = e.button.y;
                g_mouse_down = 0;
                g_side_pressed = 0;
                dbg_input("MOUSE %-6s UP   @ (%.0f, %.0f)", mouse_btn_name(e.button.button), e.button.x, e.button.y);
                if (g_ptb_press >= 0) {
                    int pi = g_ptb_press;
                    g_ptb_press = -1;
                    if (e.button.button == SDL_BUTTON_LEFT &&
                        ptb_hit(e.button.x, e.button.y) == pi &&
                        ext_twb_allowed(&ev, have)) {
                        twb_action(g_ptb_btns[pi].action, &ev, &have, &sel,
                                   &auto_mode, &skip_mode, &ev_time, SDL_GetTicks());
                    }
                    break;
                }
                if (g_top_in_strip) {
                    int pi = g_top_press;
                    g_top_press = -1;
                    g_top_in_strip = 0;
                    if (e.button.button == SDL_BUTTON_LEFT && pi >= 0 &&
                        top_hover_hit(e.button.x, e.button.y) == pi &&
                        e.button.y < (float)g_top_h && ext_twb_allowed(&ev, have)) {
                        twb_action(g_top_btns[pi].action, &ev, &have, &sel,
                                   &auto_mode, &skip_mode, &ev_time, SDL_GetTicks());
                    }
                    break;
                }
                if (g_hud_press >= 0) {
                    if (e.button.button == SDL_BUTTON_LEFT &&
                        hud_button_hit(e.button.x, e.button.y, &ev, have) == g_hud_press) {
                        const char *sc = (g_hud_press == 0) ? "miniscenario2"
                                                            : "miniscenario3";
                        /* exe saves the internal snapshot before running the
                           sub-scene: 996 = UseItem (miniscenario2),
                           995 = status (miniscenario3); 997 reserved. */
                        save_internal_snapshot(g_hud_press == 0 ? 996 : 995, &ev);
                        if (vm_call_script(sc)) {
                            if (g_hud_press == 1 && have && ev.type == EV_WAIT) {
                                g_stat_ret.valid = 1;
                                g_stat_ret.ev = ev;
                                g_stat_ret.have = have;
                                {
                                    Uint64 tn = SDL_GetTicks();
                                    g_stat_ret.wait_remain = (g_wait_until > tn) ? (g_wait_until - tn) : 0;
                                }
                            } else {
                                g_stat_ret.valid = 0;
                            }
                            have = 0; sel = 0; skip_mode = 0; want_advance = 0;
                            g_um_hover = -1; g_menu_press = -1; g_choice_press = -1;
                        }
                    }
                    g_hud_press = -1;
                    break;
                }
                if (g_mmb_press >= 0) {
                    if (e.button.button == SDL_BUTTON_LEFT) {
                        int ok = mapmenu_title_active(&ev, have) &&
                                 e.button.y < (float)g_mmb_h;
                        int mi = ok ? mapmenu_hit(e.button.x, e.button.y) : -1;
                        if (mi == g_mmb_press)
                            mapmenu_activate(g_mmb_btns[mi].action);
                    }
                    g_mmb_press = -1;
                    break;
                }
                if (have && ev.type == EV_CHOICE && g_choice_press >= 0) {
                    for (int i = 0; i < g_n_choice_rects; i++) {
                        SDL_FRect r = g_choice_rects[i];
                        if (i == g_choice_press && e.button.x >= r.x && e.button.x <= r.x + r.w &&
                            e.button.y >= r.y && e.button.y <= r.y + r.h)
                            want_choice = i;
                    }
                    g_choice_press = -1;
                }
                if (have && ev.type == EV_MENU && g_menu_press >= 0) {
                    if (e.button.button == SDL_BUTTON_LEFT &&
                        menu_hit(e.button.x, e.button.y) == g_menu_press)
                        want_menu = g_menu_press;
                    g_menu_press = -1;
                }
                break;
            case SDL_EVENT_MOUSE_WHEEL:
                g_mouse_x = e.wheel.mouse_x; g_mouse_y = e.wheel.mouse_y;
                dbg_input("WHEEL %+.1f @ (%.0f, %.0f)", (double)e.wheel.y, e.wheel.mouse_x, e.wheel.mouse_y);
                if (!g_sl_open && !g_log_open && !g_sys_open && !extra_ui_active() && have &&
                    !g_before_title && !title_menu_state(&ev, have) &&
                    (ev.type == EV_TEXT || ev.type == EV_WAIT)) {
                    if (g_set_bwheel == 0 && e.wheel.y > 0) { g_log_open = 1; g_log_page = 0; }
                    else if (g_set_bwheel != 0 && e.wheel.y > 0) {
                        /* scene rewind: open backlog so the player can step
                           back through the scene history */
                        g_log_open = 1; g_log_page = 0;
                    }
                }
                break;
            case SDL_EVENT_QUIT:
                dbg_input("WINDOW QUIT");
                break;
            default:
                break;
            }
            if (e.type == SDL_EVENT_QUIT) {
                if (!g_confirm_kind) confirm_open(1);
                continue;
            }
            if (e.type == SDL_EVENT_KEY_DOWN) {
                SDL_Keycode k = e.key.key;
                if (g_confirm_kind) {
                    if (k == SDLK_ESCAPE) confirm_no();
                    continue;
                }
                if (g_sl_open) {
                    int cols = 2, rows = 5;
                    if (g_sl_del_dialog) {
                        if (k == SDLK_ESCAPE) { g_sl_del_dialog = 0; g_sl_del_id = 0; }
                        continue;
                    }
                    if (k == SDLK_ESCAPE) {
                        if (g_sl_del_armed) g_sl_del_armed = 0;
                        else slot_ui_close();
                        continue;
                    }
                    if (g_sl_closing || g_sl_alpha < 0.75f) continue;
                    if (k == SDLK_UP) { if (g_sl_cursor >= cols) g_sl_cursor -= cols; continue; }
                    if (k == SDLK_DOWN) { if (g_sl_cursor + cols < cols * rows) g_sl_cursor += cols; else if (g_sl_cursor + cols < 10) g_sl_cursor += cols; continue; }
                    if (k == SDLK_LEFT) { if (g_sl_cursor % cols > 0) g_sl_cursor--; continue; }
                    if (k == SDLK_RIGHT) { if ((g_sl_cursor % cols) + 1 < cols && g_sl_cursor + 1 < 10) g_sl_cursor++; continue; }
                    if (k == SDLK_PAGEUP) { g_sl_auto = 0; if (g_sl_page > 0) g_sl_page--; g_sl_cursor = 0; slots_reload(); continue; }
                    if (k == SDLK_PAGEDOWN) { g_sl_auto = 0; if (g_sl_page + 1 < 10) g_sl_page++; g_sl_cursor = 0; slots_reload(); continue; }
                    if (k == SDLK_DELETE || k == SDLK_BACKSPACE) { slot_delete_ask(g_sl_cursor); continue; }
                    if (k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_SPACE) {
                        slot_ui_activate(g_sl_cursor, &ev, &have, &sel, &auto_mode, &skip_mode, &ev_time);
                        continue;
                    }
                    continue;
                }
                if (g_sys_open) {
                    if (k == SDLK_ESCAPE || k == SDLK_S) { g_sys_open = 0; continue; }
                    if (k == SDLK_UP) { g_sys_page--; if (g_sys_page < 1) g_sys_page = g_sys_max; continue; }
                    if (k == SDLK_DOWN) { g_sys_page++; if (g_sys_page > g_sys_max) g_sys_page = 1; continue; }
                    continue;
                }
                if (g_log_open) {
                    int mp = log_max_page();
                    if (k == SDLK_ESCAPE || k == SDLK_L || k == SDLK_BACKSPACE) { g_log_open = 0; continue; }
                    if (k == SDLK_UP || k == SDLK_PAGEUP) { if (g_log_page < mp) g_log_page++; continue; }
                    if (k == SDLK_DOWN || k == SDLK_PAGEDOWN) { if (g_log_page > 0) g_log_page--; continue; }
                    if (k == SDLK_HOME) { g_log_page = mp; continue; }
                    if (k == SDLK_END) { g_log_page = 0; continue; }
                    continue;
                }
                if (vm_gallery_active() && g_gal_view) {
                    if (k == SDLK_ESCAPE) g_gal_view = 0;
                    else if (k == SDLK_RIGHT || k == SDLK_SPACE) {
                        if (gal_view_variant_count() > 1) g_gal_view_variant++;
                        else g_gal_view = 0;
                    } else if (k == SDLK_LEFT && g_gal_view_variant > 0) g_gal_view_variant--;
                    continue;
                }
                if (k == SDLK_L) {
                    if (!ext_twb_allowed(&ev, have)) continue;
                    g_log_open = 1; g_log_page = 0; continue;
                }
                if (have && ev.type == EV_INHERIT_LOAD) {
                    if (k == SDLK_ESCAPE) {
                        vm_inherit_load_resolve(-1);
                        g_inh_load_open = 0;
                        have = 0; sel = 0;
                    } else if (k == SDLK_LEFT) { if (sel % 5 > 0) sel--; }
                    else if (k == SDLK_RIGHT) { if (sel % 5 < 4 && sel + 1 < g_inh_load_n) sel++; }
                    else if (k == SDLK_UP) { if (sel >= 5) sel -= 5; }
                    else if (k == SDLK_DOWN) { if (sel + 5 < g_inh_load_n) sel += 5; }
                    else if (k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_SPACE) {
                        if (sel >= 0 && sel < g_inh_load_n && inherit_load_apply_slot(sel)) {
                            push_toast("inherit data loaded");
                            vm_inherit_load_resolve(g_inh_load[sel].slot);
                        } else {
                            vm_inherit_load_resolve(-1);
                        }
                        g_inh_load_open = 0;
                        have = 0; sel = 0;
                    }
                    continue;
                }
                if (have && ev.type == EV_INHERIT) {
                    if (k == SDLK_ESCAPE) {
                        vm_inherit_resolve(-1);
                        have = 0; sel = 0;
                    } else if (k == SDLK_LEFT) { if (sel % 5 > 0) sel--; }
                    else if (k == SDLK_RIGHT) { if (sel % 5 < 4) sel++; }
                    else if (k == SDLK_UP) { if (sel >= 5) sel -= 5; }
                    else if (k == SDLK_DOWN) { if (sel < 5) sel += 5; }
                    else if (k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_SPACE) {
                        char sm[240] = "";
                        save_summary_text(&ev, sm, sizeof(sm));
                        if (commit_inherit_slot(sel, sm)) push_toast("inheritedata save ok");
                        else push_toast("inheritedata save failed");
                        vm_inherit_resolve(sel);
                        have = 0; sel = 0;
                    }
                    continue;
                }
                if (have && ev.type == EV_STATUS) {
                    /* status overlay: ESC dismisses, other keys ignored */
                    if (k == SDLK_ESCAPE) status_overlay_dismiss(&ev, &have, &sel);
                    continue;
                }
                if (g_text_hidden) {
                    if (k == SDLK_SPACE || k == SDLK_RETURN || k == SDLK_KP_ENTER || k == SDLK_ESCAPE) {
                        g_text_hidden = 0; continue;
                    }
                }
                if (k == SDLK_S) {
                    if (!extra_ui_active()) system_menu_open(0);
                    continue;
                }
                if (k == SDLK_ESCAPE) running = 0;
                else if (k == SDLK_A) { auto_mode = !auto_mode; if (auto_mode) skip_mode = 0; }
                else if (k == SDLK_UP && have && ev.type == EV_CHOICE && sel > 0) sel--;
                else if (k == SDLK_DOWN && have && ev.type == EV_CHOICE && sel + 1 < ev.nopts) sel++;
                else if (k == SDLK_SPACE || k == SDLK_RETURN || k == SDLK_KP_ENTER) {
                    if (have && ev.type == EV_TEXT) {
                        if (!g_txt_done) g_txt_force_full = 1;
                        else want_advance = 1;
                    }
                    else if (have && ev.type == EV_CHOICE) want_choice = sel;
                    else if (have && ev.type == EV_MENU) want_menu = sel;
                    else if (have && ev.type == EV_WAIT && g_before_title) want_advance = 1;
                }
            }
            if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
                float mx = e.button.x, my = e.button.y;
                if (g_confirm_kind) {
                    if (e.button.button == SDL_BUTTON_LEFT) {
                        int hit = confirm_hit(mx, my);
                        if (hit == 0) { g_confirm_press = 0; confirm_yes(); }
                        else if (hit == 1) { g_confirm_press = 1; confirm_no(); }
                    } else if (e.button.button == SDL_BUTTON_RIGHT) {
                        confirm_no();
                    }
                    continue;
                }
                if (g_sl_open) {
                    if (e.button.button == SDL_BUTTON_RIGHT) {
                        if (g_sl_del_dialog) { g_sl_del_dialog = 0; g_sl_del_id = 0; }
                        else if (g_sl_del_armed) g_sl_del_armed = 0;
                        else slot_ui_close();
                        continue;
                    }
                    if (g_sl_closing || g_sl_alpha < 0.75f) continue;
                    slot_ui_click(mx, my, &ev, &have, &sel, &auto_mode, &skip_mode, &ev_time);
                    continue;
                }
                if (g_sys_open) { system_click(mx, my); continue; }
                if (g_log_open) {
                    if (e.button.button == SDL_BUTTON_RIGHT) { g_log_open = 0; continue; }
                    int rx = cfg_int("BACKLOG", "BACKLOG_RETURN_POS", 915);
                    /* BACKLOG_RETURN_POS=x,y,?,...,w,h: accept the configured
                       anchor plus a reasonable hit box */
                    if (in_rect(mx, my, rx, 653, 170, 56) || my > 645) { g_log_open = 0; continue; }
                    continue;
                }
                if (g_text_hidden) { g_text_hidden = 0; continue; }
                if (vm_dummy_block()) continue; /* transparent blocking layer */
                if (have && ev.type == EV_INHERIT_LOAD) {
                    if (e.button.button == SDL_BUTTON_RIGHT) {
                        vm_inherit_load_resolve(-1);
                        g_inh_load_open = 0;
                        have = 0; sel = 0;
                    } else if (e.button.button == SDL_BUTTON_LEFT) {
                        int si = inherit_slot_at(mx, my);
                        if (si >= 0 && si < g_inh_load_n) {
                            if (inherit_load_apply_slot(si)) {
                                push_toast("inherit data loaded");
                                vm_inherit_load_resolve(g_inh_load[si].slot);
                            } else {
                                vm_inherit_load_resolve(-1);
                            }
                            g_inh_load_open = 0;
                            have = 0; sel = 0;
                        }
                    }
                    continue;
                }
                if (have && ev.type == EV_INHERIT) {
                    if (e.button.button == SDL_BUTTON_RIGHT) {
                        vm_inherit_resolve(-1);
                        have = 0; sel = 0;
                    } else if (e.button.button == SDL_BUTTON_LEFT) {
                        int si = inherit_slot_at(mx, my);
                        if (si >= 0) {
                            char sm[240] = "";
                            save_summary_text(&ev, sm, sizeof(sm));
                            int ok = commit_inherit_slot(si, sm);
                            push_toast(ok ? "inheritedata save ok" : "inheritedata save failed");
                            vm_inherit_resolve(si);
                            have = 0; sel = 0;
                        }
                    }
                    continue;
                }
                if (have && ev.type == EV_STATUS) {
                    /* status (侵食度) overlay is modal: only right-click
                       dismisses it, left clicks are swallowed */
                    if (e.button.button == SDL_BUTTON_RIGHT) {
                        want_advance = 0;
                        status_overlay_dismiss(&ev, &have, &sel);
                    }
                    continue;
                }
                if (vm_gallery_active()) {
                    if (getenv("SIM_TRACE")) lune_logf("[gallery] mouse btn=%d at %.0f,%.0f view=%d\n", e.button.button, mx, my, g_gal_view);
                    if (g_gal_view) {
                        if (e.button.button == SDL_BUTTON_RIGHT) g_gal_view = 0;
                        else if (e.button.button == SDL_BUTTON_LEFT) {
                            if (gal_view_variant_count() > 1) g_gal_view_variant++;
                            else g_gal_view = 0;
                        }
                        continue;
                    }
                    if (e.button.button == SDL_BUTTON_LEFT && gal_music_click(mx, my))
                        continue;
                    if (e.button.button == SDL_BUTTON_LEFT &&
                        (gal_open_at(mx, my) || vm_gallery_click(mx, my))) {
                        have = 0; want_advance = 0;
                        const char *gs = vm_gallery_take_scene();
                        if (gs && gs[0]) {
                            if (vm_call_script(gs))
                                ev_time = SDL_GetTicks();
                            else
                                push_toast("Scene not found");
                        }
                    }
                    continue;
                }
                /* S_RCLICK assignment: SYSTEM / hide window / skip / auto */
                if (e.button.button == SDL_BUTTON_RIGHT && have && !g_before_title &&
                    (ev.type == EV_TEXT || ev.type == EV_WAIT) &&
                    !g_side_open && !title_menu_state(&ev, have) &&
                    !extra_ui_active()) {
                    int rc = g_set_rclick;
                    if (rc == 1) system_menu_open(0);
                    else if (rc == 2) g_text_hidden = 1;
                    else if (rc == 3) { skip_mode = !skip_mode; if (skip_mode) auto_mode = 0; ev_time = SDL_GetTicks(); }
                    else if (rc == 4) { auto_mode = !auto_mode; if (auto_mode) skip_mode = 0; ev_time = SDL_GetTicks(); }
                    continue;
                }
                /* title top [MAPMENU] bar: consume clicks inside the top strip */
                if (e.button.button == SDL_BUTTON_LEFT && my < (float)g_mmb_h &&
                    mapmenu_title_active(&ev, have)) {
                    g_mmb_press = mapmenu_hit(mx, my);
                    continue;
                }
                int ui_handled = 0;
                if (e.button.button == SDL_BUTTON_LEFT && g_ptb_n > 0 &&
                    ext_twb_allowed(&ev, have)) {
                    int pi = ptb_hit(mx, my);
                    if (pi >= 0) { g_ptb_press = pi; ui_handled = 1; }
                }
                if (!ui_handled && e.button.button == SDL_BUTTON_LEFT && g_top_n > 0 &&
                    ext_twb_allowed(&ev, have) && my < (float)g_top_h) {
                    g_top_press = top_hover_hit(mx, my);
                    g_top_in_strip = 1;
                    ui_handled = 1;
                }
                if (!ui_handled && e.button.button == SDL_BUTTON_LEFT && !g_side_open &&
                    !extra_ui_active()) {
                    int hw = hud_button_hit(mx, my, &ev, have);
                    if (hw >= 0) { g_hud_press = hw; ui_handled = 1; }
                }
                if (ui_handled) {
                    /* HUD UseItem/status pressed; trigger on release */
                } else if (g_side_open && !extra_ui_active() && mx >= (float)g_side_gx) {
                    if (e.button.button == SDL_BUTTON_RIGHT) { side_menu_close_immediate(); continue; }
                    g_side_hover = side_menu_hit(mx, my);
                    g_side_pressed = 1;
                    side_menu_click();
                    ui_handled = 1;
                } else if (ext_twb_allowed(&ev, have) &&
                           (ev.type == EV_TEXT || ev.type == EV_CHOICE ||
                            ev.type == EV_MENU || ev.type == EV_WAIT)) {
                    for (int bi = 0; bi < g_bar_n; bi++) {
                        BarBtn *b = &g_bar_btns[bi];
                        if (!ui_action_visible(b->action)) continue;
                        float by = (float)b->y + g_bottom_off;
                        if (mx >= b->x && mx <= b->x + b->w &&
                            my >= by && my <= by + b->h) {
                            ui_action(b->action, &ev, &have, &sel, &auto_mode,
                                      &skip_mode, &ev_time, SDL_GetTicks());
                            ui_handled = 1;
                            break;
                        }
                    }
                }
                if (ui_handled) {
                    /* handled by configured TWB button */
                } else if (have && ev.type == EV_TEXT) {
                    skip_mode = 0;
                    if (!g_txt_done) g_txt_force_full = 1;
                    else want_advance = 1;
                }
                else if (have && ev.type == EV_WAIT && e.button.button == SDL_BUTTON_LEFT &&
                         g_before_title) {
                    /* Startup info/attention/logo/brand screens: the official
                       exe lets a left click pass the remaining wait early. */
                    want_advance = 1;
                }
                else if (have && ev.type == EV_CHOICE) {
                    for (int i = 0; i < g_n_choice_rects; i++) {
                        SDL_FRect r = g_choice_rects[i];
                        if (mx >= r.x && mx <= r.x + r.w && my >= r.y && my <= r.y + r.h)
                            g_choice_press = i;
                    }
                } else if (have && ev.type == EV_MENU) {
                    if (e.button.button == SDL_BUTTON_RIGHT) {
                        /* right-click cancels the script menu via the
                           G10/0x34 0x3010 fallback label (item bar -> return999) */
                        g_menu_press = -1;
                        if (vm_menu_back()) {
                            have = 0; sel = 0; g_um_hover = -1; want_menu = -1;
                            ui_handled = 1;
                        }
                    } else if (e.button.button == SDL_BUTTON_LEFT) {
                        int hi = menu_hit(mx, my);
                        if (hi >= 0) g_menu_press = hi;
                    }
                }
            } else if (e.type == SDL_EVENT_MOUSE_MOTION) {
                if (g_sl_open) { slot_ui_hover(e.motion.x, e.motion.y); continue; }
                if (have && ev.type == EV_CHOICE) {
                    float mx = e.motion.x, my = e.motion.y;
                    for (int i = 0; i < g_n_choice_rects; i++) {
                        SDL_FRect r = g_choice_rects[i];
                        if (mx >= r.x && mx <= r.x + r.w && my >= r.y && my <= r.y + r.h)
                            sel = i;
                    }
                } else if (have && ev.type == EV_MENU) {
                    int hi = menu_hit(e.motion.x, e.motion.y);
                    if (hi >= 0 && hi != g_um_hover) {
                        MenuItemView it;
                        if (vm_menu_view_get(hi, &it) && it.hover_se[0])
                            audio_on_sound(SND_SE_PLAY, it.hover_se, 0);
                        g_um_hover = hi;
                    } else if (hi < 0) {
                        g_um_hover = -1;
                    }
                }
            } else if (e.type == SDL_EVENT_MOUSE_WHEEL && g_sl_open) {
                g_sl_auto = 0;
                if (e.wheel.y > 0 && g_sl_page + 1 < 10) { g_sl_page++; g_sl_cursor = 0; slots_reload(); }
                else if (e.wheel.y < 0 && g_sl_page > 0) { g_sl_page--; g_sl_cursor = 0; slots_reload(); }
            } else if (e.type == SDL_EVENT_MOUSE_WHEEL && g_log_open) {
                int mp = log_max_page();
                if (e.wheel.y > 0 && g_log_page < mp) g_log_page++;
                else if (e.wheel.y < 0 && g_log_page > 0) g_log_page--;
            }
        }

        if (g_want_exit) break;
        {
            const char *qo = getenv("SIM_QUIT_ON");
            if (qo && *qo && strcmp(vm_cur_script(), qo) == 0) {
                g_want_exit = 1;
                break;
            }
        }
        if (g_want_title) {
            g_want_title = 0;
            g_confirm_kind = 0;
            g_before_title = 1;
            g_mmb_press = -1;
            g_hud_press = -1;
            have = 0;
            sel = 0;
            skip_mode = 0;
            auto_mode = 0;
            audio_on_sound(SND_BGM_STOP, NULL, 0);
            vm_set_entry("start");
            g_shown_bg[0] = 0;
            g_bgtex = NULL;
            g_bg_kind = 0; g_trans_type = 0; g_fx_shown[0] = 0;
            g_log_n = 0; g_log_page = 0;
        }
        if (g_load_trans_active) {
            Uint64 tt = SDL_GetTicks();
            if (tt >= g_load_trans_t0 + (Uint64)LTRANS_TOTAL_MS) g_load_trans_active = 0;
            else { want_advance = 0; want_choice = -1; want_menu = -1; }
        }
        if (g_pending_action) {
            int pa = g_pending_action, ps = g_pending_slot;
            g_pending_action = 0;
            if (pa == 1) {
                if (save_slot(ps, &ev, have, sel)) {
                    slots_reload();
                    if (getenv("SIM_TRACE"))
                        lune_logf("[slotui] saved slot=%d (confirmed)\n", ps);
                }
            } else if (pa == 2 || pa == 3) {
                if (load_slot(ps, &ev, &have, &sel, &auto_mode, &skip_mode,
                              &ev_time, SDL_GetTicks())) {
                    if (g_sl_open) slot_ui_finish_close();
                    if (getenv("SIM_TRACE"))
                        lune_logf("[load] confirmed slot=%d kind=%s\n",
                                ps, pa == 3 ? "quick" : "slot");
                }
            }
        }
        {
            int wx = 0, wy = 0;
            if (vm_take_cursor_warp(&wx, &wy)) {
                g_mouse_x = (float)wx; g_mouse_y = (float)wy;
                if (g_win) {
                    float px = 0, py = 0;
                    logical_to_window(g_mouse_x, g_mouse_y, &px, &py);
                    SDL_WarpMouseInWindow(g_win, px, py);
                }
            }
        }
        Uint64 now = SDL_GetTicks();
        audio_pump();
        slot_ui_update(now);
        g_ui_ev = &ev; g_ui_have = have;
        if (title_menu_state(&ev, have)) g_before_title = 0;
        {
            /* edge menus (right side SAVE/LOAD..., bottom toolbar) work on
               every interactive screen including the map HUD (EV_WAIT);
               only title / modal / floating panels disable them */
            int ui_active = have && (ev.type == EV_TEXT || ev.type == EV_CHOICE ||
                                     ev.type == EV_MENU || ev.type == EV_WAIT) &&
                            !g_before_title &&
                            !g_text_hidden &&
                            !g_log_open && !g_sl_open && !g_sys_open && !g_confirm_kind &&
                            !title_menu_state(&ev, have) && !extra_ui_active();
            ui_groups_update(ui_active, now);
        }
        {
            static int qs_done = 0, ql_done = 0, sk_done = 0;
            const char *dv;
            if (!qs_done && (dv = getenv("SIM_QSAVE_AT")) && now >= (Uint64)strtoull(dv, NULL, 10)) {
                qs_done = 1;
                ui_action("QSAVE", &ev, &have, &sel, &auto_mode, &skip_mode, &ev_time, now);
            }
            if (!ql_done && (dv = getenv("SIM_QLOAD_AT")) && now >= (Uint64)strtoull(dv, NULL, 10)) {
                ql_done = 1;
                ui_action("QLOAD", &ev, &have, &sel, &auto_mode, &skip_mode, &ev_time, now);
            }
            if (!sk_done && (dv = getenv("SIM_SKIP_AT")) && now >= (Uint64)strtoull(dv, NULL, 10)) {
                sk_done = 1;
                ui_action("SKIP", &ev, &have, &sel, &auto_mode, &skip_mode, &ev_time, now);
            }
            static int lg_done = 0;
            if (!lg_done && (dv = getenv("SIM_BACKLOG_AT")) && now >= (Uint64)strtoull(dv, NULL, 10)) {
                lg_done = 1;
                ui_action("BACKLOG", &ev, &have, &sel, &auto_mode, &skip_mode, &ev_time, now);
            }
            static int slo_done = 0, slc_done = 0;
            const char *slo = getenv("SIM_SL_OPEN");
            if (!slo_done && slo && *slo && now >= (Uint64)strtoull(getenv("SIM_SL_OPEN_AT") ? getenv("SIM_SL_OPEN_AT") : "300", NULL, 10)) {
                slot_ui_open(atoi(slo));
                slo_done = 1;
            }
            const char *slc = getenv("SIM_SL_CLICK");
            if (!slc_done && slc && g_sl_open && now >= (Uint64)strtoull(getenv("SIM_SL_CLICK_AT") ? getenv("SIM_SL_CLICK_AT") : "500", NULL, 10)) {
                float cx = 0, cy = 0;
                if (sscanf(slc, "%f,%f", &cx, &cy) == 2)
                    slot_ui_click(cx, cy, &ev, &have, &sel, &auto_mode, &skip_mode, &ev_time);
                slc_done = 1;
            }
            static int sy_done = 0;
            const char *sc = getenv("SIM_SYS_CLICK");
            if (!sy_done && g_sys_open && sc && now >= (Uint64)strtoull(getenv("SIM_SYS_CLICK_AT") ? getenv("SIM_SYS_CLICK_AT") : "200", NULL, 10)) {
                float cx = 0, cy = 0;
                if (sscanf(sc, "%f,%f", &cx, &cy) == 2) system_click(cx, cy);
                sy_done = 1;
            }
        }
        if (have && ev.type == EV_WAIT && !g_confirm_kind && !g_load_trans_active) {
            if (want_advance || skip_mode || now >= g_wait_until) {
                want_advance = 0;
                have = 0;
            }
        }
        if (have && ev.type == EV_CHOICE && want_choice >= 0) {
            vm_choose(want_choice);
            want_choice = -1;
            have = 0;
        }
        if (have && ev.type == EV_CHOICE && g_sim_choices_i < g_sim_choices_n &&
            !g_confirm_kind && !g_load_trans_active && now - ev_time > 60) {
            int ord = g_sim_choices_i + 1;
            int ci = g_sim_choices[g_sim_choices_i++];
            if (ci < 0 || ci >= ev.nopts) ci = 0;
            {   /* SIM_CHOICE_SAVE="5=1,6=2,7=3": before picking choice #ord,
                   store the moment into save slot N (savedata.00N). */
                const char *scs = getenv("SIM_CHOICE_SAVE");
                if (scs && *scs) {
                    char sb[256];
                    snprintf(sb, sizeof(sb), "%s", scs);
                    char *svp = NULL;
                    for (char *t = strtok_r(sb, ",", &svp); t; t = strtok_r(NULL, ",", &svp)) {
                        int so = -1, ss = -1;
                        if (sscanf(t, "%d=%d", &so, &ss) == 2 && so == ord && ss >= 1) {
                            int ok = save_slot(ss, &ev, have, sel);
                            if (ok) slots_reload();
                            if (getenv("SIM_TRACE"))
                                lune_logf("[simchoice] saved slot=%d at choice#%d ok=%d\n", ss, ord, ok);
                        }
                    }
                }
            }
            if (getenv("SIM_TRACE"))
                lune_logf("[simchoice] %d/%d pick=%d (%.80s) script=%s\n",
                        g_sim_choices_i, g_sim_choices_n, ci, ev.opt_text[ci],
                        vm_cur_script());
            vm_choose(ci);
            have = 0;
        } else if (have && ev.type == EV_CHOICE && auto_mode && !g_confirm_kind &&
            !g_load_trans_active && now - ev_time > 700) {
            vm_choose(0);
            have = 0;
        }
        if (have && ev.type == EV_MENU && want_menu >= 0) {
            int mi = want_menu;
            want_menu = -1;
            MenuItemView it;
            int ok = 0;
            if (vm_menu_view_get(mi, &it) && menu_item_shown(&it)) {
                if (it.click_se[0]) audio_on_sound(SND_SE_PLAY, it.click_se, 0);
                int cs = vm_item_cap_slot();
                if (cs >= 0) on_vm_capture(cs);
                ok = vm_menu_pick(mi);
            }
            if (ok) {
                have = 0;
                sel = 0;
                g_um_hover = -1;
            }
        }
        if (have && ev.type == EV_MENU && auto_mode && !g_confirm_kind &&
            !g_load_trans_active && now - ev_time > 600) {
            int n = vm_menu_view_count();
            for (int i = 0; i < n; i++) {
                if (menu_clickable(i) && vm_menu_pick(i)) {
                    have = 0;
                    sel = 0;
                    break;
                }
            }
        }
        int do_adv = 0;
        int adv_voice_cut = 0;
        if (have && ev.type == EV_TEXT && !g_confirm_kind && !g_load_trans_active) {
            if (want_advance) { skip_mode = 0; do_adv = 1; adv_voice_cut = 1; }
            else if (skip_mode) {
                g_txt_force_full = 1;
                if (now - ev_time >= 1) { do_adv = 1; adv_voice_cut = 1; }
            }
            else if (auto_mode && g_txt_done && now - ev_time > g_auto_delay) {
                /* SYSTEM オート中のボイス再生: ウェイト waits for the voice
                   to finish; スキップ advances without waiting and cuts it. */
                if (ev.voice[0] && g_set_auto_voice_cut && audio_voice_active()) {
                    /* waiting */
                } else {
                    do_adv = 1;
                    if (ev.voice[0] && !g_set_auto_voice_cut) adv_voice_cut = 1;
                }
            }
        }
        want_advance = 0;
        if (do_adv) {
            /* SYSTEM クリックで音声を止める: advancing cuts the voice */
            if (adv_voice_cut && g_set_voice_cut) audio_on_sound(SND_VOICE_STOP, NULL, 0);
            have = 0;
        }
        if (!have) {
            want_choice = -1;
            for (;;) {
                if (!vm_next(&ev)) break;
                    have = 1;
                    ev_time = now;                sel = 0;
                    if (ev.type == EV_TEXT) text_begin(now);
                    if (ev.type == EV_TEXT)
                        dbg_logf("ev ", "EV_TEXT script=%s spk=%s voice=%s text=%s", vm_cur_script(),
                                 ev.speaker, ev.voice, ev.text);
                    else if (ev.type == EV_CHOICE || ev.type == EV_MENU)
                        dbg_logf("ev ", "EV_%s script=%s nopts=%d",
                                 ev.type == EV_CHOICE ? "CHOICE" : "MENU", vm_cur_script(), ev.nopts);
                    else if (ev.type == EV_WAIT)
                        dbg_logf("ev ", "EV_WAIT script=%s ms=%d", vm_cur_script(), ev.wait_ms);
                    if (ev.type == EV_TEXT || (ev.type == EV_CHOICE && ev.text[0])) {
                        log_push(&ev);
                        if (ev.voice[0]) { snprintf(g_last_voice, sizeof(g_last_voice), "%s", ev.voice); audio_on_sound(SND_VOICE_PLAY, ev.voice, 0); }
                        else audio_on_sound(SND_VOICE_STOP, NULL, 0);
                    if (skip_mode && ev.voice[0] && g_set_vskip)
                        skip_mode = 0;
                    if (skip_mode && ev.type == EV_TEXT && g_set_eskip &&
                        (strstr(ev.text, "射精") || strstr(ev.text, "イク"))) 
                        skip_mode = 0;
                    }
                    if (ev.type == EV_MENU || ev.type == EV_END ||
                        (ev.type == EV_CHOICE && g_set_sskip)) {
                        skip_mode = 0;
                    } else if (ev.type == EV_WAIT) {
                        Uint64 ms = (Uint64)ev.wait_ms;
                        if (getenv("SIM_NOWAIT")) ms = 0;
                        g_wait_until = now + ms;
                        if (getenv("SIM_TRACE")) lune_logf("[wait] %llums\n", (unsigned long long)ms);
                    }
                    if (getenv("SIM_SKIP") && atoi(getenv("SIM_SKIP")))
                        skip_mode = 1;   /* automation: keep skipping after menus */
                /* SIM_FAST_SKIP: consume chains of skipped EV_TEXT events in
                   a tight loop (same VM/audio/unlock side effects, no frame
                   render between lines). */
                if (ev.type == EV_TEXT && skip_mode && !g_confirm_kind &&
                    !g_load_trans_active && getenv("SIM_FAST_SKIP") &&
                    atoi(getenv("SIM_FAST_SKIP"))) {
                    if (g_set_voice_cut) audio_on_sound(SND_VOICE_STOP, NULL, 0);
                    have = 0;
                    continue;
                }
                break;
            }
        }

        /* 每帧完整清屏前重置视口/缩放/裁剪：上一帧的 UI/缩略图/文字裁剪
           状态若残留（Vulkan 渲染器尤其明显），RenderClear 只会清一部分，
           旧立绘/旧画面就会残留在新帧上。 */
        SDL_SetRenderScale(g_ren, 1.0f, 1.0f);
        SDL_SetRenderViewport(g_ren, NULL);
        SDL_SetRenderClipRect(g_ren, NULL);
        SDL_SetRenderTarget(g_ren, g_frame_tex);
        SDL_SetRenderScale(g_ren, 1.0f, 1.0f);
        SDL_SetRenderViewport(g_ren, NULL);
        SDL_SetRenderClipRect(g_ren, NULL);
        SDL_SetRenderDrawColor(g_ren, 0, 0, 0, 255);
        SDL_RenderClear(g_ren);
        draw_background();
        {
            const char *bgn = vm_bg_name();
            if (bgn && bgn[0] && strcmp(bgn, g_shown_bg) != 0) {
                int mode_full = vm_bg_mode();
                int mode = mode_full & 0xff; /* low byte = transition mode; bit8 = sepia */
                int tint = (mode_full & 0x100) ? 2 : 0;
                int new_kind = 0;
                UiTex *new_tex = NULL;
                if (strcasecmp(bgn, "bl") == 0) new_kind = 2;
                else if (strcasecmp(bgn, "wh") == 0) new_kind = 3;
                else if (bg_available(bgn, tint)) {
                    new_kind = 1;
                    if (strncmp(bgn, "fm_", 3) != 0) {
                        new_tex = capture_lookup(bgn);
                        if (!new_tex) new_tex = ui_tex_get(g_ren, bgn, tint);
                    }
                }
                if (new_kind) {
                    int prev_was = g_bg_kind;
                    UiTex *prev_tex = g_bgtex;
                    Uint64 tnow0 = SDL_GetTicks();
                    g_prev_kind = prev_was; g_prev_tex = prev_tex;
                    snprintf(g_prev_bg, sizeof(g_prev_bg), "%s", g_shown_bg);
                    int fade = 1;
                    if (prev_was == 0 || mode == 0x0000 || mode == 0x0001) fade = 0;
                    if (new_kind == 2 && mode != 0x0002 && mode != 0x0010) fade = 0;
                    if (fade) {
                        g_trans_type = 1;
                        g_trans_t0 = tnow0;
                        g_trans_dur = (new_kind == 2) ? 700 : ((mode == 0x0010) ? 1200 : 900);
                    } else {
                        g_trans_type = 0;
                    }
                    g_bg_kind = new_kind; g_bgtex = new_tex;
                    snprintf(g_shown_bg, sizeof(g_shown_bg), "%s", bgn);
                }
            }
            Uint64 tnow = SDL_GetTicks();
            if (g_trans_type && g_trans_dur > 0 && tnow - g_trans_t0 < g_trans_dur) {
                float p = (float)(tnow - g_trans_t0) / (float)g_trans_dur;
                if (p < 0) p = 0;
                if (p > 1) p = 1;
                draw_bg_named(g_prev_kind, g_prev_bg, g_prev_tex, 1.0f);
                draw_bg_named(g_bg_kind, g_shown_bg, g_bgtex, p);
            } else {
                g_trans_type = 0;
                draw_bg_named(g_bg_kind, g_shown_bg, g_bgtex, 1.0f);
            }
            /* G20/000c animated CG / background layer (drawn above static bg) */
            draw_cg_anim_layer(tnow);
            /* G20/0x0008 special effect image layer (eyecatch / title1 opening).
               The vertical-scroll variant (mode 2) is drawn topmost at the end
               of the frame so it covers the title menu until the scroll ends. */
            const char *fxn = vm_fx_name();
            if (fxn && fxn[0] && fx_is_scroll()) {
                /* handled by draw_fx_scroll_top() */
            } else if (fxn && fxn[0]) {
                if (strcmp(fxn, g_fx_shown) != 0) {
                    snprintf(g_fx_shown, sizeof(g_fx_shown), "%s", fxn);
                    g_fx_t0 = tnow;
                }
                UiTex *ft = ui_tex_get(g_ren, fxn, 0);
                if (ft && ft->tex) {
                    const int *fa = vm_fx_args();
                    /* args[5] is the effect duration in ms (title1=10000,
                       eyecatch=2000); args[0] is the mode. */
                    float dur = (fa && fa[5] > 0) ? (float)fa[5] : 1500.0f;
                    float el = (float)(tnow - g_fx_t0);
                    if (ft->h > WIN_H + 8) {
                        float p = el / dur;
                        if (p < 0) p = 0;
                        if (p > 1) p = 1;
                        float sh = (float)ft->h * ((float)WIN_W / (float)ft->w);
                        float yoff = -(sh - (float)WIN_H) * p;
                        SDL_SetTextureAlphaMod(ft->tex, 255);
                        SDL_SetTextureBlendMode(ft->tex, SDL_BLENDMODE_BLEND);
                        SDL_FRect dst = { 0, yoff, (float)WIN_W, sh };
                        SDL_RenderTexture(g_ren, ft->tex, NULL, &dst);
                    } else {
                        float fd = dur < 400.0f ? dur : 400.0f;
                        float p = el / fd;
                        if (p < 0) p = 0;
                        if (p > 1) p = 1;
                        draw_bg_layer(1, ft, p);
                    }
                }
            } else {
                g_fx_shown[0] = 0;
            }
            int cn = vm_char_count();
            if (cn > 0) {
                /* G20/0xcb: exe handler 0x42a099 picks the horizontal slot from
                   the table at ebp+0x7a11a3 (x = 640 / 340 / 940; count==2 uses
                   entries 1,2, otherwise 0,1,2).  The script fields are
                   "vy/sx/sy": vy is the vertical offset, canvas centre y =
                   vy + ch/2.  Sprite canvas top-left = (slot_x - cw*sx/2,
                   vy + ch*(1-sy)/2).  Verified against Lutris screenshots:
                   single C07a (-241,.72) centre (640, 783); two chars C08c
                   (-239,.70) at x=340 and C08b (-273,.69) at x=940. */
                float midx = (float)cfg_int("MESSAGEWINDOW", "MW_DRAW_POS_X", 0)
                           + (float)cfg_int("MESSAGEWINDOW", "MW_DRAW_WIDTH", 1280) / 2.0f;
                static const float slot_rel[3] = { 0.0f, -300.0f, 300.0f };
                int base_idx = (cn == 2) ? 1 : 0;
                for (int ci = 0; ci < cn; ci++) {
                    char nm[64];
                    float shx = shake_x(ci), shy = shake_y(ci);
                    float vy = 0, csx = 1, csy = 1;
                    vm_char_get(ci, nm, sizeof(nm), &vy, &csx, &csy);
                    if (!nm[0] || nm[0] == '-') continue; /* empty slot placeholder */
                    float sx = (csx > 0 ? csx : 1.0f);
                    float sy = (csy > 0 ? csy : 1.0f);
                    int si = base_idx + ci;
                    if (si > 2) si = 2;
                    float slot_x = midx + slot_rel[si];
                    char layers[4][64];
                    char cb[96];
                    const char *cnm = chara_clothes_name(nm, cb, sizeof(cb));
                    int nl = ui_chara_layers(cnm, layers);
                    if (nl <= 0 && cnm != nm) nl = ui_chara_layers(nm, layers);
                    if (nl > 0) {
                        float cw = 601.0f, chh = 2048.0f;
                        UiTex *first = ui_tex_get(g_ren, layers[0], 0);
                        if (first && first->tex) { cw = (float)first->cw; chh = (float)first->ch; }
                        float left = slot_x - cw * sx / 2.0f + shx;
                        float top = vy + chh * (1.0f - sy) / 2.0f + shy;
                        for (int li = 0; li < nl; li++) {
                            UiTex *lt = ui_tex_get(g_ren, layers[li], 0);
                            if (!lt || !lt->tex) continue;
                            ui_draw_scaled(lt, left + lt->px * sx, top + lt->pt * sy,
                                           lt->w * sx, lt->h * sy);
                        }
                        continue;
                    }
                    const char *base = nm;
                    if (strncmp(base, "fm_", 3) == 0) base += 3;
                    UiTex *ct = ui_tex_get(g_ren, base, 0);
                    if (ct && ct->tex) {
                        float cw = ct->cw > 0 ? (float)ct->cw : (float)ct->w;
                        float chh = ct->ch > 0 ? (float)ct->ch : (float)ct->h;
                        float left = slot_x - cw * sx / 2.0f + shx;
                        float top = vy + chh * (1.0f - sy) / 2.0f + shy;
                        ui_draw_scaled(ct, left + ct->px * sx, top + ct->pt * sy,
                                       ct->w * sx, ct->h * sy);
                    }
                }
            }
        }
        /* G20/0x006e animated sprite layers (characters, item/status UI) */
        {
            int an = vm_anim_count();
            for (int ai = 0; ai < an; ai++) {
                char anm[64];
                float shx = shake_x(ai % 10), shy = shake_y(ai % 10);
                float ax = 0, ay = 0, asx = 1.0f, asy = 1.0f;
                if (!vm_anim_get(ai, anm, sizeof(anm), &ax, &ay, &asx, &asy)) continue;
                if (asx <= 0.0001f) asx = 0.0001f;
                if (asy <= 0.0001f) asy = 0.0001f;
                float midx = (float)cfg_int("MESSAGEWINDOW", "MW_DRAW_POS_X", 0)
                           + (float)cfg_int("MESSAGEWINDOW", "MW_DRAW_WIDTH", 1280) / 2.0f;
                if (strncmp(anm, "fm_", 3) == 0) {
                    char layers[4][64];
                    char cb[96];
                    const char *cnm = chara_clothes_name(anm, cb, sizeof(cb));
                    int nl = ui_chara_layers(cnm, layers);
                    if (nl <= 0 && cnm != anm) nl = ui_chara_layers(anm, layers);
                    if (nl > 0) {
                        float cw = 601.0f, chh = 2048.0f;
                        UiTex *first = ui_tex_get(g_ren, layers[0], 0);
                        if (first && first->tex) { cw = (float)first->cw; chh = (float)first->ch; }
                        float left = midx + ax - cw * asx / 2.0f + shx;
                        float top = ay + chh * (1.0f - asy) / 2.0f + shy;
                        for (int li = 0; li < nl; li++) {
                            UiTex *lt = ui_tex_get(g_ren, layers[li], 0);
                            if (!lt || !lt->tex) continue;
                            ui_draw_scaled(lt, left + lt->px * asx, top + lt->pt * asy,
                                           lt->w * asx, lt->h * asy);
                        }
                    }
                } else {
                    UiTex *t = ui_tex_get(g_ren, anm, 0);
                    if (!t || !t->tex) continue;
                    float cw = t->cw > 0 ? (float)t->cw : (float)t->w;
                    float chh = t->ch > 0 ? (float)t->ch : (float)t->h;
                    float left = midx + ax - cw * asx / 2.0f + shx;
                    float top = ay + chh * (1.0f - asy) / 2.0f + shy;
                    ui_draw_scaled(t, left + t->px * asx, top + t->pt * asy,
                                   t->w * asx, t->h * asy);
                }
            }
        }
        {
            int hide_hud = have && (ev.type == EV_TEXT || ev.type == EV_STATUS) &&
                           !g_text_hidden && !g_log_open && !g_sl_open && !g_sys_open;
            int hide_icons = hide_hud ||
                (have && ev.type == EV_MENU && menu_has_special());
            int hide_time = have && ev.type == EV_STATUS;
            draw_vm_overlays(hide_hud, hide_icons, hide_time);
        }
        g_mmb_visible = mapmenu_title_active(&ev, have) && g_mouse_y < (float)g_mmb_h;
        if (have && ev.type == EV_MENU) {
            draw_script_menu();
            if (!title_menu_state(&ev, have) && !g_text_hidden && !g_log_open &&
                !g_sl_open && !g_sys_open)
                draw_bottom_toolbar();
            draw_map_menu_bar();
        }
        if (have && ev.type == EV_TEXT && !g_text_hidden && !g_log_open && !g_sl_open) {
            if (ev.speaker[0]) draw_dialogue_ui(0, ev.voice);
            else { draw_click_wait_anim(); draw_bottom_toolbar(); }
            draw_dialogue_text(&ev, now);
        }
        else if (have && ev.type == EV_CHOICE) {
            if (ev.text[0] && !g_text_hidden && !g_log_open && !g_sl_open) {
                if (ev.speaker[0]) draw_dialogue_ui(0, ev.voice);
                else { draw_click_wait_anim(); draw_bottom_toolbar(); }
                draw_dialogue_text(&ev, now);
            }
            draw_choices(&ev, sel);
            if (!g_text_hidden && !g_log_open && !g_sl_open && !g_sys_open)
                draw_bottom_toolbar();
        } else if (have && ev.type == EV_END) {
            draw_text("THE END", 540, 330, (SDL_Color){240, 220, 180, 255});
        }
        if (have && ev.type == EV_WAIT && !title_menu_state(&ev, have) && !g_text_hidden &&
            !g_log_open && !g_sl_open && !g_sys_open && !vm_gallery_active())
            draw_bottom_toolbar();
        if (g_ptb_n > 0 && ext_twb_allowed(&ev, have))
            draw_persistent_toolbar();
        if (g_top_n > 0 && ext_twb_allowed(&ev, have) &&
            g_mouse_y < (float)g_top_h)
            draw_top_hover_menu();
        if (vm_gallery_active()) { draw_gallery(); }
        else g_gal_view = 0;
        {
            int rp = 0, rr = 0; const char *rn = "";
            if (vm_roulette_state(&rp, &rr, &rn)) draw_roulette_ui(rp, rr, rn);
        }
        if (have && ev.type == EV_INHERIT) draw_inherit_ui(&ev, sel);
        if (have && ev.type == EV_INHERIT_LOAD) draw_inherit_load_ui(&ev, sel);

        if (g_want_old_snap) {
            if (g_old_snap) { SDL_DestroyTexture(g_old_snap); g_old_snap = NULL; }
            g_old_snap = capture_frame_texture_now();
            g_old_snap_fresh = g_old_snap != NULL;
            g_want_old_snap = 0;
            if (getenv("SIM_TRACE") && g_old_snap) {
                float fw = 0.0f, fh = 0.0f;
                SDL_GetTextureSize(g_old_snap, &fw, &fh);
                lune_logf("[loadtrans] captured pre-load frame %dx%d\n",
                        (int)fw, (int)fh);
            }
        }
        if (g_sl_open == 2 && g_sl_need_thumb) {
            if (g_sl_thumbsrc) { SDL_DestroyTexture(g_sl_thumbsrc); g_sl_thumbsrc = NULL; }
            int tw = 128, th = 72;
            save_thumb_dims(&tw, &th);
            g_sl_thumbsrc = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_ARGB8888,
                                              SDL_TEXTUREACCESS_TARGET, tw, th);
            if (g_sl_thumbsrc) {
                SDL_SetTextureBlendMode(g_sl_thumbsrc, SDL_BLENDMODE_NONE);
                if (!gpu_copy_to_target(g_frame_tex, g_sl_thumbsrc, NULL, NULL, 1)) {
                    SDL_DestroyTexture(g_sl_thumbsrc);
                    g_sl_thumbsrc = NULL;
                }
            }
            g_sl_need_thumb = 0;
        }
        if (g_side_open) draw_side_menu();
        if (g_sys_open) draw_system_screen();
        if (g_log_open) draw_backlog();
        if (g_sl_open) slot_ui_draw();
        charaview_open_sync();
        if (vm_charaview_active() || g_cv_open) draw_charaview();
        if (g_confirm_kind) draw_confirm_dialog();
        if (g_name_ui.open) draw_name_dialog();
        if (g_sysnotice_kind == 6 && now < g_sysnotice_until) {
            int mx0 = cfg_int("MESSAGE", "MES_POS_X", 450);
            int my0 = cfg_int("MESSAGE", "MES_POS_Y", 267);
            UiTex *nt = ui_tex_get(g_ren, "sys_message_base_06", 0);
            if (nt && nt->tex)
                ui_draw_scaled(nt, (float)mx0 + (float)nt->px,
                               (float)(my0 + 60) + (float)nt->pt,
                               (float)nt->w, (float)nt->h);
        } else if (g_sysnotice_kind == 6) {
            g_sysnotice_kind = 0;
        }
        if (getenv("SIM_HUD")) {
        char hud[160];
        snprintf(hud, sizeof(hud), "%s  stack=%d  [SPACE] next  [A] auto  [ESC] quit  auto=%d skip=%d",
                 vm_cur_script(), vm_stack_depth(), auto_mode, skip_mode);
        draw_text_small(hud, 16, 696, (SDL_Color){130, 130, 160, 255});
        int ty = 14;
        for (int i = 0; i < MAXTOAST; i++) {
            if (!g_toast[i][0]) continue;
            if (now - g_toast_t[i] > 3800) { g_toast[i][0] = 0; continue; }
            draw_text_small(g_toast[i], 18, (float)ty, (SDL_Color){220, 200, 140, 255});
            ty += 22;
        }
        }
        draw_flash_overlay();
        draw_fx_scroll_top(now);
        /* present the offscreen 1280x720 frame (with optional shake offset) */
        SDL_SetRenderTarget(g_ren, NULL);
        SDL_SetRenderScale(g_ren, 1.0f, 1.0f);
        SDL_SetRenderViewport(g_ren, NULL);
        SDL_SetRenderClipRect(g_ren, NULL);
        SDL_SetRenderDrawColor(g_ren, 0, 0, 0, 255);
        SDL_RenderClear(g_ren);
        float shx = 0, shy = 0;
        vm_shake_get(&shx, &shy);
        SDL_FRect fdst = { shx, shy, (float)WIN_W, (float)WIN_H };
        {
            Uint64 pnow = SDL_GetTicks();
            if (g_load_trans_active) (void)load_transition_build(pnow);
            SDL_Texture *outtex = g_load_trans_active && g_load_trans_comp
                                      ? g_load_trans_comp : g_frame_tex;
            SDL_SetTextureBlendMode(outtex, SDL_BLENDMODE_NONE);
            SDL_RenderTexture(g_ren, outtex, NULL, &fdst);
        }
        const char *shot = getenv("SIM_SHOT");
        if (shot && now > (Uint64)atoi(getenv("SIM_SHOT_DELAY") ? getenv("SIM_SHOT_DELAY") : "2500")) {
            SDL_Surface *ss = SDL_RenderReadPixels(g_ren, NULL);
            if (ss) {
                /* save 24-bit RGB: 32-bit readback BMPs depend on viewer
                   channel-order/alpha handling and previewed tinted */
                SDL_Surface *rgb = SDL_ConvertSurface(ss, SDL_PIXELFORMAT_RGB24);
                SDL_SaveBMP(rgb ? rgb : ss, shot);
                if (rgb) SDL_DestroySurface(rgb);
                SDL_DestroySurface(ss);
            }
            running = 0;
        }
#ifdef __SWITCH__
        sw_pad_draw(g_ren);
#endif
        SDL_RenderPresent(g_ren);
        {
            static Uint64 dbg_last_sec = 0, dbg_frames = 0;
            Uint64 dbg_now = SDL_GetTicks();
            dbg_frames++;
            if (g_name_ui.open && dbg_now / 1000 != dbg_last_sec) {
                dbg_last_sec = dbg_now / 1000;
                int vs2 = -1;
                SDL_GetRenderVSync(g_ren, &vs2);
                lune_logf("[diag] sec=%llu frames=%llu txt_n=%d bytes=%zu miss=%llu evict=%llu caret=%d vsync=%d\n",
                        (unsigned long long)(dbg_now / 1000), (unsigned long long)dbg_frames,
                        g_txt_n, g_txt_bytes,
                        (unsigned long long)g_txt_misses, (unsigned long long)g_txt_evicts,
                        (int)((SDL_GetTicks() / 500u) % 2u == 0u), vs2);
            }
        }
        SDL_Delay(4);
    }
    sysdata_save();
#ifdef __SWITCH__
    /* Horizon exit: hand control back to vnrun and finish through libnx
       (_exit still runs __appExit/userAppExit and the loader return hook).
       Skipping SDL/GPU/audio teardown avoids crash-prone destructors at end
       of applet lifetime; the OS reclaims those resources on process exit. */
    lune_logf("[nx] exit: loop finished, returning to frontend\n");
    vn_switch_return_to_frontend(argc > 0 ? argv[0] : NULL);
    lune_logf("[nx] exit: calling _exit(0)\n");
    _exit(0);
#endif
    audio_shutdown();
    capture_free_all();
    if (g_frame_tex) { SDL_DestroyTexture(g_frame_tex); g_frame_tex = NULL; }
    if (g_sl_rt) { SDL_DestroyTexture(g_sl_rt); g_sl_rt = NULL; }
    text_cache_shutdown();
    wrap_shutdown();
    ui_tex_shutdown();
    dbg_shutdown();
    TTF_Quit();
    SDL_DestroyRenderer(g_ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
    return 0;
}
