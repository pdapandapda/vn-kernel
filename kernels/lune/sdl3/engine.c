#include "engine.h"
#include "cfg.h"
#include "patch.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <iconv.h>
#include <errno.h>
#include <time.h>
#include <math.h>

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static uint16_t rd16(const uint8_t *p) {
    return (uint16_t)(p[0] | (p[1] << 8));
}
static uint8_t nibswap(uint8_t b) {
    return (uint8_t)(((b & 0x0f) << 4) | (b >> 4));
}

/* Several 2018 scripts pad branch/script targets with spaces
   (e.g. " 90_03_root_black"); trim leading/trailing ASCII whitespace. */
static char *trim_ws(char *s) {
    if (!s) return s;
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n') s++;
    size_t l = strlen(s);
    while (l > 0 && (s[l - 1] == ' ' || s[l - 1] == '\t' ||
                     s[l - 1] == '\r' || s[l - 1] == '\n')) s[--l] = 0;
    return s;
}

typedef struct {
    char name[64];
    const uint8_t *data;
    uint32_t size;
} PacEnt;

/* Script archives are layered: srp.pac first, then optional srp_2.pac ..
   srp_10.pac (patch/ archive takes priority over the same-named game file).
   Entries from later archives override same-named entries from earlier ones. */
#define PAC_MAX_ARCS 12
static uint8_t *g_pac_bufs[PAC_MAX_ARCS];
static int g_npac_bufs;
static PacEnt *g_ents;
static int g_nents;
static int g_ents_cap;
static int ci_eq(const char *a, const char *b);
static iconv_t g_icd = (iconv_t)-1;
static iconv_t g_icd_gbk = (iconv_t)-1;

typedef struct {
    uint16_t g, op;
    const uint8_t *data;
    uint32_t dlen;
} Ins;

typedef struct {
    char name[64];
    Ins *ins;
    int n_ins;
} Script;

static Script *g_scripts;
static int g_nscripts;

static Script *g_cur;
static int g_ip;
static uint32_t official_script_evid(Script *sc);
typedef struct { Script *s; int ip; } Frame;
static Frame g_stack[64];
static uint32_t g_stack_row[64];
static int g_sp;
static int g_finished;
static void (*g_info_cb)(const char *msg);
static void (*g_snd_cb)(int kind, const char *name, int arg);
static void (*g_sys_cb)(int kind, const char *arg);
static void (*g_trace_cb)(const char *script, int ip, int g, int op, const char *arg);
static char g_menu_base[64] = "2_Select_base";
static char g_menu_button[64] = "2_Select_button";
static char g_menu_bg[64];
typedef struct { char name[64]; float x, sx, sy; } CharSlot;
static char g_bg_name[64];
static int g_bg_mode;
static char g_fx_name[64];
static int g_fx_arg[6];
/* G20/000c: animated CG / background layer (exe 0x4292bb).  Header:
   u16 mode(=1), u8 variant, i16 x1,y1,x2,y2, u16 s1,s2,s3,s4, u16 dur,
   then image/filemacro name at +21.  Coordinates/sizes follow the canvas
   convention of G20/000c (left=640+x-cw*sx/2, top=y+ch*(1-sy)/2), so a
   1280x1380 tall CG at 100% with y=-660 shows the bottom 720 rows and
   y=0 shows the top 720 rows while scrolling between them. */
static int g_cg_anim_active;
static char g_cg_anim_name[64];
static int g_cg_anim_x1, g_cg_anim_y1, g_cg_anim_x2, g_cg_anim_y2;
static int g_cg_anim_s1, g_cg_anim_s2, g_cg_anim_s3, g_cg_anim_s4;
static int g_cg_anim_dur;
static int g_cg_anim_kind; /* 1 = filemacro CG (000c), 2 = charafilemacro (006b) */
static unsigned g_cg_anim_serial;
/* G20/012c movie pending (set in parse_gfx, emitted as EV_MOVIE from vm_next) */
static int g_movie_pending;
static char g_movie_name[96];
static int g_movie_flag, g_movie_arg;
/* G20/0262 10-slot shake/tween state (exe this+0x2a8d6a+slot*0x31) */
typedef struct {
    int active;
    int xs, xe, ys, ye;
    int dur;
    int count;
    int mode6;
    unsigned serial;
} ShakeSlot;
static ShakeSlot g_shake[10];
static unsigned g_shake_serial;
static CharSlot g_chars[8];
static int g_char_n;
static int g_win_style = 1; /* G00/0x50 message window graphic sheet 1/2 */

/* ---- G20 high-priority effect/overlay state ---- */
static char g_efx_name[64];     /* G20/0x1fe EFX overlay image (Ecs_Navi_00x) */
static int g_efx_tag;           /* 0 = hidden, 5 = show */
static char g_time_name[64];    /* G20/0x1f4 TIME image (time_1_x_y) */
static int g_time_show;         /* G20/0x1f5 visibility */
static char g_glow_var[32];     /* G20/0x1ff/0x200 GLOW gauge variable name */
static int g_glow_show;         /* G20/0x1ff mode==1 */
static int g_glow_val;          /* target 0..100 (variable value) */
static float g_glow_disp;       /* currently displayed (animated) value */
static float g_glow_from;       /* tween start value */
static uint64_t g_glow_t0;      /* tween start time */
static uint32_t g_glow_dur;     /* tween duration ms (exe 0x7d0 = 2000) */
static int g_glow_anim;         /* tween running */
static int g_glow_rev;          /* update counter (for tracing) */
static int g_item_cap_slot = -1;/* G10/0x37 menu capture slot */
static int g_flash_rgb[3];
static int g_flash_d[3];
static int g_flash_active;
static uint64_t g_flash_t0;
static int g_shake_mode, g_shake_strength;
static uint64_t g_shake_t0;
static void (*g_capture_cb)(int slot);
static int (*g_internal_load_cb)(int slot);
static int g_dummy_block;
static int g_roulette_active, g_roulette_result, g_roulette_t0;
static char g_roulette_name[64];
/* G40 auxiliary in-game object toggles decoded from exe 0x42b680:
   op 0x28 -> object 0x200101 (0x7a05b5), op 0x29/0x2a -> 0x200102
   (0x7a05b9/bd/c1), op 0x2c completion check (0x5a6bd8/d9),
   op 0x2b -> 0x5a6c16 (inverted).  Objects live in the exe's 0x5a679a
   render/input list (stride 0x22e6); the emulator mirrors their state. */
static int g40_ui1_on, g40_ui2_on;
static int g40_b9, g40_bd, g40_c1;
static int g40_flag16 = 1;
static int g40_inherit_pending;
static int g40_inherit_load_pending;

/* ------------------------------------------------------------------ */
/* script-driven menus: G10/0x29 MENU_ON, 0x2b MENU_DEF, 0x32 title   */
/* hit rects, 0x33 text buttons, 0x34 image buttons / value labels.    */
/* The VM stops before the first non-setup instruction after the menu  */
/* definition block; choosing an item jumps to the label named by the  */
/* item string (labels are local to the current script).               */
/* ------------------------------------------------------------------ */
#define MENU_MAX_ITEMS 96
typedef struct {
    int kind;          /* 1 image button (0x34/2020), 2 title hit rect,
                          3 text button (0x33/0010), 4 value text (0x34/2030),
                          5 image widget (0x34/2010), 6 icon entry (0x33/0021),
                          7 slot anchor (0x33/1010), 9 fallback label (0x34/3010) */
    int x, y, w, h;
    int sx, sy;
    char label[64];
    char hover_se[32];
    char click_se[32];
    char text[96];
    int special;       /* 1 = UseItem, 2 = status */
    int slot;          /* $map[] visibility slot */
    int has_slot;
} MItem;
static MItem g_mitems[MENU_MAX_ITEMS];
static int g_mnitems;
static int g_menu_pending;   /* menu definition block in progress */
static int g_menu_waiting;   /* EV_MENU returned, waiting for a click */
static int g_menu_next_slot;
static int g_glow_cb, g_glow_cd;  /* G50/0xcb (UseItem), 0xcd (status) widgets */
static int g_warp_x, g_warp_y, g_warp_pending; /* G50/0x12c cursor warp */
/* geometry registered by G50/0xca (UseItem) / 0xcc (status):
   x,y,dst w,h from the 8x u16 payload (defaults from 90_MAP00) */
static int g_hud_rect[2][4] = { {628, 20, 100, 100}, {784, 20, 100, 100} };
/* Seen flags (exe 0xcc8 / 0x4f8 tables, hashed by names loaded from the
   [HCG] and [HSC] config sections: 1431 CG variant images and 86 scene
   recollection entries).
   - table A (CG):      [HCG] names like fm_001_0001 .. fm_xxx_yyyy.
       Set automatically when a BG with that image name is shown (exe
       0x41a326 -> 0x42dfa0) or by G50/0x04 when the name matches [HCG];
       queried per cell by the CG gallery (0x42e060).
   - table B (scene):   [HSC] names like N0_0100_011 / view_N0_0110_01.
       Set/cleared by G50/0x04 (exe 0x42e000/0x42e030).
   G50/0x03 -> exe 0x42e130 / 0x42e160 sets ALL flags of both tables to 1/0
   (EXTRA MENU MEMORY COMPLETE 100% / 0%). */
#define SEEN_MAX_CG  4096
#define SEEN_MAX_HSC 512
typedef struct { char name[64]; unsigned char on; } SeenEnt;
static SeenEnt g_seen_cg[SEEN_MAX_CG];
static int g_seen_cg_n;
static SeenEnt g_seen_hsc[SEEN_MAX_HSC];
static int g_seen_hsc_n;
static int g_seen_loaded;
static char g_pac_path[600];

static const int g_vbank_size[7] = { 256, 256, 100, 256, 256, 2000, 5000 };
static uint8_t g_vars[7][5000];

/* Persist the two seen tables next to the slot saves (lune_seen.dat), so
   EXTRA 100% / individually unlocked CGs and scenes survive a restart. */
static void seen_path(char *dst, size_t n) {
    static char cached[600];
    if (!cached[0]) {
        const char *e = getenv("SIM_SAVE_DIR");
        if (e && *e) {
            size_t l = strlen(e);
            snprintf(cached, sizeof(cached), "%s%sseen.dat", e,
                     (l && e[l - 1] == '/') ? "" : "/");
        } else {
            char dir[512];
            snprintf(dir, sizeof(dir), "%s", g_pac_path);
            char *sl = strrchr(dir, '/');
            if (sl) sl[1] = 0; else dir[0] = 0;
            snprintf(cached, sizeof(cached), "%ssave/lune_seen.dat", dir);
        }
    }
    snprintf(dst, n, "%s", cached);
}
static void seen_save(void) {
    char path[600];
    seen_path(path, sizeof(path));
    FILE *f = fopen(path, "wb");
    if (!f) return;
    unsigned char hdr[12];
    hdr[0] = 'S'; hdr[1] = 'E'; hdr[2] = 'N'; hdr[3] = '1';
    uint32_t a = (uint32_t)g_seen_cg_n, b = (uint32_t)g_seen_hsc_n;
    hdr[4] = a & 0xff; hdr[5] = (a >> 8) & 0xff; hdr[6] = (a >> 16) & 0xff; hdr[7] = (a >> 24) & 0xff;
    hdr[8] = b & 0xff; hdr[9] = (b >> 8) & 0xff; hdr[10] = (b >> 16) & 0xff; hdr[11] = (b >> 24) & 0xff;
    fwrite(hdr, 1, sizeof(hdr), f);
    for (int i = 0; i < g_seen_cg_n; i++) fputc(g_seen_cg[i].on ? 1 : 0, f);
    for (int i = 0; i < g_seen_hsc_n; i++) fputc(g_seen_hsc[i].on ? 1 : 0, f);
    fclose(f);
}
static void seen_try_load(void) {
    char path[600];
    seen_path(path, sizeof(path));
    FILE *f = fopen(path, "rb");
    if (!f) return;
    unsigned char hdr[12];
    if (fread(hdr, 1, sizeof(hdr), f) != sizeof(hdr) ||
        hdr[0] != 'S' || hdr[1] != 'E' || hdr[2] != 'N' || hdr[3] != '1') {
        fclose(f);
        return;
    }
    uint32_t a = (uint32_t)hdr[4] | ((uint32_t)hdr[5] << 8) | ((uint32_t)hdr[6] << 16) | ((uint32_t)hdr[7] << 24);
    uint32_t b = (uint32_t)hdr[8] | ((uint32_t)hdr[9] << 8) | ((uint32_t)hdr[10] << 16) | ((uint32_t)hdr[11] << 24);
    if (a <= (uint32_t)g_seen_cg_n && b <= (uint32_t)g_seen_hsc_n) {
        for (uint32_t i = 0; i < a; i++) { int c = fgetc(f); if (c == EOF) break; g_seen_cg[i].on = c ? 1 : 0; }
        for (uint32_t i = 0; i < b; i++) { int c = fgetc(f); if (c == EOF) break; g_seen_hsc[i].on = c ? 1 : 0; }
    }
    fclose(f);
}

static void seen_load(void) {
    if (g_seen_loaded) return;
    g_seen_loaded = 1;
    g_seen_cg_n = 0;
    int n = cfg_count("HCG");
    for (int i = 0; i < n && g_seen_cg_n < SEEN_MAX_CG; i++) {
        const char *k = cfg_key_at("HCG", i);
        if (!k || !k[0] || strchr(k, '=')) continue;
        SeenEnt *e = &g_seen_cg[g_seen_cg_n++];
        memset(e, 0, sizeof(*e));
        snprintf(e->name, sizeof(e->name), "%s", k);
    }
    g_seen_hsc_n = 0;
    n = cfg_count("HSC");
    for (int i = 0; i < n && g_seen_hsc_n < SEEN_MAX_HSC; i++) {
        const char *k = cfg_key_at("HSC", i);
        if (!k || !k[0] || strchr(k, '=')) continue;
        SeenEnt *e = &g_seen_hsc[g_seen_hsc_n++];
        memset(e, 0, sizeof(*e));
        snprintf(e->name, sizeof(e->name), "%s", k);
    }
    seen_try_load();
    if (getenv("SIM_TRACE"))
        fprintf(stderr, "[seen] tables CG=%d HSC=%d\n", g_seen_cg_n, g_seen_hsc_n);
    const char *sim = getenv("SIM_CG_FIRST");
    if (sim && *sim) {
        int k = atoi(sim);
        if (k > g_seen_cg_n) k = g_seen_cg_n;
        for (int i = 0; i < k; i++) g_seen_cg[i].on = 1;
    }
    /* The official $hsc[2000] / $cgv[5000] variable banks ARE the seen
       tables (engine 0x4f8 / 0xcc8); mirror our tables into them so
       savedata.000 and script variables stay in sync. */
    memset(g_vars[5], 0, 2000);
    memset(g_vars[6], 0, 5000);
    for (int i = 0; i < g_seen_hsc_n && i < 2000; i++) g_vars[5][i] = g_seen_hsc[i].on;
    for (int i = 0; i < g_seen_cg_n && i < 5000; i++) g_vars[6][i] = g_seen_cg[i].on;
}
static int seen_find(SeenEnt *arr, int n, const char *name) {
    if (!name || !name[0]) return -1;
    for (int i = 0; i < n; i++)
        if (strcmp(arr[i].name, name) == 0) return i;
    return -1;
}
static int seen_get_cg(const char *name) {
    seen_load();
    int i = seen_find(g_seen_cg, g_seen_cg_n, name);
    return i >= 0 ? (g_seen_cg[i].on != 0) : 0;
}
static int seen_set_cg(const char *name, int on) {
    seen_load();
    int i = seen_find(g_seen_cg, g_seen_cg_n, name);
    if (i < 0) return 0;
    int nv = on ? 1 : 0;
    if (g_seen_cg[i].on != nv) {
        g_seen_cg[i].on = (unsigned char)nv;
        if (i < 5000) g_vars[6][i] = (uint8_t)nv;
        seen_save();
    }
    return 1;
}
static int seen_set_hsc(const char *name, int on) {
    seen_load();
    int i = seen_find(g_seen_hsc, g_seen_hsc_n, name);
    if (i < 0) return 0;
    int nv = on ? 1 : 0;
    if (g_seen_hsc[i].on != nv) {
        g_seen_hsc[i].on = (unsigned char)nv;
        if (i < 2000) g_vars[5][i] = (uint8_t)nv;
        seen_save();
    }
    return 1;
}
static int seen_get_hsc(const char *name) {
    seen_load();
    int i = seen_find(g_seen_hsc, g_seen_hsc_n, name);
    return i >= 0 ? (g_seen_hsc[i].on != 0) : 0;
}
static void seen_mark_cg(const char *name) {
    if (name && name[0]) (void)seen_set_cg(name, 1);
}
/* Starting a script by name marks its [HSC] scene entry as viewed
   (official 0x425ac0 calls 0x42e000 after a successful load). */
static void seen_mark_hsc(const char *name) {
    if (name && name[0]) (void)seen_set_hsc(name, 1);
}
/* Official read-text bit matrix: savedata.000 +0x1d58, 2000 rows of
   1024 bytes.  Row = G50/0x14 payload (event/scene group id), bit =
   script instruction index (0..8191).  Exe 0x42dec0 tests a bit, 0x42df00
   sets it; 0x4260a0 uses the pre-mark result to pick TEXT_READ_COLOR for
   already-read lines.  Every executed token is marked, matching the exe. */
#define READTEXT_ROWS 2000u
#define READTEXT_ROW_BYTES 1024u
#define READTEXT_BYTES (READTEXT_ROWS * READTEXT_ROW_BYTES)
static unsigned char g_readtext[READTEXT_BYTES];
static uint32_t g_read_row;
static int readtext_test(uint32_t row, uint32_t bit)
{
    if (row >= READTEXT_ROWS || bit >= READTEXT_ROW_BYTES * 8u) return 0;
    return (g_readtext[row * READTEXT_ROW_BYTES + (bit >> 3)] >> (bit & 7u)) & 1;
}
static void readtext_mark(uint32_t row, uint32_t bit)
{
    if (row >= READTEXT_ROWS || bit >= READTEXT_ROW_BYTES * 8u) return;
    g_readtext[row * READTEXT_ROW_BYTES + (bit >> 3)] |= (unsigned char)(1u << (bit & 7u));
}
void vm_readtext_load_system(const unsigned char *mat)
{
    if (mat) memcpy(g_readtext, mat, READTEXT_BYTES);
    else memset(g_readtext, 0, READTEXT_BYTES);
}
void vm_readtext_store_system(unsigned char *mat)
{
    if (mat) memcpy(mat, g_readtext, READTEXT_BYTES);
}
static int g_rnd_val[2];   /* G50/0x1e random % n (two small slots) */
static int g_rnd_n;

/* runtime SYSTEM-menu settings (see engine.h vm_set_user_cfg) */
static int g_uc_espot[4] = {0, 0, 0, 0};
static int g_uc_finish = 1;
static int g_uc_ecs_on = 1;
static int g_uc_ecs_count = 4;
void vm_set_user_cfg(int espot_i, int espot_f, int espot_p, int espot_e,
                     int finish_effect, int ecstasy_on, int ecstasy_count) {
    g_uc_espot[0] = espot_i; g_uc_espot[1] = espot_f;
    g_uc_espot[2] = espot_p; g_uc_espot[3] = espot_e;
    g_uc_finish = finish_effect ? 1 : 0;
    g_uc_ecs_on = ecstasy_on ? 1 : 0;
    if (ecstasy_count < 1) ecstasy_count = 1;
    if (ecstasy_count > 5) ecstasy_count = 5;
    g_uc_ecs_count = ecstasy_count;
}

/* G40/0x3c / 0x46 / 0x3e EXTRAs gallery (view script):
   page setup [u16 a][u16 b] "nodata,incomplete,page,page_on";
   entries   [type u16][x1][y1][x2][y2] "name[,name...]"; type 1 = nav text
   button (jump to label named by string), type 10 = CG thumbnail layers,
   type 2 = menu/window marker. Renderer lives in main.c. */
typedef struct { int type, x1, y1, x2, y2; int seen, total; char names[1400]; } GalItem;
static GalItem g_gal_items[256];
static int g_gal_n;
static char g_gal_assets[4][64];
static int g_gal_active;
static int g_charaview_active; /* G40/003e: EXTRA character viewer (CHARAVIEW) open */
static int g_gal_yield;      /* set by G40/0x3c; G10 GOTO yields one frame */
static int g_gal_wait_mus;   /* MUSMODE page: type2 terminator waits for nav */
static char g_gal_nav[64];
static char g_gal_scene[64];   /* pending type-0x14 HS scene replay name */
static int g_replay_active;    /* HSCENE scene is replaying on top of view */
static int g_replay_base_sp;    /* stack depth of the paused view script */
/* G10/0x33 0x1010 slot anchors (the 5 item circles) and icon entry ordinal:
   the 0x33 0x0021 icon definitions cycle through these anchors (copy 1..5) */
static int g_anchor_x[20], g_anchor_y[20], g_anchor_n;
static int g_icon_ord;
static char g_menu_miss[64];

/* ------------------------------------------------------------------ */
/* script variables: seven byte banks addressed by bank id 1..7        */
/*   1 $tmp[256] 2 $glo[256] 3 $map[100] 4 $sta[256] 5 $sys[256]       */
/*   6 $hsc[2000] 7 $cgv[2000]                                         */
/* semantics from exe: 0x42db80 read, 0x42da90 write (clamp 0..255),   */
/* 0x42dc60 compare, 0x42dd40 arithmetic assign, 0x42d8e0 clear        */
/* ------------------------------------------------------------------ */

/* ------------------------------------------------------------------ */
/* G20/0x006e animated sprite layers                                   */
/*   payload: 13 x i16 + name                                          */
/*     [0] group  [1] part count  [2..5] x1,y1,x2,y2                   */
/*     [6..9] sx1,sy1,sx2,sy2 (percent)  [10..12] move/scale/hold ms   */
/*   fm_* names use the character canvas like 0xcb: centre 640 + x,    */
/*   canvas bottom 1280 - y.  Other names are UI canvases centred on    */
/*   the screen + (x, y).  BG changes (G20/0x0000) and G20/0x00c8 clear */
/*   the active layers.                                                 */
/* ------------------------------------------------------------------ */
#define ANIM_MAX 32
typedef struct {
    int used;
    int slot, nparts;
    char name[64];
    float x1, y1, x2, y2;
    float sx1, sy1, sx2, sy2;
    int t_move, t_scale, t_hold;
    uint64_t t0;
    /* official scene record / transform-slot extras (chunk5 rec +0x20..28,
       chunk6 +0x4c/+0x50); decoded from exe 0x41a0e0 / 0x433e40 / 0x418510 */
    int rec_flag;       /* record byte +0x20: layer mode flag */
    int rec_xoff;       /* record dword +0x21: x offset (centering = (1280-w)/2) */
    int rec_yoff;       /* record dword +0x25: y offset +0x21 in exe (usually 0) */
    int img_w, img_h;   /* sprite canvas width/height -> chunk6 +0x4c/+0x50 */
} AnimObj;
static AnimObj g_anims[ANIM_MAX];
static void (*g_asset_size_cb)(const char *name, int *w, int *h);
void vm_set_asset_size_cb(void (*cb)(const char *name, int *w, int *h)) {
    g_asset_size_cb = cb;
}
static void anim_query_size(AnimObj *a) {
    a->img_w = 0; a->img_h = 0;
    if (g_asset_size_cb && a->name[0]) g_asset_size_cb(a->name, &a->img_w, &a->img_h);
    if (a->img_w < 0) a->img_w = 0;
    if (a->img_h < 0) a->img_h = 0;
}
static int anim_center_xoff(int img_w) {
    /* exe 0x41a2e0: (word[this+0x2aa5e0] - table_width)/2, 1280 logical */
    return img_w > 0 ? (1280 - img_w) / 2 : 0;
}

static uint64_t mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)(ts.tv_nsec / 1000000u);
}

static int g_anim_protect = -1;   /* exe [this+0x79c81e]: layer slot
    skipped by 0x41a990 during layer clears (G20/0x1f6 sets it, 0x1f7
    resets to 0xffffffff).  Used for persistent overlays like filter001. */
static void anim_clear(void) {
    memset(g_anims, 0, sizeof(g_anims));
}
static void anim_clear_layers(void) {
    for (int i = 0; i < ANIM_MAX; i++)
        if (i != g_anim_protect) memset(&g_anims[i], 0, sizeof(g_anims[i]));
}

static void anim_set(const uint8_t *raw, uint32_t n) {
    if (n < 27) return;
    int p[13];
    for (int i = 0; i < 13; i++)
        p[i] = (int16_t)(uint16_t)(raw[i * 2] | ((uint16_t)raw[i * 2 + 1] << 8));
    char name[64];
    uint32_t nl = n - 26;
    if (nl >= sizeof(name)) nl = sizeof(name) - 1;
    memcpy(name, raw + 26, nl);
    name[nl] = 0;
    void *nul = memchr(name, 0, nl);
    if (!nul) name[nl] = 0;
    if (!name[0]) return;

    /* G20/0x006e is a layer-slot assignment, not an accumulating list:
       handler 0x429aad uses P[1] as the layer slot id (0..9, layer ids
       5..14 in the exe's 10-slot layer table) and overwrites whatever
       sprite/tween previously lived in that slot.  Keeping old sprites
       around by name made successive 0x6e calls stack on screen. */
    int lid = p[1];
    if (lid < 0) lid = 0;
    if (lid >= 10) lid %= 10;
    uint64_t t = mono_ms();
    /* 0x6e 与 0xcb 共用同一组图层槽位：0x6e 覆写该槽位时，必须把该槽位上
       由 0xcb 设置的静态立绘一起移除，否则旧静态立绘 + 新增动画立绘会叠在
       一起（例如 00_01[41] 的 fm_C04a 上移动画会留下原位静态立绘残影）。 */
    if (g_char_n > 0) {
        int base_idx = (g_char_n == 2) ? 1 : 0;
        int ci = lid - base_idx;
        if (ci >= 0 && ci < g_char_n) g_chars[ci].name[0] = 0;
    }
    AnimObj *a = &g_anims[lid];
    memset(a, 0, sizeof(*a));
    a->used = 1;
    a->slot = p[0];
    a->nparts = p[1];
    snprintf(a->name, sizeof(a->name), "%s", name);
    a->x1 = (float)p[2]; a->y1 = (float)p[3];
    a->x2 = (float)p[4]; a->y2 = (float)p[5];
    a->sx1 = (float)p[6] / 100.0f; a->sy1 = (float)p[7] / 100.0f;
    a->sx2 = (float)p[8] / 100.0f; a->sy2 = (float)p[9] / 100.0f;
    a->t_move = p[12];
    a->t_scale = p[11];
    a->t_hold = p[10];
    a->t0 = t;
    anim_query_size(a);
    a->rec_flag = 0;
    a->rec_xoff = anim_center_xoff(a->img_w); /* groups 5..14 default xoff */
    a->rec_yoff = 0;
    if (getenv("SIM_TRACE"))
        fprintf(stderr, "[anim] set slot=%d '%s' (%.0f,%.0f)->(%.0f,%.0f) s=%.2f->%.2f t=%d/%d/%d\n",
                lid, a->name, a->x1, a->y1, a->x2, a->y2,
                a->sx1, a->sx2, a->t_move, a->t_scale, a->t_hold);
}

int vm_anim_count(void) {
    int n = 0;
    for (int i = 0; i < ANIM_MAX; i++) if (g_anims[i].used) n++;
    return n;
}

int vm_anim_get(int idx, char *name, size_t nsz, float *x, float *y, float *sx, float *sy) {
    int k = 0;
    for (int i = 0; i < ANIM_MAX; i++) {
        AnimObj *a = &g_anims[i];
        if (!a->used) continue;
        if (k++ != idx) continue;
        uint64_t now = mono_ms();
        uint64_t el = now >= a->t0 ? now - a->t0 : 0;
        float pm = a->t_move > 0 ? (float)el / (float)a->t_move : 1.0f;
        if (pm < 0) pm = 0;
        if (pm > 1) pm = 1;
        float ps = a->t_scale > 0 ? (float)el / (float)a->t_scale : 1.0f;
        if (ps < 0) ps = 0;
        if (ps > 1) ps = 1;
        if (name && nsz) snprintf(name, nsz, "%s", a->name);
        if (x) *x = a->x1 + (a->x2 - a->x1) * pm;
        if (y) *y = a->y1 + (a->y2 - a->y1) * pm;
        if (sx) *sx = a->sx1 + (a->sx2 - a->sx1) * ps;
        if (sy) *sy = a->sy1 + (a->sy2 - a->sy1) * ps;
        return 1;
    }
    return 0;
}

int vm_var_get(int bank, int idx) {
    if (bank < 1 || bank > 7) return -1;
    if (idx < 0 || idx >= g_vbank_size[bank - 1]) return -1;
    return (int)g_vars[bank - 1][idx];
}

int vm_var_set(int bank, int idx, int val) {
    if (bank < 1 || bank > 7) return 0;
    if (idx < 0 || idx >= g_vbank_size[bank - 1]) return 0;
    if (val < 0) val = 0;
    if (val > 255) val = 255;
    g_vars[bank - 1][idx] = (uint8_t)val;
    return 1;
}

const char *vm_var_bank_name(int bank) {
    static const char *nm[7] = { "$tmp", "$glo", "$map", "$sta", "$sys", "$hsc", "$cgv" };
    return (bank >= 1 && bank <= 7) ? nm[bank - 1] : "?";
}

/* "$glo040" -> bank 2 idx 40 (names use decimal, zero padded) */
int vm_var_name_get(const char *name) {
    if (!name || name[0] != '$') return -1;
    static const char *pfx[7] = { "$tmp", "$glo", "$map", "$sta", "$sys", "$hsc", "$cgv" };
    for (int b = 0; b < 7; b++) {
        size_t l = strlen(pfx[b]);
        if (strncmp(name, pfx[b], l) == 0) {
            const char *q = name + l;
            if (!*q) return -1;
            char *end = NULL;
            long idx = strtol(q, &end, 10);
            if (end && *end) return -1;
            if (idx < 0 || idx >= g_vbank_size[b]) return -1;
            return (int)g_vars[b][idx];
        }
    }
    return -1;
}

/* 0x42d8e0: mode 0 clears $tmp, mode 1 fills $map with 1, mode 2 clears
   $tmp/$glo/$map (G50/0x00 always passes mode 2) */
static void var_clear(int mode) {
    if (mode == 0) memset(g_vars[0], 0, 256);
    else if (mode == 1) memset(g_vars[2], 1, 100);
    else if (mode == 2) {
        memset(g_vars[0], 0, 256);
        memset(g_vars[1], 0, 256);
        memset(g_vars[2], 0, 100);
    }
}

/* 0x42dc60 comparison: raw[0]=op, raw[1]=lhs bank, raw[2]=rhs bank,
   raw[3..4]=lhs index, raw[5..6]=rhs constant/index.
   op: 0 ==, 1 !=, 2 >, 3 <, 4 >=, 5 <= */
static int cond_eval(const uint8_t *raw, uint32_t n) {
    if (n < 7) return 0;
    int op = raw[0], lb = raw[1], rb = raw[2];
    int li = raw[3] | (raw[4] << 8);
    int rv = raw[5] | (raw[6] << 8);
    int lhs = vm_var_get(lb, li);
    int rhs = (rb == 0) ? rv : vm_var_get(rb, rv);
    if (lb == 0 || lhs < 0 || rhs < 0) return 0;
    switch (op) {
    case 0: return lhs == rhs;
    case 1: return lhs != rhs;
    case 2: return lhs > rhs;
    case 3: return lhs < rhs;
    case 4: return lhs >= rhs;
    case 5: return lhs <= rhs;
    default: return 0;
    }
}

/* 0x42dd40 assignment / arithmetic: raw[0]=op, raw[1]=lhs bank,
   raw[2]=rhs bank, raw[3..4]=lhs index, raw[5..6]=rhs const/index.
   op: 0 =, 1 +=, 2 -=, 3 *=, 4 /=, 5 %= */
static void var_arith(const uint8_t *raw, uint32_t n) {
    if (n < 7) return;
    int op = raw[0], lb = raw[1], rb = raw[2];
    int li = raw[3] | (raw[4] << 8);
    int rv = raw[5] | (raw[6] << 8);
    if (lb == 0) return;
    int lhs = vm_var_get(lb, li);
    int rhs = (rb == 0) ? rv : vm_var_get(rb, rv);
    if (lhs < 0 || rhs < 0) return;
    int out = lhs;
    switch (op) {
    case 0: out = rhs; break;
    case 1: out = lhs + rhs; break;
    case 2: out = lhs - rhs; break;
    case 3: out = lhs * rhs; break;
    case 4: out = (rhs == 0) ? 0 : lhs / rhs; break;
    case 5: out = (rhs == 0) ? 0 : lhs % rhs; break;
    default: return;
    }
    if (out < 0) out = 0;
    if (out > 255) out = 255;
    g_vars[lb - 1][li] = (uint8_t)out;
}


void vm_set_info_cb(void (*cb)(const char *msg)) { g_info_cb = cb; }
void vm_set_sound_cb(void (*cb)(int kind, const char *name, int arg)) { g_snd_cb = cb; }
void vm_set_sys_cb(void (*cb)(int kind, const char *arg)) { g_sys_cb = cb; }
void vm_set_trace_cb(void (*cb)(const char *script, int ip, int g, int op, const char *arg)) { g_trace_cb = cb; }

static void info(const char *msg) {
    if (g_info_cb) g_info_cb(msg);
}

static int pac_add_archive(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 7) { fclose(f); return 0; }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) { fclose(f); return 0; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) { fclose(f); free(buf); return 0; }
    fclose(f);
    int cnt = rd16(buf);
    int namelen = buf[2];
    uint32_t data_off = rd32(buf + 3);
    if (namelen <= 0 || namelen > 64) {
        fprintf(stderr, "[pac] bad namelen %d in %s\n", namelen, path);
        free(buf); return 0;
    }
    size_t estride = (size_t)namelen + 12;
    if (cnt <= 0 || 7 + (size_t)cnt * estride > (size_t)sz) {
        fprintf(stderr, "[pac] truncated index in %s\n", path);
        free(buf); return 0;
    }
    if (g_npac_bufs >= PAC_MAX_ARCS) { free(buf); return 0; }
    g_pac_bufs[g_npac_bufs++] = buf;
    for (int i = 0; i < cnt; i++) {
        const uint8_t *e = buf + 7 + (size_t)i * estride;
        char nm[64];
        int cn = namelen < 63 ? namelen : 63;
        memcpy(nm, e, (size_t)cn); nm[cn] = 0;
        uint32_t rel = rd32(e + namelen);
        uint32_t dsz = rd32(e + namelen + 8);
        if ((uint64_t)data_off + rel + dsz > (uint64_t)sz) continue;
        int at = -1;
        for (int j = 0; j < g_nents; j++)
            if (ci_eq(g_ents[j].name, nm)) { at = j; break; }
        if (at < 0) {
            if (g_nents >= g_ents_cap) {
                int nc = g_ents_cap ? g_ents_cap * 2 : 512;
                PacEnt *ne = (PacEnt *)realloc(g_ents, (size_t)nc * sizeof(PacEnt));
                if (!ne) { free(buf); g_pac_bufs[--g_npac_bufs] = NULL; return 0; }
                g_ents = ne; g_ents_cap = nc;
            }
            at = g_nents++;
            memset(&g_ents[at], 0, sizeof(PacEnt));
            snprintf(g_ents[at].name, sizeof(g_ents[at].name), "%s", nm);
        }
        g_ents[at].data = buf + data_off + rel;
        g_ents[at].size = dsz;
    }
    if (getenv("SIM_TRACE"))
        fprintf(stderr, "[patch] loaded script archive %s (%d entries)\n", path, cnt);
    return 1;
}

int vm_init(const char *pac_path) {
    if (pac_path) { snprintf(g_pac_path, sizeof(g_pac_path), "%s", pac_path); }
    patch_init(pac_path);
    g_nents = 0; g_ents_cap = 0; g_npac_bufs = 0;
    char name[32], path[1200];
    int loaded = 0;
    for (int n = 0; n <= 10; n++) {
        if (n == 0) snprintf(name, sizeof(name), "srp.pac");
        else snprintf(name, sizeof(name), "srp_%d.pac", n);
        if (!patch_resolve(name, path, sizeof(path))) continue;
        if (pac_add_archive(path)) loaded++;
    }
    if (!loaded) { perror("open pac"); return 0; }
    g_icd = iconv_open("UTF-8", "CP932");
    if (g_icd == (iconv_t)-1) { perror("iconv"); return 0; }
    g_icd_gbk = iconv_open("UTF-8", "GBK");
    if (g_icd_gbk == (iconv_t)-1) g_icd_gbk = iconv_open("UTF-8", "GB18030");
    g_nscripts = 0;
    g_scripts = (Script *)calloc(512, sizeof(Script));
    ui_init(pac_path);
    seen_load();
    {
        const char *rs = getenv("SIM_RAND_SEED");
        if (rs && *rs) srand((unsigned)strtoul(rs, NULL, 10));
        else srand((unsigned)time(NULL));
    }
    /* test hook: SIM_VARS="glo:110=5,glo:111=1,..." presets variable banks */
    const char *sv = getenv("SIM_VARS");
    if (sv && *sv) {
        char buf[1024];
        snprintf(buf, sizeof(buf), "%s", sv);
        char *save = NULL;
        for (char *tok = strtok_r(buf, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
            char *eq = strchr(tok, '='), *colon = strchr(tok, ':');
            if (!eq || !colon || colon > eq) continue;
            *eq = 0; *colon = 0;
            static const char *bn[7] = { "tmp", "glo", "map", "sta", "sys", "hsc", "cgv" };
            int b = -1;
            for (int i = 0; i < 7; i++) if (strcmp(tok, bn[i]) == 0) { b = i; break; }
            if (b < 0) b = atoi(tok);
            if (b < 0 || b > 6) continue;
            int idx = atoi(colon + 1), val = atoi(eq + 1);
            if (idx >= 0 && idx < g_vbank_size[b])
                g_vars[b][idx] = (uint8_t)(val < 0 ? 0 : (val > 255 ? 255 : val));
        }
    }
    return 1;
}

static int ci_eq(const char *a, const char *b) {
    while (*a && *b) {
        int ca = (unsigned char)*a, cb = (unsigned char)*b;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return 0;
        a++; b++;
    }
    return *a == *b;
}

static int find_ent(const char *name) {
    for (int i = 0; i < g_nents; i++)
        if (ci_eq(g_ents[i].name, name)) return i;
    return -1;
}

const uint8_t *vm_script_entry(const char *name, uint32_t *size) {
    int ei = find_ent(name);
    if (ei < 0) return NULL;
    if (size) *size = g_ents[ei].size;
    return g_ents[ei].data;
}

static void swap_into(const uint8_t *src, uint32_t n, uint8_t *dst) {
    for (uint32_t i = 0; i < n; i++) dst[i] = nibswap(src[i]);
}

/* decode tmp bytes with one iconv descriptor; records bad sequences and
   the number of emitted characters / half-width katakana (U+FF61..FF9F) */
static int decode_one(iconv_t cd, const uint8_t *tmp, uint32_t len,
                      char *out, size_t outsz, int *bad_out, int *chars_out,
                      int *hw_out) {
    *bad_out = 0; *chars_out = 0; *hw_out = 0;
    if (outsz == 0) return 0;
    out[0] = 0;
    if (cd == (iconv_t)-1) { *bad_out = (int)len; return 0; }
    char *inp = (char *)tmp;
    size_t inleft = len;
    char *outp = out;
    size_t outleft = outsz - 1;
    int bad = 0;
    iconv(cd, NULL, NULL, NULL, NULL);
    while (inleft > 0 && outleft > 0) {
        size_t r = iconv(cd, &inp, &inleft, &outp, &outleft);
        if (r != (size_t)-1) continue;
        if (errno == E2BIG) break;
        bad++;
        inp++; inleft--;
        iconv(cd, NULL, NULL, NULL, NULL);
    }
    *outp = 0;
    int chars = 0, hw = 0;
    for (const unsigned char *q = (const unsigned char *)out; *q; q++) {
        if ((*q & 0xC0) != 0x80) chars++;
        if (q[0] == 0xEF && q[1] == 0xBD && q[2] >= 0xA1 && q[2] <= 0xBF) { hw++; q += 2; }
        else if (q[0] == 0xEF && q[1] == 0xBE && q[2] >= 0x80 && q[2] <= 0x9F) { hw++; q += 2; }
    }
    *bad_out = bad;
    *chars_out = chars;
    *hw_out = hw;
    return 1;
}

/* decode nibble-swapped payload into UTF-8.  Original releases store CP932;
   fan-translated SRP packs store GBK (Simplified Chinese).  Decode with
   CP932 first and fall back to GBK when CP932 fails or produces heavy
   half-width katakana garbage (the signature of GBK bytes read as CP932). */
static int decode_utf8(const uint8_t *data, uint32_t len, char *out, size_t outsz) {
    if (len > 8192) len = 8192;
    uint8_t tmp[8192];
    swap_into(data, len, tmp);
    if (outsz == 0) return 0;
    int bad_c = 0, chars_c = 0, hw_c = 0;
    decode_one(g_icd, tmp, len, out, outsz, &bad_c, &chars_c, &hw_c);
    if (g_icd_gbk != (iconv_t)-1 &&
        (bad_c > 0 || (chars_c > 0 && hw_c * 5 > chars_c))) {
        static char gbkbuf[24576];
        int bad_g = 0, chars_g = 0, hw_g = 0;
        decode_one(g_icd_gbk, tmp, len, gbkbuf, sizeof(gbkbuf),
                   &bad_g, &chars_g, &hw_g);
        if (bad_g == 0 || bad_g < bad_c) {
            snprintf(out, outsz, "%s", gbkbuf);
        }
    }
    return 1;
}

static Script *load_script(const char *name) {
    for (int i = 0; i < g_nscripts; i++)
        if (ci_eq(g_scripts[i].name, name)) {
            seen_mark_hsc(g_scripts[i].name);
            return &g_scripts[i];
        }
    int ei = find_ent(name);
    if (ei < 0) { fprintf(stderr, "[warn] script not found: %s\n", name); return NULL; }
    if (g_nscripts >= 512) return NULL;
    Script *sc = &g_scripts[g_nscripts++];
    memset(sc, 0, sizeof(*sc));
    snprintf(sc->name, sizeof(sc->name), "%s", name);
    const uint8_t *raw = g_ents[ei].data;
    uint32_t size = g_ents[ei].size;
    int cap = 256, n = 0;
    Ins *ins = (Ins *)malloc((size_t)cap * sizeof(Ins));
    uint32_t p = 4;
    while (p + 2 <= size) {
        uint16_t ln = rd16(raw + p);
        if (ln < 4 || p + 2 + ln > size) break;
        if (n >= cap) { cap *= 2; ins = (Ins *)realloc(ins, (size_t)cap * sizeof(Ins)); }
        ins[n].g = rd16(raw + p + 2);
        ins[n].op = rd16(raw + p + 4);
        ins[n].data = raw + p + 6;
        ins[n].dlen = (uint32_t)(ln - 4);
        n++;
        p += 2u + ln;
    }
    sc->ins = ins;
    sc->n_ins = n;
    seen_mark_hsc(name);
    return sc;
}

static int find_label(Script *sc, const char *label) {
    char buf[512];
    for (int i = 0; i < sc->n_ins; i++) {
        Ins *in = &sc->ins[i];
        if (in->g == 0x10 && in->op == 0) {
            decode_utf8(in->data, in->dlen, buf, sizeof(buf));
            if (strcmp(buf, label) == 0) return i;
        }
    }
    return -1;
}

static void stack_push(void) {
    if (g_sp < 64) { g_stack[g_sp].s = g_cur; g_stack[g_sp].ip = g_ip; g_stack_row[g_sp] = g_read_row; g_sp++; }
}
static int stack_pop(void) {
    if (g_sp <= 0) return 0;
    g_sp--;
    g_cur = g_stack[g_sp].s;
    g_ip = g_stack[g_sp].ip;
    g_read_row = g_stack_row[g_sp];
    if (g_replay_active && g_sp <= g_replay_base_sp) g_replay_active = 0;
    return 1;
}

/* trailing identifier of a string (for op4) */

static void strip_ruby(const char *in, char *out, size_t outsz) {
    size_t o = 0;
    for (size_t i = 0; in[i] && o + 1 < outsz; i++) {
        if (in[i] == '<') {
            while (in[i] && in[i] != '>') i++;
            if (!in[i]) break;
        } else {
            out[o++] = in[i];
        }
    }
    out[o] = 0;
}

static void replace_all(const char *in, char *out, size_t outsz,
                        const char *needle, const char *repl) {
    size_t nl = strlen(needle), rl = strlen(repl), o = 0;
    for (size_t i = 0; in[i] && o + 1 < outsz;) {
        if (nl > 0 && strncmp(in + i, needle, nl) == 0) {
            for (size_t k = 0; k < rl && o + 1 < outsz; k++) out[o++] = repl[k];
            i += nl;
        } else {
            out[o++] = in[i++];
        }
    }
    out[o] = 0;
}

static int is_voice_id(const char *s) {
    if (!s || s[0] != 'C') return 0;
    size_t n = strlen(s);
    if (n < 6 || n > 20) return 0;
    for (size_t i = 1; i < n; i++) {
        char c = s[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ||
              (c >= 'A' && c <= 'F'))) return 0;
    }
    return 1;
}

static int split_commas(char *s, char **parts, int maxp) {
    int n = 0;
    char *p = s;
    while (n < maxp) {
        parts[n++] = p;
        char *c = strchr(p, ',');
        if (!c) break;
        *c = 0;
        p = c + 1;
    }
    return n;
}

static void tail_ident(const char *s, size_t len, char *out, size_t outsz) {
    size_t i = len;
    while (i > 0) {
        char c = s[i - 1];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '_') i--;
        else break;
    }
    size_t m = len - i;
    if (m >= outsz) m = outsz - 1;
    memcpy(out, s + i, m);
    out[m] = 0;
}

/* ---- player names: G00/0014 opens the official "名前の入力" dialog ---- */
#define VM_PNAME_SLOTS 10
static char g_pname_active[VM_PNAME_SLOTS][64];
static char g_pname_default[VM_PNAME_SLOTS][64];
static int g_pname_loaded;
static void pname_ensure(void) {
    if (g_pname_loaded) return;
    g_pname_loaded = 1;
    for (int i = 0; i < VM_PNAME_SLOTS; i++) {
        char key[32];
        snprintf(key, sizeof(key), "PLAYER_NAME%02d", i + 1);
        const char *v = cfg_get("GAMESYSTEM", key);
        char utf[64] = "";
        if (v && *v)
            vm_cp932_to_utf8((const unsigned char *)v, (int)strlen(v), utf, sizeof(utf));
        snprintf(g_pname_default[i], sizeof(g_pname_default[i]), "%s", utf);
        snprintf(g_pname_active[i], sizeof(g_pname_active[i]), "%s", utf);
    }
}
const char *vm_player_name(int idx) {
    pname_ensure();
    if (idx < 0 || idx >= VM_PNAME_SLOTS) return "";
    return g_pname_active[idx];
}
const char *vm_player_default_name(int idx) {
    pname_ensure();
    if (idx < 0 || idx >= VM_PNAME_SLOTS) return "";
    return g_pname_default[idx];
}
void vm_player_name_set(int idx, const char *utf8) {
    pname_ensure();
    if (idx < 0 || idx >= VM_PNAME_SLOTS) return;
    snprintf(g_pname_active[idx], sizeof(g_pname_active[idx]), "%s", utf8 ? utf8 : "");
}
void vm_player_default_name_set(int idx, const char *utf8) {
    pname_ensure();
    if (idx < 0 || idx >= VM_PNAME_SLOTS) return;
    snprintf(g_pname_default[idx], sizeof(g_pname_default[idx]), "%s", utf8 ? utf8 : "");
}
int vm_player_name_valid(const char *utf8) {
    if (!utf8 || !*utf8) return 0;
    char cp[128];
    vm_utf8_to_cp932(utf8, cp, sizeof(cp));
    const unsigned char *p = (const unsigned char *)cp;
    int n = 0;
    while (*p) {
        if (*p >= 0x81 && *p <= 0x9f && p[1]) { n++; p += 2; }
        else if (*p >= 0xe0 && *p <= 0xfc && p[1]) { n++; p += 2; }
        else return 0; /* half-width / ASCII / unconvertible */
    }
    return n >= 1 && n <= 5;
}

static void replace_player_names(const char *in, char *out, size_t outsz) {
    /* official 0x424e30: $alpha..$epsilon -> active PLAYER_NAME01..05 */
    size_t o = 0;
    for (size_t i = 0; in[i] && o + 1 < outsz;) {
        const unsigned char *p = (const unsigned char *)in + i;
        if (p[0] == 0xEF && p[1] == 0xBC && p[2] == 0x84 &&
            p[3] == 0xCE && p[4] >= 0xB1 && p[4] <= 0xB5) {
            const char *r = vm_player_name((int)(p[4] - 0xB1));
            size_t rl = strlen(r);
            for (size_t k = 0; k < rl && o + 1 < outsz; k++) out[o++] = r[k];
            i += 5;
        } else {
            out[o++] = in[i++];
        }
    }
    out[o] = 0;
}

static void clean_text(const char *in, char *out, size_t outsz) {
    char a[4096];
    strip_ruby(in, a, sizeof(a));
    replace_player_names(a, out, outsz);
}

static char g_choice_labels[12][64];

/* Real engine sequence verified against Lutris tutorial capture: NARR/SAY
   is returned and waits for a click first; only after advancing does the
   next G10/0x14 CHOICE appear, with the same prompt text still drawn under
   the option boxes ("アイテムを使用しますか？" + はい/いいえ).  Keep the last
   displayed text so a CHOICE that directly follows attaches it. */
static int g_text_carry;
static int g_carry_read;
static char g_carry_speaker[96];
static char g_carry_text[4096];

/* call another script from the host (HUD UseItem/status buttons run the
   engine-fixed mini scenarios); behaves like the VM CALL instruction. */
int vm_call_script(const char *name) {
    if (!g_cur || !name || !*name) return 0;
    Script *sc = load_script(name);
    if (!sc) return 0;
    vm_menu_clear();
    stack_push();
    g_cur = sc;
    g_ip = 0;
    g_finished = 0;
    if (getenv("SIM_TRACE")) fprintf(stderr, "[call] host -> %s\n", name);
    return 1;
}
int vm_inherit_pending(void) { return g40_inherit_pending; }
void vm_inherit_resolve(int slot) {
    g40_inherit_pending = 0;
    if (getenv("SIM_TRACE")) fprintf(stderr, "[vm] G40/0018 inherit resolved slot=%d\n", slot);
}
int vm_inherit_load_pending(void) { return g40_inherit_load_pending; }
void vm_inherit_load_resolve(int slot) {
    g40_inherit_load_pending = 0;
    if (getenv("SIM_TRACE")) fprintf(stderr, "[vm] G40/0019 inherit load resolved slot=%d\n", slot);
}

static void do_goto(Ins *in, int push, int cond) {
    uint8_t raw[1024];
    uint32_t n = in->dlen < sizeof(raw) - 1 ? in->dlen : (uint32_t)(sizeof(raw) - 1);
    swap_into(in->data, n, raw);
    raw[n] = 0;
    if (cond) {
        char tmp[1024];
        memcpy(tmp, raw, n);
        tmp[n] = 0;
        char label[256];
        if (getenv("SIM_TRACE")) fprintf(stderr, "[cond] tmp=[%s]\n", tmp);
        tail_ident(tmp, n, label, sizeof(label));
        if (getenv("SIM_TRACE")) fprintf(stderr, "[cond] label=[%s]\n", label);
        if (!label[0]) return;
        int idx = find_label(g_cur, label);
        if (getenv("SIM_TRACE")) fprintf(stderr, "[cond] label=[%s] idx=%d\n", label, idx);
        if (idx >= 0) g_ip = idx;
        return;
    }
    if (n < 3) return;
    int kind = raw[1];
    char *rest = trim_ws((char *)raw + 2);
    if (kind == 2) {
        char *comma = strchr(rest, ',');
        char name[128];
        size_t nl = comma ? (size_t)(comma - rest) : strlen(rest);
        if (nl >= sizeof(name)) nl = sizeof(name) - 1;
        memcpy(name, rest, nl);
        name[nl] = 0;
        char *clean = trim_ws(name);
        if (strcmp(clean, "effect") == 0 && comma) {
            char msg[160];
            snprintf(msg, sizeof(msg), "FX: %s", trim_ws(comma + 1));
            info(msg);
        }
        if (push) stack_push();
        Script *sc = load_script(clean);
        if (sc) {
            g_cur = sc;
            g_ip = 0;
            if (comma && comma[1]) {
                char *lab = trim_ws(comma + 1);
                int li = find_label(sc, lab);
                if (li >= 0) g_ip = li;
            }
        }
    } else {
        int idx = find_label(g_cur, rest);
        if (idx >= 0) {
            if (push) stack_push();
            g_ip = idx;
        }
    }
}

static void do_sound(Ins *in, Event *ev) {
    char tmp[256];
    uint32_t n = in->dlen < sizeof(tmp) - 1 ? in->dlen : (uint32_t)(sizeof(tmp) - 1);
    if (n > 0) swap_into(in->data, n, (uint8_t *)tmp);
    tmp[n] = 0;
    int kind = -1, arg = 0;
    const char *name = NULL;
    switch (in->op) {
    case 0x0000: kind = SND_BGM_PLAY; name = (n > 4) ? tmp + 4 : ""; break;
    case 0x0001: kind = SND_BGM_STOP; break;
    case 0x0002:
        kind = SND_VOLUME;
        if (n >= 2) arg = (unsigned char)tmp[0] | ((unsigned char)tmp[1] << 8);
        break;
    case 0x0064: kind = SND_GENERIC_PLAY; name = tmp; break;
    case 0x00c8: case 0x012c: case 0x012d: case 0x0130: case 0x0191:
        kind = SND_SE_PLAY; name = (n > 4) ? tmp + 4 : ""; break;
    case 0x00ca: case 0x012e: kind = SND_SE_STOP; break;
    case 0x0065: kind = SND_VOICE_STOP; break; /* 2018 engine: stop voice/loop channel */
    case 0x0192: kind = SND_VOICE_STOP; break;
    case 0x00c9:
    case 0x0196:
        /* 2018 engine SE variant: [00 00][u16 0x270f=9999] + SE name at +4 */
        kind = SND_SE_PLAY; name = (n > 4) ? tmp + 4 : ""; break;
    case 0x0384: return;
    default: return;
    }
    if (name) {
        if (!*name) return;
        for (const char *q = name; *q; q++) {
            if ((unsigned char)*q < 0x20 || (unsigned char)*q > 0x7e) return;
        }
    }
    (void)ev;
    /* SYSTEM "射精時の画面効果" OFF: drop the ejaculation SE */
    if (!g_uc_finish && kind == SND_SE_PLAY && name && strncmp(name, "SEH_E_", 6) == 0) {
        if (getenv("SIM_TRACE")) fprintf(stderr, "[sound] finish SE suppressed: %s\n", name);
        return;
    }
    if (g_snd_cb) g_snd_cb(kind, name, arg);
}

static int parse_choice(Ins *in, Event *ev) {
    char rest[4096];
    if (in->dlen <= 3) return 0;
    if (!decode_utf8(in->data + 3, in->dlen - 3, rest, sizeof(rest))) return 0;
    char *p = rest;
    int k = 0;
    while (*p && k < 12) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n' || *p == ',') p++;
        if (*p == 'd') p++;
        char *sep = strstr(p, " d");
        char seg[512];
        size_t sl = sep ? (size_t)(sep - p) : strlen(p);
        if (sl >= sizeof(seg)) sl = sizeof(seg) - 1;
        memcpy(seg, p, sl);
        seg[sl] = 0;
        char *c = strrchr(seg, ',');
        if (c) {
            *c = 0;
            char *lab = c + 1;
            while (*lab == ' ') lab++;
            snprintf(g_choice_labels[k], sizeof(g_choice_labels[k]), "%s", lab);
        } else {
            g_choice_labels[k][0] = 0;
        }
        char *t = seg;
        while (*t == ' ') t++;
        size_t tl = strlen(t);
        while (tl > 0 && t[tl - 1] == ' ') t[--tl] = 0;
        snprintf(ev->opt_text[k], sizeof(ev->opt_text[k]), "%s", t);
        snprintf(ev->opt_label[k], sizeof(ev->opt_label[k]), "%s", g_choice_labels[k]);
        k++;
        if (!sep) break;
        p = sep + 1;
    }
    ev->nopts = k;
    if (getenv("SIM_DEBUG")) fprintf(stderr, "[choice] k=%d raw=[%s]\n", k, rest);
    return k;
}

typedef struct {
    int x, y, w, h;
    char label[48];
} TitleItem;
static TitleItem g_ti[8];
static int g_ti_n;

static void menu_begin(void) {
    g_menu_bg[0] = 0;
    g_mnitems = 0;
    g_menu_next_slot = 0;
    g_menu_pending = 1;
    g_menu_waiting = 0;
    g_anchor_n = 0;
    g_icon_ord = 0;
    g_menu_miss[0] = 0;
    memset(g_mitems, 0, sizeof(g_mitems));
}

static int menu_add(MItem *m) {
    if (g_mnitems >= MENU_MAX_ITEMS) return -1;
    g_mitems[g_mnitems] = *m;
    int idx = g_mnitems++;
    g_menu_pending = 1;
    return idx;
}

static void copy_clean(char *dst, size_t dn, const char *src, size_t sn) {
    size_t k = 0;
    for (size_t i = 0; i < sn && src[i] && k + 1 < dn; i++) {
        unsigned char c = (unsigned char)src[i];
        if (c < 0x20) break;
        if (c == '\r' || c == '\n') break;
        dst[k++] = (char)c;
    }
    dst[k] = 0;
}

/* copy next comma field from *pp (empty fields are kept) */
static void next_field(char **pp, char *out, size_t on, int to_end) {
    char *p = *pp;
    if (!p) { out[0] = 0; return; }
    char *c = to_end ? NULL : strchr(p, ',');
    size_t n = c ? (size_t)(c - p) : strlen(p);
    copy_clean(out, on, p, n);
    if (!c) *pp = NULL;
    else *pp = c + 1;
}

/* G10/0x29 MENU_ON: [00 00][count u16] "base,button" */
static void parse_menu_on(Ins *in) {
    uint8_t tmp[600];
    uint32_t n = in->dlen < sizeof(tmp) - 1 ? in->dlen : (uint32_t)(sizeof(tmp) - 1);
    for (uint32_t i = 0; i < n; i++) tmp[i] = nibswap(in->data[i]);
    tmp[n] = 0;
    if (n <= 4) return;
    menu_begin();
    char *p = (char *)tmp + 4;
    char base[64] = "", btn[64] = "";
    next_field(&p, base, sizeof(base), 0);
    next_field(&p, btn, sizeof(btn), 1);
    if (base[0]) snprintf(g_menu_base, sizeof(g_menu_base), "%s", base);
    if (btn[0]) snprintf(g_menu_button, sizeof(g_menu_button), "%s", btn);
    if (getenv("SIM_TRACE"))
        fprintf(stderr, "[menu] ON base=%s button=%s\n", g_menu_base, g_menu_button);
}

/* G10/0x2a: flow-mode menu creation used by the standalone "flowchart"
   script: [type u16=1][count u16][base,button,] — same comma fields as
   MENU_ON after the 4-byte header.  Resets items and defines the base/sheet. */
static void parse_menu_create(Ins *in) {
    uint8_t tmp[600];
    uint32_t n = in->dlen < sizeof(tmp) - 1 ? in->dlen : (uint32_t)(sizeof(tmp) - 1);
    for (uint32_t i = 0; i < n; i++) tmp[i] = nibswap(in->data[i]);
    tmp[n] = 0;
    if (n < 5) return;
    menu_begin();
    char *p = (char *)tmp + 4;
    char base[64] = "", btn[64] = "";
    next_field(&p, base, sizeof(base), 0);
    next_field(&p, btn, sizeof(btn), 1);
    char *tc = strchr(btn, ',');
    if (tc) *tc = 0;
    if (base[0]) snprintf(g_menu_base, sizeof(g_menu_base), "%s", base);
    if (btn[0]) snprintf(g_menu_button, sizeof(g_menu_button), "%s", btn);
    if (getenv("SIM_TRACE"))
        fprintf(stderr, "[menu] CREATE type=%d count=%d base=%s button=%s\n",
                tmp[0] | (tmp[1] << 8), tmp[2] | (tmp[3] << 8),
                g_menu_base, g_menu_button);
}

/* G10/0x2b MENU_DEF: [type u8][flags u8][count u16] ",base,button,..." */
static void parse_menu_def(Ins *in) {
    uint8_t tmp[600];
    uint32_t n = in->dlen < sizeof(tmp) - 1 ? in->dlen : (uint32_t)(sizeof(tmp) - 1);
    for (uint32_t i = 0; i < n; i++) tmp[i] = nibswap(in->data[i]);
    tmp[n] = 0;
    if (n < 6) return;
    menu_begin();
    /* payload: u16 type, u16 count, then three comma-separated names:
       "bg,base,button" — e.g. ",2_Select_base,2_Select_button" or
       "capdata200,Item_frame,Item_ico" (the first field may be empty). */
    char *p = (char *)tmp + 4;
    char bg[64] = "", base[64] = "", btn[64] = "";
    next_field(&p, bg, sizeof(bg), 0);
    next_field(&p, base, sizeof(base), 0);
    next_field(&p, btn, sizeof(btn), 1);
    if (bg[0]) snprintf(g_menu_bg, sizeof(g_menu_bg), "%s", bg);
    if (base[0]) snprintf(g_menu_base, sizeof(g_menu_base), "%s", base);
    if (btn[0]) snprintf(g_menu_button, sizeof(g_menu_button), "%s", btn);
    if (getenv("SIM_TRACE"))
        fprintf(stderr, "[menu] DEF type=%d count=%d bg=%s base=%s button=%s\n",
                tmp[0], tmp[2] | (tmp[3] << 8), bg, g_menu_base, g_menu_button);
}

/* G10/0x32 title hit rect: x,y,w,h u16 + label */
static void parse_title_item(Ins *in) {
    uint8_t tmp[260];
    uint32_t n = in->dlen < sizeof(tmp) - 1 ? in->dlen : (uint32_t)(sizeof(tmp) - 1);
    for (uint32_t i = 0; i < n; i++) tmp[i] = nibswap(in->data[i]);
    tmp[n] = 0;
    if (n < 8) return;
    int x = tmp[0] | (tmp[1] << 8);
    int y = tmp[2] | (tmp[3] << 8);
    int w = tmp[4] | (tmp[5] << 8);
    int h = tmp[6] | (tmp[7] << 8);
    char label[48];
    int k = 0;
    for (uint32_t i = 8; i < n && k < (int)sizeof(label) - 1; i++) {
        if (tmp[i] == 0 || tmp[i] == ',') break;
        label[k++] = (char)tmp[i];
    }
    label[k] = 0;
    if (!label[0]) return;
    int ti_seen = 0;
    for (int i = 0; i < g_ti_n; i++) {
        if (strcmp(g_ti[i].label, label) == 0) {
            g_ti[i].x = x; g_ti[i].y = y; g_ti[i].w = w; g_ti[i].h = h;
            ti_seen = 1;
            break;
        }
    }
    if (!ti_seen && g_ti_n < 8) {
        TitleItem *t = &g_ti[g_ti_n++];
        t->x = x; t->y = y; t->w = w; t->h = h;
        snprintf(t->label, sizeof(t->label), "%s", label);
    }
    /* register as a clickable menu item (menu_begin cleared g_mitems, so
       every menu definition pass needs its own entry even when the title
       item table already knows this label) */
    int found = 0;
    for (int i = 0; i < g_mnitems; i++) {
        if (g_mitems[i].kind == 2 && strcmp(g_mitems[i].label, label) == 0) {
            g_mitems[i].x = x; g_mitems[i].y = y; g_mitems[i].w = w; g_mitems[i].h = h;
            found = 1;
            break;
        }
    }
    if (!found) {
        MItem m;
        memset(&m, 0, sizeof(m));
        m.kind = 2;
        m.x = x; m.y = y; m.w = w; m.h = h;
        snprintf(m.label, sizeof(m.label), "%s", label);
        m.slot = g_menu_next_slot++;
        m.has_slot = 0; /* title items are not controlled by $map */
        menu_add(&m);
    }
}

/* G10/0x34: 16-bit key (payload[0] | payload[1]<<8) selects the element:
   0x2020 image button: 12 u16 + "hover_se,click_se,label"
          (u16: dst x,y, src x,y, w,h, 6 further layout fields)
   0x2030 variable value text: 13 u16 + "$gloNNN"
   0x2010 image widget: 6 u16 dst x,y, src x,y, w,h (sheet MENU_DEF button)
   0x3010 right-click / fallback label: string only */
static void parse_menu_item34(Ins *in) {
    uint8_t tmp[1024];
    uint32_t n = in->dlen < sizeof(tmp) - 1 ? in->dlen : (uint32_t)(sizeof(tmp) - 1);
    for (uint32_t i = 0; i < n; i++) tmp[i] = nibswap(in->data[i]);
    tmp[n] = 0;
    if (n < 2) return;
    uint16_t key = (uint16_t)(tmp[0] | (tmp[1] << 8));
    if (key == 0x2020 && n >= 26) {
        uint16_t w[12];
        for (int i = 0; i < 12; i++) w[i] = (uint16_t)(tmp[2 + i * 2] | (tmp[3 + i * 2] << 8));
        char *p = (char *)tmp + 26;
        char p0[32] = "", p1[32] = "", p2[64] = "";
        next_field(&p, p0, sizeof(p0), 0);
        next_field(&p, p1, sizeof(p1), 0);
        next_field(&p, p2, sizeof(p2), 1);
        MItem m;
        memset(&m, 0, sizeof(m));
        m.kind = 1;
        m.x = (int)(int16_t)w[0]; m.y = (int)(int16_t)w[1];
        m.sx = (int)w[2]; m.sy = (int)w[3];
        m.w = (int)w[4]; m.h = (int)w[5];
        snprintf(m.hover_se, sizeof(m.hover_se), "%s", p0);
        snprintf(m.click_se, sizeof(m.click_se), "%s", p1);
        snprintf(m.label, sizeof(m.label), "%s", p2);
        if (strcmp(m.label, "UseItem") == 0) m.special = 1;
        else if (strcmp(m.label, "status") == 0) m.special = 2;
        m.slot = g_menu_next_slot++;
        /* special map HUD buttons are not controlled by $map[slot] */
        m.has_slot = (m.special == 0) ? 1 : 0;
        menu_add(&m);
        if (getenv("SIM_TRACE"))
            fprintf(stderr, "[menu] item image dst=%d,%d src=%d,%d %dx%d se=%s/%s -> %s\n",
                    m.x, m.y, m.sx, m.sy, m.w, m.h, m.hover_se, m.click_se, m.label);
    } else if (key == 0x2030 && n >= 28) {
        uint16_t w[13];
        for (int i = 0; i < 13; i++) w[i] = (uint16_t)(tmp[2 + i * 2] | (tmp[3 + i * 2] << 8));
        MItem m;
        memset(&m, 0, sizeof(m));
        m.kind = 4;
        m.x = (int)(int16_t)w[0]; m.y = (int)(int16_t)w[1];
        m.w = (int)w[4]; m.h = (int)w[5];
        copy_clean(m.text, sizeof(m.text), (char *)tmp + 28, n - 28);
        m.slot = g_menu_next_slot++;
        m.has_slot = 1;
        menu_add(&m);
        if (getenv("SIM_TRACE"))
            fprintf(stderr, "[menu] item text x=%d y=%d text=%s\n", m.x, m.y, m.text);
    } else if (key == 0x2010 && n >= 14) {
        uint16_t w[6];
        for (int i = 0; i < 6; i++) w[i] = (uint16_t)(tmp[2 + i * 2] | (tmp[3 + i * 2] << 8));
        MItem m;
        memset(&m, 0, sizeof(m));
        m.kind = 5;
        m.x = (int)(int16_t)w[0]; m.y = (int)(int16_t)w[1];
        m.sx = (int)w[2]; m.sy = (int)w[3];
        m.w = (int)w[4]; m.h = (int)w[5];
        m.slot = g_menu_next_slot++;
        m.has_slot = 1;
        menu_add(&m);
        if (getenv("SIM_TRACE"))
            fprintf(stderr, "[menu] item img dst=%d,%d src=%d,%d %dx%d\n",
                    m.x, m.y, m.sx, m.sy, m.w, m.h);
    } else if (key == 0x3010 && n >= 3) {
        MItem m;
        memset(&m, 0, sizeof(m));
        m.kind = 9;
        copy_clean(m.label, sizeof(m.label), (char *)tmp + 2, n - 2);
        snprintf(g_menu_miss, sizeof(g_menu_miss), "%s", m.label);
        menu_add(&m);
        if (getenv("SIM_TRACE"))
            fprintf(stderr, "[menu] fallback label=%s\n", m.label);
    }
}

/* G10/0x33: 16-bit key selects the element:
   0x0010 text button: 8 u16 (dst x,y / src x,y / w,h + 2) + label
   0x1010 item slot anchor: slot id u16 + 17 u16 (x=w1, y=w2; w=w3...)
   0x0021 item icon definition: 8 u16 (src x,y,w,h + 4 fields) +
          "card,hover_se,card2,click_se,label"; the icon ordinal cycles
          modulo the anchors (copy 1..5 -> slot 1..5). */
static void parse_menu_item33(Ins *in) {
    uint8_t tmp[1024];
    uint32_t n = in->dlen < sizeof(tmp) - 1 ? in->dlen : (uint32_t)(sizeof(tmp) - 1);
    for (uint32_t i = 0; i < n; i++) tmp[i] = nibswap(in->data[i]);
    tmp[n] = 0;
    if (n < 2) return;
    uint16_t key = (uint16_t)(tmp[0] | (tmp[1] << 8));
    MItem m;
    memset(&m, 0, sizeof(m));
    if (key == 0x0010 && n >= 18) {
        uint16_t w[8];
        for (int i = 0; i < 8; i++) w[i] = (uint16_t)(tmp[2 + i * 2] | (tmp[3 + i * 2] << 8));
        m.kind = 3;
        m.x = (int)(int16_t)w[0]; m.y = (int)(int16_t)w[1];
        m.sx = (int)w[2]; m.sy = (int)w[3];
        m.w = (int)w[4]; m.h = (int)w[5];
        copy_clean(m.label, sizeof(m.label), (char *)tmp + 18, n - 18);
        m.slot = g_menu_next_slot++;
        m.has_slot = 1;
        menu_add(&m);
        if (getenv("SIM_TRACE"))
            fprintf(stderr, "[menu] item textbtn x=%d y=%d w=%d h=%d -> %s\n",
                    m.x, m.y, m.w, m.h, m.label);
    } else if (key == 0x1010 && n >= 38) {
        uint16_t w[18];
        for (int i = 0; i < 18; i++) w[i] = (uint16_t)(tmp[2 + i * 2] | (tmp[3 + i * 2] << 8));
        m.kind = 7;                    /* invisible slot anchor */
        m.special = (int)w[0];         /* slot id 1..20 */
        m.x = (int)(int16_t)w[1]; m.y = (int)(int16_t)w[2];
        m.slot = g_menu_next_slot++;
        m.has_slot = 1;
        menu_add(&m);
        if (g_anchor_n < 20) {
            g_anchor_x[g_anchor_n] = m.x;
            g_anchor_y[g_anchor_n] = m.y;
            g_anchor_n++;
        }
        if (getenv("SIM_TRACE"))
            fprintf(stderr, "[menu] item anchor id=%d x=%d y=%d\n", m.special, m.x, m.y);
    } else if (key == 0x0021 && n >= 18) {
        uint16_t w[8];
        for (int i = 0; i < 8; i++) w[i] = (uint16_t)(tmp[2 + i * 2] | (tmp[3 + i * 2] << 8));
        char *p = (char *)tmp + 18;
        char f0[64] = "", f1[32] = "", f2[64] = "", f3[32] = "", f4[64] = "";
        next_field(&p, f0, sizeof(f0), 0);
        next_field(&p, f1, sizeof(f1), 0);
        next_field(&p, f2, sizeof(f2), 0);
        next_field(&p, f3, sizeof(f3), 0);
        next_field(&p, f4, sizeof(f4), 1);
        m.kind = 6;
        m.sx = (int)(int16_t)w[0]; m.sy = (int)(int16_t)w[1];
        m.w = (int)w[2]; m.h = (int)w[3];
        if (g_anchor_n > 0) {
            int ai = g_icon_ord % g_anchor_n;
            m.x = g_anchor_x[ai];
            m.y = g_anchor_y[ai];
        }
        g_icon_ord++;
        snprintf(m.hover_se, sizeof(m.hover_se), "%s", f1);
        snprintf(m.click_se, sizeof(m.click_se), "%s", f3);
        snprintf(m.label, sizeof(m.label), "%s", f4);
        snprintf(m.text, sizeof(m.text), "%s", f0);
        m.slot = g_menu_next_slot++;
        m.has_slot = 1;
        menu_add(&m);
        if (getenv("SIM_TRACE"))
            fprintf(stderr, "[menu] item icon src=%d,%d %dx%d dst=%d,%d -> %s (%s/%s)\n",
                    m.sx, m.sy, m.w, m.h, m.x, m.y, m.label, f1, f3);
    }
}

int vm_menu_waiting(void) { return g_menu_waiting; }
int vm_menu_view_count(void) { return g_mnitems; }
const char *vm_menu_sheet(void) { return g_menu_button; }
void vm_menu_clear(void) {
    g_mnitems = 0;
    g_menu_pending = 0;
    g_menu_waiting = 0;
    g_menu_next_slot = 0;
    g_anchor_n = 0;
    g_icon_ord = 0;
    g_menu_miss[0] = 0;
}
void vm_set_glow_flags(int cb, int cd) { g_glow_cb = cb; g_glow_cd = cd; }

int vm_menu_view_get(int i, MenuItemView *o) {
    if (!o || i < 0 || i >= g_mnitems) return 0;
    MItem *m = &g_mitems[i];
    memset(o, 0, sizeof(*o));
    o->kind = m->kind;
    o->x = m->x; o->y = m->y; o->w = m->w; o->h = m->h;
    o->sx = m->sx; o->sy = m->sy;
    o->special = m->special;
    o->slot = m->slot;
    snprintf(o->label, sizeof(o->label), "%s", m->label);
    snprintf(o->hover_se, sizeof(o->hover_se), "%s", m->hover_se);
    snprintf(o->click_se, sizeof(o->click_se), "%s", m->click_se);
    snprintf(o->text, sizeof(o->text), "%s", m->text);
    int vis = 1;
    if (m->kind == 7 || m->kind == 9) vis = 0;   /* anchors / fallback labels */
    else if (m->kind == 2) vis = 1;
    else {
        if (m->has_slot && m->slot >= 0 && m->slot < 100 && g_vars[2][m->slot] == 0) vis = 0;
        /* kind1/3 special buttons (UseItem/status) are defined by map menus
           (0x34/0x2020) and stay visible even while g_glow_cb/cd are 0; the
           flags only control the persistent HUD overlay (90_MAP00 sets them
           to 1 outside menus, map menus clear them before redefining the
           same buttons as menu items). */
        if (m->kind == 4 && !g_glow_cd) vis = 0;
    }
    o->visible = vis;
    return 1;
}

int vm_menu_pick(int idx) {
    if (idx < 0 || idx >= g_mnitems || !g_cur) return 0;
    MItem *m = &g_mitems[idx];
    if (!m->label[0]) return 0;
    int pos = find_label(g_cur, m->label);
    if (pos < 0) return 0;
    g_ip = pos;
    vm_menu_clear();
    return 1;
}

int vm_menu_back(void) {
    /* right-click / cancel: jump to the G10/0x34 0x3010 fallback label
       recorded for the current menu (e.g. UseItem00 "return999"). */
    if (!g_cur || !g_menu_miss[0]) return 0;
    char miss[64];
    snprintf(miss, sizeof(miss), "%s", g_menu_miss);
    int pos = find_label(g_cur, miss);
    vm_menu_clear();
    if (pos < 0) return 0;
    g_ip = pos;
    if (getenv("SIM_TRACE")) fprintf(stderr, "[menu] back -> %s\n", miss);
    return 1;
}

int vm_status_close(void) {
    /* dismiss the modal status (侵食度) overlay: remove the Sishokudo
       silhouette layers and pop the suspended miniscenario3 frame so the
       caller script resumes right after its CALL miniscenario3 */
    for (int i = 0; i < ANIM_MAX; i++) {
        if (g_anims[i].used && strncmp(g_anims[i].name, "Sishokudo", 9) == 0)
            memset(&g_anims[i], 0, sizeof(g_anims[i]));
    }
    if (g_cur && strcmp(g_cur->name, "miniscenario3") == 0) {
        g_finished = 0;
        stack_pop();
        return 1;
    }
    return 0;
}

int vm_title_count(void) { return g_ti_n; }

void vm_title_rect(int i, int *x, int *y, int *w, int *h) {
    if (i < 0 || i >= g_ti_n) return;
    *x = g_ti[i].x; *y = g_ti[i].y; *w = g_ti[i].w; *h = g_ti[i].h;
}

const char *vm_title_label(int i) {
    return (i >= 0 && i < g_ti_n) ? g_ti[i].label : "";
}

void vm_title_pick(int idx) {
    if (idx < 0 || idx >= g_ti_n || !g_cur) return;
    int pos = find_label(g_cur, g_ti[idx].label);
    if (pos >= 0) g_ip = pos;
}

static uint8_t g_choice_raw[12];

void vm_choose(int idx) {
    if (idx < 0 || idx >= 12) return;
    int i = idx;
    (void)g_choice_raw;
    (void)i;
    const char *lab = g_choice_labels[idx];
    if (!lab || !lab[0]) return;
    int pos = find_label(g_cur, lab);
    if (pos >= 0) g_ip = pos;
}

int vm_set_entry(const char *name) {
    Script *sc = load_script(name);
    if (!sc) return 0;
    g_cur = sc;
    g_ip = 0;
    g_sp = 0;
    g_read_row = 0;
    g_finished = 0;
    g_bg_mode = 0;
    g_gal_active = 0;
    g_gal_yield = 0;
    g_gal_wait_mus = 0;
    g_gal_n = 0;
    g_gal_nav[0] = 0;
    g_gal_scene[0] = 0;
    g_replay_active = 0;
    g_replay_base_sp = 0;
    g_charaview_active = 0;
    anim_clear();
    vm_menu_clear();
    g_glow_cb = 0;
    g_glow_cd = 0;
    /* reset new overlay/effect state */
    g_efx_name[0] = 0; g_efx_tag = 0;
    g_time_name[0] = 0; g_time_show = 0;
      g_glow_var[0] = 0; g_glow_show = 0; g_glow_val = 0;
    g_glow_disp = 0.0f; g_glow_from = 0.0f; g_glow_anim = 0;
    g_item_cap_slot = -1;
    g_flash_active = 0;
    g_shake_strength = 0;
    return 1;
}

const char *vm_cur_script(void) {
    return g_cur ? g_cur->name : "?";
}

const char *vm_menu_base(void) { return g_menu_base; }
const char *vm_menu_button(void) { return g_menu_button; }
const char *vm_menu_bg(void) { return g_menu_bg; }
const char *vm_bg_name(void) { return g_bg_name; }
int vm_bg_mode(void) { return g_bg_mode; }
const char *vm_fx_name(void) { return g_fx_name; }
/* Remove the G20/0x0008 effect layer once its duration has elapsed. */
void vm_fx_end(void) { g_fx_name[0] = 0; g_fx_arg[0] = 0; }
const int *vm_fx_args(void) { return g_fx_arg; }
unsigned vm_cg_anim_serial(void) { return g_cg_anim_serial; }
int vm_cg_anim_get(char *name, size_t nsz, int *x1, int *y1, int *x2, int *y2,
                   int *sx1, int *sy1, int *sx2, int *sy2, int *dur, int *kind) {
    if (!g_cg_anim_active) return 0;
    if (name && nsz) snprintf(name, nsz, "%s", g_cg_anim_name);
    if (x1) *x1 = g_cg_anim_x1;
    if (y1) *y1 = g_cg_anim_y1;
    if (x2) *x2 = g_cg_anim_x2;
    if (y2) *y2 = g_cg_anim_y2;
    if (sx1) *sx1 = g_cg_anim_s1;
    if (sy1) *sy1 = g_cg_anim_s2;
    if (sx2) *sx2 = g_cg_anim_s3;
    if (sy2) *sy2 = g_cg_anim_s4;
    if (dur) *dur = g_cg_anim_dur;
    if (kind) *kind = g_cg_anim_kind;
    return 1;
}
int vm_shake_slot_get(int idx, int *active, int *xs, int *xe, int *ys, int *ye,
                      int *dur, int *count, int *mode6, unsigned *serial) {
    if (idx < 0 || idx >= 10) return 0;
    ShakeSlot *s = &g_shake[idx];
    if (active) *active = s->active;
    if (xs) *xs = s->xs;
    if (xe) *xe = s->xe;
    if (ys) *ys = s->ys;
    if (ye) *ye = s->ye;
    if (dur) *dur = s->dur;
    if (count) *count = s->count;
    if (mode6) *mode6 = s->mode6;
    if (serial) *serial = s->serial;
    return s->active;
}
const char *vm_efx_name(void) { return g_efx_tag ? g_efx_name : ""; }
int vm_efx_tag(void) { return g_efx_tag; }
const char *vm_time_name(void) { return g_time_name; }
int vm_time_show(void) { return g_time_show; }
const char *vm_glow_var(void) { return g_glow_var; }
int vm_glow_show(void) { return g_glow_show; }
/* displayed gauge value: linear tween toward g_glow_val over g_glow_dur
   (real exe 0x457c30 starts a 2000 ms tween via 0x4172b0(0x7d0); the fill
   visibly grows/shrinks over ~2 s in the Lutris capture). */
float vm_glow_value_f(void) {
    if (!g_glow_anim) return g_glow_disp;
    uint64_t now = mono_ms();
    uint64_t el = now >= g_glow_t0 ? now - g_glow_t0 : 0;
    uint32_t dur = g_glow_dur ? g_glow_dur : 2000;
    float p = (float)el / (float)dur;
    if (p >= 1.0f) {
        g_glow_disp = (float)g_glow_val;
        g_glow_anim = 0;
        return g_glow_disp;
    }
    if (p < 0.0f) p = 0.0f;
    g_glow_disp = g_glow_from + ((float)g_glow_val - g_glow_from) * p;
    return g_glow_disp;
}
int vm_glow_value(void) {
    float d = vm_glow_value_f();
    int v = (int)(d + 0.5f);
    return v < 0 ? 0 : (v > 100 ? 100 : v);
}
int vm_glow_rev(void) { return g_glow_rev; }
int vm_hud_show(int which) { return which == 0 ? g_glow_cb : (which == 1 ? g_glow_cd : 0); }
int vm_seen_get(const char *name) {
    if (!name) return -1;
    seen_load();
    int i = seen_find(g_seen_cg, g_seen_cg_n, name);
    if (i >= 0) return g_seen_cg[i].on ? 1 : 0;
    i = seen_find(g_seen_hsc, g_seen_hsc_n, name);
    if (i >= 0) return g_seen_hsc[i].on ? 1 : 0;
    return 0;
}
/* savedata.000 system-save bridge: copy the seen tables to/from the raw
   official $hsc[2000] / $cgv[5000] banks. */
void vm_seen_store_system(unsigned char *hsc, unsigned char *cgv) {
    seen_load();
    if (hsc) {
        for (int i = 0; i < g_seen_hsc_n && i < 2000; i++) g_vars[5][i] = g_seen_hsc[i].on;
        memcpy(hsc, g_vars[5], 2000);
    }
    if (cgv) {
        for (int i = 0; i < g_seen_cg_n && i < 5000; i++) g_vars[6][i] = g_seen_cg[i].on;
        memcpy(cgv, g_vars[6], 5000);
    }
}
void vm_seen_load_system(const unsigned char *hsc, const unsigned char *cgv) {
    seen_load();
    if (hsc) memcpy(g_vars[5], hsc, 2000);
    if (cgv) memcpy(g_vars[6], cgv, 5000);
    for (int i = 0; i < g_seen_hsc_n && i < 2000; i++) g_seen_hsc[i].on = g_vars[5][i] ? 1 : 0;
    for (int i = 0; i < g_seen_cg_n && i < 5000; i++) g_seen_cg[i].on = g_vars[6][i] ? 1 : 0;
    seen_save();
}
/* 0x42e0e0: fild seen / total * 100.0, fistp with truncation (floor) */
int vm_cg_percent(void) {
    seen_load();
    if (g_seen_cg_n <= 0) return 0;
    int seen = 0;
    for (int i = 0; i < g_seen_cg_n; i++) if (g_seen_cg[i].on) seen++;
    return (int)((long long)seen * 100 / g_seen_cg_n);
}
int vm_cg_seen_total(int *seen, int *total) {
    seen_load();
    int c = 0;
    for (int i = 0; i < g_seen_cg_n; i++) if (g_seen_cg[i].on) c++;
    if (seen) *seen = c;
    if (total) *total = g_seen_cg_n;
    return g_seen_cg_n;
}
int vm_rnd_val(void) { return g_rnd_val[0]; }
int vm_gallery_active(void) { return g_gal_active; }
int vm_charaview_active(void) { return g_charaview_active; }
void vm_charaview_close(void) { g_charaview_active = 0; }
int vm_replay_active(void) { return g_replay_active; }
int vm_gallery_count(void) { return g_gal_n; }
int vm_gallery_item(int i, int *type, int *x1, int *y1, int *x2, int *y2,
                    char *names, size_t nsz) {
    if (i < 0 || i >= g_gal_n) return 0;
    GalItem *g = &g_gal_items[i];
    if (type) *type = g->type;
    if (x1) *x1 = g->x1; if (y1) *y1 = g->y1;
    if (x2) *x2 = g->x2; if (y2) *y2 = g->y2;
    if (names && nsz) snprintf(names, nsz, "%s", g->names);
    return 1;
}
const char *vm_gallery_asset(int i) {
    return (i >= 0 && i < 4) ? g_gal_assets[i] : "";
}
/* Story-flow type22 cells carry "key,script" (both fields normally equal;
   one upstream cell has "03_12,03_13" so keep them separate). */
static void flow_fields(const char *names, char *key, size_t kn, char *script, size_t sn) {
    const char *c = names ? strchr(names, ',') : NULL;
    if (!names) { key[0] = script[0] = 0; return; }
    size_t kl = c ? (size_t)(c - names) : strlen(names);
    if (kl >= kn) kl = kn - 1;
    memcpy(key, names, kl); key[kl] = 0;
    const char *t = c ? c + 1 : names;
    size_t tl = strlen(t);
    if (tl >= sn) tl = sn - 1;
    memcpy(script, t, tl); script[tl] = 0;
    if (!script[0]) snprintf(script, sn, "%s", key);
}

int vm_gallery_counts(int i, int *seen, int *total) {
    if (i < 0 || i >= g_gal_n) return 0;
    if (seen) *seen = g_gal_items[i].seen;
    if (total) *total = g_gal_items[i].total;
    return 1;
}
/* hit-test gallery: type1 button sets pending nav label; returns 1 if click
   was consumed (button or thumbnail; thumbnail viewer still pending). */
int vm_gallery_click(int mx, int my) {
    if (!g_gal_active) return 0;
    if (getenv("SIM_TRACE")) fprintf(stderr, "[gallery] click at %d,%d items=%d\n", mx, my, g_gal_n);
    for (int i = g_gal_n - 1; i >= 0; i--) {
        GalItem *g = &g_gal_items[i];
        if (g->type == 2 || g->x2 <= g->x1 || g->y2 <= g->y1) continue;
        if (mx < g->x1 || mx > g->x2 || my < g->y1 || my > g->y2) continue;
        if (g->type == 1) {
            snprintf(g_gal_nav, sizeof(g_gal_nav), "%s", g->names);
            if (getenv("SIM_TRACE")) fprintf(stderr, "[gallery] nav -> %s\n", g_gal_nav);
            return 1;
        }
        if (g->type == 10) {
            if (getenv("SIM_TRACE")) fprintf(stderr, "[gallery] click CG %s\n", g->names);
            return 1; /* fullscreen viewer pending a real reference capture */
        }
        if (g->type == 22) {
            /* STORY FLOW node (view FLOW01..09): first field is the [HSC]
               unlock key checked via exe 0x42e180; second field is the scene
               script replayed by object 0x900110. */
            char fkey[96], fscr[96];
            flow_fields(g->names, fkey, sizeof(fkey), fscr, sizeof(fscr));
            int seen = seen_get_hsc(fkey) ? 1 : 0;
            g->seen = seen;
            if (!seen) {
                if (getenv("SIM_TRACE"))
                    fprintf(stderr, "[gallery] flow locked key=%s script=%s\n", fkey, fscr);
                return 1;
            }
            snprintf(g_gal_scene, sizeof(g_gal_scene), "%s", fscr);
            if (getenv("SIM_TRACE"))
                fprintf(stderr, "[gallery] flow replay key=%s script=%s\n", fkey, fscr);
            return 1;
        }
        if (g->type == 20) {
            /* HSCENE entry: unlocked -> replay script by name (official
               0x900110 click -> 0x425aa0 push + 0x425ac0 start); locked ->
               swallow the click. */
            int seen = seen_get_hsc(g->names);
            g->seen = seen ? 1 : 0;
            if (!seen) {
                if (getenv("SIM_TRACE")) fprintf(stderr, "[gallery] scene locked %s\n", g->names);
                return 1;
            }
            snprintf(g_gal_scene, sizeof(g_gal_scene), "%s", g->names);
            if (getenv("SIM_TRACE")) fprintf(stderr, "[gallery] scene replay %s\n", g->names);
            return 1;
        }
        return 1;
    }
    return 0;
}
/* Consume the pending HSCENE replay request set by vm_gallery_click().
   Returns the script name and tears down the gallery modal so the host can
   vm_call_script() it on top of the paused view script. */
const char *vm_gallery_take_scene(void) {
    static char nm[64];
    if (!g_gal_scene[0]) return NULL;
    snprintf(nm, sizeof(nm), "%s", g_gal_scene);
    g_gal_scene[0] = 0;
    g_gal_active = 0;
    g_gal_yield = 0;
    g_gal_wait_mus = 0;
    g_gal_n = 0;
    g_gal_nav[0] = 0;
    g_replay_active = 1;
    g_replay_base_sp = g_sp;
    return nm;
}
static void gallery_clear_items(void) { g_gal_n = 0; }
static void gallery_parse_names(char *dst, size_t dsz, const char *src) {
    snprintf(dst, dsz, "%s", src ? src : "");
}
int vm_take_cursor_warp(int *x, int *y) {
    if (!g_warp_pending) return 0;
    if (x) *x = g_warp_x;
    if (y) *y = g_warp_y;
    g_warp_pending = 0;
    return 1;
}
int vm_hud_rect(int which, int *x, int *y, int *w, int *h) {
    if (which < 0 || which > 1) return 0;
    if (x) *x = g_hud_rect[which][0];
    if (y) *y = g_hud_rect[which][1];
    if (w) *w = g_hud_rect[which][2];
    if (h) *h = g_hud_rect[which][3];
    return 1;
}
int vm_item_cap_slot(void) { return g_item_cap_slot; }
void vm_set_capture_cb(void (*cb)(int slot)) { g_capture_cb = cb; }
void vm_set_internal_load_cb(int (*cb)(int slot)) { g_internal_load_cb = cb; }
int vm_dummy_block(void) { return g_dummy_block; }
int vm_roulette_state(int *elapsed_ms, int *result, const char **name) {
    if (!g_roulette_active) return 0;
    if (elapsed_ms) *elapsed_ms = (int)(mono_ms() - (uint64_t)g_roulette_t0);
    if (result) *result = g_roulette_result;
    if (name) *name = g_roulette_name;
    return 1;
}

/* active full-screen flash from G20/0x0190 / 0x0191: returns 1 while active */
int vm_flash_get(float *r, float *g, float *b, float *alpha) {
    if (!g_flash_active) return 0;
    int d0 = g_flash_d[0], d1 = g_flash_d[1], d2 = g_flash_d[2];
    if (d0 < 0) d0 = 0;
    if (d1 < 0) d1 = 0;
    if (d2 < 0) d2 = 0;
    int total = d0 + d1 + d2;
    if (total <= 0) total = 120;
    uint64_t el = mono_ms() >= g_flash_t0 ? mono_ms() - g_flash_t0 : 0;
    if (el >= (uint64_t)total) { g_flash_active = 0; return 0; }
    float a;
    if (el < (uint64_t)d0) a = d0 > 0 ? (float)el / (float)d0 : 1.0f;
    else if (el < (uint64_t)(d0 + d1)) a = 1.0f;
    else a = d2 > 0 ? 1.0f - (float)(el - d0 - d1) / (float)d2 : 0.0f;
    if (a < 0) a = 0;
    if (a > 1) a = 1;
    if (r) *r = g_flash_rgb[0] / 255.0f;
    if (g) *g = g_flash_rgb[1] / 255.0f;
    if (b) *b = g_flash_rgb[2] / 255.0f;
    if (alpha) *alpha = a * 0.9f;
    return 1;
}

/* active screen shake from G20/0x019a (payload mode,strength) */
int vm_shake_get(float *dx, float *dy) {
    if (g_shake_strength <= 0) return 0;
    uint64_t dur = 300 + (uint64_t)g_shake_strength * 20;
    uint64_t el = mono_ms() >= g_shake_t0 ? mono_ms() - g_shake_t0 : 0;
    if (el >= dur) { g_shake_strength = 0; return 0; }
    float p = 1.0f - (float)el / (float)dur;
    float amp = (float)g_shake_strength * 8.0f * p;
    /* oscillating offset (angle sweeps like the exe's sin/cos shake layer) */
    float ang = (float)el * 0.055f + (g_shake_mode ? 0.7f : 0.0f);
    if (dx) *dx = sinf(ang) * amp;
    if (dy) *dy = cosf(ang * 1.31f) * amp * 0.65f;
    return 1;
}
int vm_char_count(void) { return g_char_n; }
void vm_char_get(int i, char *name, size_t nsz, float *x, float *sx, float *sy) {
    if (i < 0 || i >= g_char_n) return;
    snprintf(name, nsz, "%s", g_chars[i].name);
    if (x) *x = g_chars[i].x;
    if (sx) *sx = g_chars[i].sx;
    if (sy) *sy = g_chars[i].sy;
}

int vm_win_style(void) { return g_win_style; }
void vm_set_win_style(int s) { if (s >= 0 && s <= 2) g_win_style = s; }

int vm_stack_depth(void) { return g_sp; }

int vm_cur_ip(void) { return g_ip; }
int vm_cur_ins_count(void) { return g_cur ? g_cur->n_ins : 0; }
const char *vm_stack_script(int i) {
    if (i < 0 || i >= g_sp || !g_stack[i].s) return "";
    return g_stack[i].s->name;
}
int vm_stack_ip(int i) {
    if (i < 0 || i >= g_sp) return -1;
    return g_stack[i].ip;
}

/* short printable summary of one instruction for the debug overlay */
static void trace_ascii(const uint8_t *raw, uint32_t n, char *out, size_t osz) {
    size_t j = 0;
    for (uint32_t i = 0; i < n && j + 1 < osz; i++) {
        uint8_t c = raw[i];
        if (c >= 0x20 && c < 0x7f) out[j++] = (char)c;
    }
    out[j] = 0;
}

static void trace_desc(const Ins *in, char *out, size_t osz) {
    if (!osz) return;
    out[0] = 0;
    if (in->dlen == 0) return;
    uint8_t raw[256];
    uint32_t n = in->dlen < sizeof(raw) ? in->dlen : (uint32_t)sizeof(raw);
    swap_into(in->data, n, raw);
    if (in->g == 0x00 && in->op != 0x50) {
        char full[384];
        if (decode_utf8(in->data, in->dlen, full, sizeof(full))) {
            clean_text(full, out, osz);
            for (char *q = out; *q; q++)
                if (*q == '\n' || *q == '\r' || *q == '\t') *q = ' ';
        }
        return;
    }
    if (in->g == 0x10) {
        if (in->op == 0x01 || in->op == 0x02) {
            if (n > 2) trace_ascii(raw + 2, n - 2, out, osz);
        } else if (in->op == 0x04) {
            if (n > 8) trace_ascii(raw + 8, n - 8, out, osz);
        } else if (in->op == 0x14) {
            char full[384];
            uint32_t ln = in->dlen > 3 ? in->dlen - 3 : 0;
            if (ln && decode_utf8(in->data + 3, ln, full, sizeof(full))) {
                for (char *q = full; *q; q++)
                    if (*q == '\n' || *q == '\r' || *q == '\t') *q = ' ';
                snprintf(out, osz, "%s", full);
            }
        }
        return;
    }
    if (in->g == 0x20) {
        if (in->op == 0x006e && n > 26) {
            trace_ascii(raw + 26, n - 26, out, osz);
            return;
        }
        if (in->op == 0x00c8) {
            snprintf(out, osz, "clear chara list");
            return;
        }
        if (in->op == 0x000c && n > 21) { trace_ascii(raw + 21, n - 21, out, osz); return; }
        if (in->op == 0x006b && n > 23) { trace_ascii(raw + 23, n - 23, out, osz); return; }
        if (in->op == 0x012c && n > 3) { trace_ascii(raw + 3, n - 3, out, osz); return; }
        if (in->op == 0x0262) { snprintf(out, osz, "shake slot=%u", n ? raw[0] : 0); return; }
        if ((in->op == 0x0000 || in->op == 0x0002) && n > 2)
            trace_ascii(raw + 2, n - 2, out, osz);
        else if (in->op == 0x0008 && n > 12)
            trace_ascii(raw + 12, n - 12, out, osz);
        else
            trace_ascii(raw, n, out, osz);
        return;
    }
    if (in->g == 0x30) {
        if (in->op == 0x0002 && n >= 2) {
            unsigned v = (unsigned)raw[0] | ((unsigned)raw[1] << 8);
            snprintf(out, osz, "vol=%u", v);
            return;
        }
        uint32_t off = (in->op == 0x0000 || in->op == 0x00c8 || in->op == 0x012c ||
                        in->op == 0x012d || in->op == 0x0130 || in->op == 0x0191) ? 4 : 0;
        if (n > off) trace_ascii(raw + off, n - off, out, osz);
        return;
    }
    if (in->g == 0x40) {
        trace_ascii(raw, n, out, osz);
        return;
    }
    if (in->g == 0x50) {
        if ((in->op == 0x28 || in->op == 0x29) && n >= 4) {
            unsigned ms = (unsigned)raw[0] | ((unsigned)raw[1] << 8) |
                          ((unsigned)raw[2] << 16) | ((unsigned)raw[3] << 24);
            snprintf(out, osz, "wait %u ms", ms);
        } else if (in->op == 0x00) snprintf(out, osz, "clear $tmp/$glo/$map");
        else if (in->op == 0x03) snprintf(out, osz, "set/clear all CG/HSC seen flags");
        else if (in->op == 0x01 && n >= 7) {
            unsigned idx = (unsigned)raw[3] | ((unsigned)raw[4] << 8);
            unsigned rv = (unsigned)raw[5] | ((unsigned)raw[6] << 8);
            snprintf(out, osz, "%s[%u] op%u %s[%u]", vm_var_bank_name(raw[1]), idx,
                     raw[0], raw[2] ? vm_var_bank_name(raw[2]) : "const", rv);
        } else if (in->op == 0x15) {
            char full[192];
            if (decode_utf8(in->data, in->dlen, full, sizeof(full))) snprintf(out, osz, "%s", full);
        }
        return;
    }
}

static void parse_gfx(Ins *in) {
    uint8_t tmp[4096];
    uint32_t n = in->dlen < sizeof(tmp) - 1 ? in->dlen : (uint32_t)(sizeof(tmp) - 1);
    for (uint32_t i = 0; i < n; i++) tmp[i] = nibswap(in->data[i]);
    tmp[n] = 0;
    if (in->op == 0x0000 || in->op == 0x0002 || in->op == 0x0001) {
        /* op0: change BG (full transition); exe 0x42831d calls 0x41a990
           (clears every static 0xcb character slot) before loading the new
           background.  op2 jumps to 0x428325 past that call, so CG frame
           swaps keep the character list.  op1 ("GFX01", exe 0x4283f0) is
           the scene flashback/CG variant: payload = u16 mode + u8 style +
           name at +3; it also calls 0x41a990 and swaps the background (used
           by N0_0040_012[4] G20/0001 fm_005_0003 etc.). */
        if (in->op != 0x0002) {
            anim_clear_layers();
            g_char_n = 0;
            g_dummy_block = 0;
        }
        int name_off = (in->op == 0x0001) ? 3 : 2;
        if ((int)n > name_off) {
            g_bg_mode = (int)(tmp[0] | (tmp[1] << 8));
            if (in->op == 0x0002) g_bg_mode = 0x0001; /* immediate frame swap */
            if (in->op == 0x0001) {
                /* GFX01 style byte: 1 = sepia/monochrome flashback filter.
                   Encode in bit 8 of the saved bg mode so snapshots keep it. */
                int style = tmp[2];
                g_bg_mode = 1 | (style ? 0x100 : 0);
            }
            snprintf(g_bg_name, sizeof(g_bg_name), "%s", (char *)tmp + name_off);
            seen_mark_cg(g_bg_name); /* CG image shown -> mark [HCG] entry seen */
            /* G20/0x0008 effect layer: the vertical scroll variant (mode 2,
               title1 opening) keeps running for its full duration while the
               script switches the background underneath (wh -> title1_2 ->
               title2 within ~1s of starting the 30s scroll); other effect
               images are removed by a BG change as before. */
            if (!(g_fx_arg[0] == 2)) g_fx_name[0] = 0;
            g_cg_anim_active = 0; /* ...and clears G20/000c animated CG layers (0x41aca0) */
            g_cg_anim_name[0] = 0;
            char msg[96];
            snprintf(msg, sizeof(msg), "BG %s", g_bg_name);
            info(msg);
            if (getenv("SIM_TRACE"))
                fprintf(stderr, "[gfx] op=%04x mode=%d style=%d bg=%s\n",
                        in->op, g_bg_mode, in->op == 0x0001 ? tmp[2] : 0, g_bg_name);
        }
    } else if (in->op == 0x000c) {
        /* G20/000c animated CG / background layer.  Clears the layer set and
           installs the named image (fm_* filemacro layers or a Bgrd asset)
           with tweened position/scale over dur ms. */
        if (n >= 21) {
            g_cg_anim_x1 = (int16_t)(tmp[3] | (tmp[4] << 8));
            g_cg_anim_y1 = (int16_t)(tmp[5] | (tmp[6] << 8));
            g_cg_anim_x2 = (int16_t)(tmp[7] | (tmp[8] << 8));
            g_cg_anim_y2 = (int16_t)(tmp[9] | (tmp[10] << 8));
            g_cg_anim_s1 = (int)(tmp[11] | (tmp[12] << 8));
            g_cg_anim_s2 = (int)(tmp[13] | (tmp[14] << 8));
            g_cg_anim_s3 = (int)(tmp[15] | (tmp[16] << 8));
            g_cg_anim_s4 = (int)(tmp[17] | (tmp[18] << 8));
            g_cg_anim_dur = (int)(tmp[19] | (tmp[20] << 8));
            snprintf(g_cg_anim_name, sizeof(g_cg_anim_name), "%s", (char *)tmp + 21);
            g_cg_anim_active = g_cg_anim_name[0] != 0;
            g_cg_anim_kind = 1;
            g_cg_anim_serial++;
            seen_mark_cg(g_cg_anim_name);
            if (getenv("SIM_TRACE"))
                fprintf(stderr, "[gfx] CG_ANIM %s (%d,%d)->(%d,%d) s=%d,%d,%d,%d dur=%d\n",
                        g_cg_anim_name, g_cg_anim_x1, g_cg_anim_y1, g_cg_anim_x2,
                        g_cg_anim_y2, g_cg_anim_s1, g_cg_anim_s2, g_cg_anim_s3,
                        g_cg_anim_s4, g_cg_anim_dur);
        }
    } else if (in->op == 0x012c) {
        /* movie playback: [u8 flag][u16 arg][file name at +3] (movie01.mpg).
           Exe 0x42b17f -> 0x458cc0 opens an MPEG player and blocks in engine
           mode 0xf200 until playback ends. */
        if (n > 3) {
            snprintf(g_movie_name, sizeof(g_movie_name), "%s", (char *)tmp + 3);
            g_movie_flag = (int)(unsigned char)tmp[0];
            g_movie_arg = (int)(tmp[1] | (tmp[2] << 8));
            g_movie_pending = 1;
            if (getenv("SIM_TRACE"))
                fprintf(stderr, "[gfx] MOVIE %s flag=%d arg=%d\n",
                        g_movie_name, g_movie_flag, g_movie_arg);
        }
    } else if (in->op == 0x0262) {
        /* 10-slot shake/tween controller (exe 0x42b580 -> 0x45a9b0/0x45aaf0):
           [u8 slot] + words xs,ys,xe,ye,dur,count + u8 mode6 at +12. */
        if (n >= 13) {
            int slot = (int)(unsigned char)tmp[0];
            if (slot < 0 || slot >= 10) slot = 0;
            ShakeSlot *sh = &g_shake[slot];
            sh->active = 1;
            sh->xs = (int16_t)(tmp[1] | (tmp[2] << 8));
            sh->ys = (int16_t)(tmp[3] | (tmp[4] << 8));
            sh->xe = (int16_t)(tmp[5] | (tmp[6] << 8));
            sh->ye = (int16_t)(tmp[7] | (tmp[8] << 8));
            sh->dur = (int)(tmp[9] | (tmp[10] << 8));
            sh->count = (int)(unsigned char)tmp[11];
            sh->mode6 = (int)(unsigned char)tmp[12];
            sh->serial = ++g_shake_serial;
            if (getenv("SIM_TRACE"))
                fprintf(stderr, "[gfx] SHAKE slot=%d xs=%d ys=%d xe=%d ye=%d dur=%d count=%d mode=%d\n",
                        slot, sh->xs, sh->ys, sh->xe, sh->ye, sh->dur, sh->count, sh->mode6);
        }
    } else if (in->op == 0x006b) {
        /* G20/006b chara-layer variant of 000c (exe 0x42a06e): u16 mode,
           u8 kind, u16 pad, i16 x1,y1,x2,y2, u16 s1..s4, u16 dur, name at
           +23 (charafilemacro e.g. fm_C01a_03_0_0_0_02). */
        if (n >= 23) {
            g_cg_anim_x1 = (int16_t)(tmp[5] | (tmp[6] << 8));
            g_cg_anim_y1 = (int16_t)(tmp[7] | (tmp[8] << 8));
            g_cg_anim_x2 = (int16_t)(tmp[9] | (tmp[10] << 8));
            g_cg_anim_y2 = (int16_t)(tmp[11] | (tmp[12] << 8));
            g_cg_anim_s1 = (int)(tmp[13] | (tmp[14] << 8));
            g_cg_anim_s2 = (int)(tmp[15] | (tmp[16] << 8));
            g_cg_anim_s3 = (int)(tmp[17] | (tmp[18] << 8));
            g_cg_anim_s4 = (int)(tmp[19] | (tmp[20] << 8));
            g_cg_anim_dur = (int)(tmp[21] | (tmp[22] << 8));
            snprintf(g_cg_anim_name, sizeof(g_cg_anim_name), "%s", (char *)tmp + 23);
            g_cg_anim_active = g_cg_anim_name[0] != 0;
            g_cg_anim_kind = 2;
            g_cg_anim_serial++;
            if (getenv("SIM_TRACE"))
                fprintf(stderr, "[gfx] CG_ANIM(006b) %s (%d,%d)->(%d,%d) s=%d,%d,%d,%d dur=%d\n",
                        g_cg_anim_name, g_cg_anim_x1, g_cg_anim_y1, g_cg_anim_x2,
                        g_cg_anim_y2, g_cg_anim_s1, g_cg_anim_s2, g_cg_anim_s3,
                        g_cg_anim_s4, g_cg_anim_dur);
        }
    } else if (in->op == 0x006e) {
        /* animated sprite layer: 13 x i16 + name */
        anim_set(tmp, n);
    } else if (in->op == 0x0066) {
        /* dummy button layer (exe 0x429121): payload [u16][u8][5 x i16]
           + name at +13 (e.g. "dummy_button"); creates an invisible/blocking
           layer in harness/tool UI (TakeItem00 / miniscenario2).  No visual
           asset or text, so record it for trace without disturbing layers. */
        int layer = (n > 6) ? (tmp[6] & 0xff) + 5 : 5;
        g_dummy_block = 1;
        int f0 = n >= 5 ? (int16_t)(tmp[3] | (tmp[4] << 8)) : 0;
        int f1 = n >= 7 ? (int16_t)(tmp[5] | (tmp[6] << 8)) : 0;
        int f2 = n >= 9 ? (int16_t)(tmp[7] | (tmp[8] << 8)) : 0;
        int f3 = n >= 11 ? (int16_t)(tmp[9] | (tmp[10] << 8)) : 0;
        int f4 = n >= 13 ? (int16_t)(tmp[11] | (tmp[12] << 8)) : 0;
        char nm[64] = "";
        if (n > 13) snprintf(nm, sizeof(nm), "%s", (char *)tmp + 13);
        if (getenv("SIM_TRACE"))
            fprintf(stderr, "[gfx] dummy_button layer=%d geom=%d,%d,%d,%d,%d name=%s\n",
                    layer, f0, f1, f2, f3, f4, nm[0] ? nm : "-");
    } else if (in->op == 0x00c8) {
        /* clears the current static character list (set by 0xcb).  0x6e
           animated layers keep playing: in N0_0100_014 0x6e comes at
           [229]/[230], 0xc8 at [234] one ms later and the slides are shown
           over the narration that follows. */
        g_char_n = 0;
        g_dummy_block = 0;
        anim_clear_layers();   /* exe 0x429d59 calls 0x41a990 (skips protected slot) */
    } else if (in->op == 0x0008) {
        /* special effect / eyecatch layer: 6 u16 args + image name at +12 */
        if (n > 12) {
            for (int i = 0; i < 6; i++) g_fx_arg[i] = (int)(tmp[i * 2] | (tmp[i * 2 + 1] << 8));
            snprintf(g_fx_name, sizeof(g_fx_name), "%s", (char *)tmp + 12);
            /* G20/0x0008 eyecatch FX images can be registered [HCG] CGs
               (e.g. fm_003_0001 in 00_03[10]); showing the layer unlocks
               the CG in the gallery like a normal background CG. */
            seen_mark_cg(g_fx_name);
            if (getenv("SIM_TRACE"))
                fprintf(stderr, "[gfx] FX %s args=%d,%d,%d,%d,%d,%d\n", g_fx_name,
                        g_fx_arg[0], g_fx_arg[1], g_fx_arg[2], g_fx_arg[3], g_fx_arg[4], g_fx_arg[5]);
        }
    } else if (in->op == 0x00cb) {
        /* header: u16 1, u8 count, then comma separated
           "name/vy/sx/sy"; "-" or empty entries keep the slot empty but
           still consume its position in the slot table (N4_0010_010 uses
           ",-,-,name" so the real character must land on the 3rd slot). */
        int cnt = n > 2 ? tmp[2] : 0;
        if (cnt > 8) cnt = 8;
        if (cnt < 0) cnt = 0;
        char *sp = (char *)tmp + 3;
        if (*sp == ',') sp++;
        memset(g_chars, 0, sizeof(g_chars));
        g_dummy_block = 0;
        anim_clear_layers();   /* exe 0x42a09c calls 0x41a990 before laying out the new case */
        for (int k = 0; k < cnt; k++) {
            char *comma = strchr(sp, ',');
            if (comma) *comma = 0;
            CharSlot *cs = &g_chars[k];
            cs->sx = 1.0f;
            cs->sy = 1.0f;
            if (*sp && strcmp(sp, "-") != 0) {
                char *sl = strchr(sp, '/');
                if (sl) {
                    *sl = 0;
                    snprintf(cs->name, sizeof(cs->name), "%s", sp);
                    cs->x = (float)atof(sl + 1);
                    char *sl2 = strchr(sl + 1, '/');
                    if (sl2) {
                        cs->sx = (float)atof(sl2 + 1);
                        char *sl3 = strchr(sl2 + 1, '/');
                        if (sl3) cs->sy = (float)atof(sl3 + 1);
                    }
                } else {
                    snprintf(cs->name, sizeof(cs->name), "%s", sp);
                }
            }
            if (!comma) break;
            sp = comma + 1;
        }
        g_char_n = cnt;
        if (getenv("SIM_TRACE")) {
            fprintf(stderr, "[gfx] chars=%d", g_char_n);
            for (int z = 0; z < g_char_n; z++)
                fprintf(stderr, " [%s x=%.0f sx=%.2f]", g_chars[z].name, g_chars[z].x, g_chars[z].sx);
            fprintf(stderr, "\n");
        }
    } else if (in->op == 0x01fe) {
        /* EFX overlay: [tag u8][name]; tag 0 / "-" clears, tag 5 shows the
           named image (e.g. Ecs_Navi_001..005 countdown icon) top-left. */
        int tag = n > 0 ? tmp[0] : 0;
        char nm[64] = "";
        if (n > 1) snprintf(nm, sizeof(nm), "%s", (char *)tmp + 1);
        /* SYSTEM 絶頂ナビゲーション: scripts emit Ecs_Navi_005..001 as the
           countdown; OFF hides the overlay, and the configured start count
           C (1..5) shifts the displayed number to C-(5-k). */
        if (tag == 5 && strncmp(nm, "Ecs_Navi_", 9) == 0) {
            int k = atoi(nm + 9);
            if (!g_uc_ecs_on) {
                tag = 0;
                nm[0] = 0;
            } else {
                int disp = g_uc_ecs_count - (5 - k);
                if (disp >= 1 && disp <= 5) snprintf(nm, sizeof(nm), "Ecs_Navi_%03d", disp);
                else { tag = 0; nm[0] = 0; }
            }
        }
        if (tag == 0 || !nm[0] || strcmp(nm, "-") == 0) {
            g_efx_tag = 0;
            g_efx_name[0] = 0;
        } else {
            g_efx_tag = tag;
            snprintf(g_efx_name, sizeof(g_efx_name), "%s", nm);
        }
        if (getenv("SIM_TRACE"))
            fprintf(stderr, "[gfx] EFX tag=%d name=%s\n", tag, nm[0] ? nm : "-");
    } else if (in->op == 0x01f4) {
        /* TIME image selection (time_1_x_y); drawn by G20/0x1f5 */
        if (n > 0) snprintf(g_time_name, sizeof(g_time_name), "%s", (char *)tmp);
        if (getenv("SIM_TRACE"))
            fprintf(stderr, "[gfx] TIME set %s\n", g_time_name);
    } else if (in->op == 0x01f5) {
        /* TIME visibility: 0 hides, non-zero shows; optional name at +1
           (usually "-" meaning keep the image chosen by G20/0x1f4). */
        int show = n > 0 && tmp[0] != 0;
        if (show && n > 1) {
            char *nm = (char *)tmp + 1;
            if (nm[0] && strcmp(nm, "-") != 0)
                snprintf(g_time_name, sizeof(g_time_name), "%s", nm);
        }
        g_time_show = show;
        if (getenv("SIM_TRACE"))
            fprintf(stderr, "[gfx] TIME show=%d img=%s\n", show, g_time_name);
    } else if (in->op == 0x01f6) {
        /* protected layer slot: [slot u16] -> [this+0x79c81e] (exe 0x42ab52 /
           0x42ac32).  Layer clears via 0x41a990 skip this slot so an overlay
           sprite (e.g. filter001 in slot 9) survives G20/00c8/00cb. */
        if (n >= 2) g_anim_protect = (int)(tmp[0] | (tmp[1] << 8));
        if (getenv("SIM_TRACE"))
            fprintf(stderr, "[gfx] LAYER_PROTECT slot=%d\n", g_anim_protect);
    } else if (in->op == 0x01f7) {
        /* clear protected layer slot: exe writes 0xffffffff to [this+0x79c81e]
           (old 0x42aba4 / yk 0x42ac84).  Not a TIME HUD reset: TIME visibility
           is controlled by G20/01f5. */
        g_anim_protect = -1;
        if (getenv("SIM_TRACE")) fprintf(stderr, "[gfx] LAYER_PROTECT cleared\n");
    } else if (in->op == 0x01ff) {
        /* GLOW gauge: [mode u8][variable name]; exe 0x457b00 only shows on
           mode==1, reads $var (0..100) for the gauge width. */
        int mode = n > 0 ? tmp[0] : 0;
        if (n > 1) snprintf(g_glow_var, sizeof(g_glow_var), "%s", (char *)tmp + 1);
        if (mode == 1 && g_glow_var[0]) {
            g_glow_show = 1;
            int v = vm_var_name_get(g_glow_var);
            int nv = (v < 0) ? 0 : (v > 100 ? 100 : v);
            if (!g_glow_anim || nv != g_glow_val) {
                /* fresh init: snap to current value (exe 0x457b00 writes
                   the rect directly).  If a tween toward the same target
                   is already running, let it finish. */
                g_glow_val = nv;
                g_glow_disp = (float)nv;
                g_glow_anim = 0;
            }
            g_glow_rev++;
        } else {
            g_glow_show = 0;
            g_glow_anim = 0;
            g_glow_rev++;
        }
        if (getenv("SIM_TRACE"))
            fprintf(stderr, "[gfx] GLOW init mode=%d var=%s val=%d show=%d\n",
                    mode, g_glow_var, g_glow_val, g_glow_show);
    } else if (in->op == 0x0200) {
        /* GLOW refresh: re-read the variable after script arithmetic and
           tween the displayed fill to the new value over 2000 ms. */
        if (n > 0) snprintf(g_glow_var, sizeof(g_glow_var), "%s", (char *)tmp);
        if (g_glow_show && g_glow_var[0]) {
            int v = vm_var_name_get(g_glow_var);
            int nv = (v < 0) ? 0 : (v > 100 ? 100 : v);
            if (nv != g_glow_val || (!g_glow_anim && nv != (int)(g_glow_disp + 0.5f))) {
                g_glow_from = g_glow_anim ? vm_glow_value_f() : g_glow_disp;
                g_glow_val = nv;
                g_glow_t0 = mono_ms();
                g_glow_dur = 2000;
                g_glow_anim = 1;
            }
            g_glow_rev++;
            if (getenv("SIM_TRACE"))
                fprintf(stderr, "[gfx] GLOW refresh %s=%d -> tween %.0f->%d (%ums)\n",
                        g_glow_var, g_glow_val, (double)g_glow_from, g_glow_val, g_glow_dur);
        }
    } else if (in->op == 0x0190 || in->op == 0x0191) {
        /* full-screen flash: [r,g,b,pad][d0 u16][d1 u16][d2 u16] */
        if (n >= 10) {
            int d0 = (int)(tmp[4] | (tmp[5] << 8));
            int d1 = (int)(tmp[6] | (tmp[7] << 8));
            int d2 = (int)(tmp[8] | (tmp[9] << 8));
            /* SYSTEM 射精時の画面効果 OFF: 0x0191 is the white ejaculation
               flash (durations non-zero; zeroed 0x0191 map flashes stay). */
            if (in->op == 0x0191 && !g_uc_finish && (d0 | d1 | d2)) {
                if (getenv("SIM_TRACE")) fprintf(stderr, "[gfx] FLASH 0191 suppressed (finish effect off)\n");
                return;
            }
            g_flash_rgb[0] = tmp[0]; g_flash_rgb[1] = tmp[1]; g_flash_rgb[2] = tmp[2];
            g_flash_d[0] = d0;
            g_flash_d[1] = d1;
            g_flash_d[2] = d2;
            g_flash_active = 1;
            g_flash_t0 = mono_ms();
            if (getenv("SIM_TRACE"))
                fprintf(stderr, "[gfx] FLASH op=%04x rgb=%d,%d,%d d=%d,%d,%d\n",
                        in->op, g_flash_rgb[0], g_flash_rgb[1], g_flash_rgb[2],
                        g_flash_d[0], g_flash_d[1], g_flash_d[2]);
        }
    } else if (in->op == 0x019a) {
        /* screen shake: [mode u8][strength u8] */
        if (n >= 2) {
            g_shake_mode = tmp[0];
            g_shake_strength = tmp[1];
            g_shake_t0 = mono_ms();
            if (getenv("SIM_TRACE"))
                fprintf(stderr, "[gfx] SHAKE mode=%d strength=%d\n", g_shake_mode, g_shake_strength);
        }
    } else if (in->op == 0x0385) {
        /* capture current frame to capdata%03d (used as menu/background) */
        if (n >= 2) {
            int slot = (int)(tmp[0] | (tmp[1] << 8));
            if (getenv("SIM_TRACE")) fprintf(stderr, "[gfx] CAPTURE slot=%d\n", slot);
            if (g_capture_cb) g_capture_cb(slot);
        }
    }
}

/* ------------------------------------------------------------------ */
/* state snapshot for quick save/load (engine-format snapshot block)    */
/* ------------------------------------------------------------------ */
static int wr32(FILE *f, uint32_t v) {
    unsigned char b[4] = { (unsigned char)v, (unsigned char)(v >> 8),
                           (unsigned char)(v >> 16), (unsigned char)(v >> 24) };
    return fwrite(b, 1, 4, f) == 4;
}
static int rd32f(FILE *f, uint32_t *v) {
    unsigned char b[4];
    if (fread(b, 1, 4, f) != 4) return 0;
    *v = (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
    return 1;
}
static int wrf(FILE *f, float v) { uint32_t u; memcpy(&u, &v, 4); return wr32(f, u); }
static int rdf(FILE *f, float *v) { uint32_t u; if (!rd32f(f, &u)) return 0; memcpy(v, &u, 4); return 1; }
static int wrstr(FILE *f, const char *s) {
    uint32_t n = s ? (uint32_t)strlen(s) : 0;
    if (n > 60000u) n = 60000u;
    if (!wr32(f, n)) return 0;
    return n == 0 || fwrite(s, 1, n, f) == n;
}
static int rdstr(FILE *f, char *out, size_t cap) {
    uint32_t n;
    if (!rd32f(f, &n) || n >= cap) return 0;
    if (n && fread(out, 1, n, f) != n) return 0;
    out[n] = 0;
    return 1;
}

int vm_serialize(FILE *f, const Event *ev, int have, int sel) {
    if (!wrstr(f, g_cur ? g_cur->name : "") ||
        !wr32(f, (uint32_t)g_ip) ||
        !wr32(f, (uint32_t)(g_finished ? 1 : 0)) ||
        !wr32(f, (uint32_t)g_sp)) return 0;
    for (int i = 0; i < g_sp; i++) {
        if (!wrstr(f, g_stack[i].s ? g_stack[i].s->name : "") ||
            !wr32(f, (uint32_t)g_stack[i].ip)) return 0;
    }
    if (!wrstr(f, g_menu_base) || !wrstr(f, g_menu_button) ||
        !wrstr(f, g_bg_name) || !wr32(f, (uint32_t)g_bg_mode) ||
        !wrstr(f, g_fx_name)) return 0;
    for (int i = 0; i < 6; i++) if (!wr32(f, (uint32_t)g_fx_arg[i])) return 0;
    if (!wr32(f, (uint32_t)g_win_style)) return 0;
    for (int b = 0; b < 7; b++)
        if (fwrite(g_vars[b], 1, (size_t)g_vbank_size[b], f) != (size_t)g_vbank_size[b]) return 0;
    if (!wr32(f, (uint32_t)g_char_n)) return 0;
    for (int i = 0; i < g_char_n; i++) {
        if (!wrstr(f, g_chars[i].name) || !wrf(f, g_chars[i].x) ||
            !wrf(f, g_chars[i].sx) || !wrf(f, g_chars[i].sy)) return 0;
    }
    if (!wr32(f, (uint32_t)g_ti_n)) return 0;
    for (int i = 0; i < g_ti_n; i++) {
        if (!wr32(f, (uint32_t)g_ti[i].x) || !wr32(f, (uint32_t)g_ti[i].y) ||
            !wr32(f, (uint32_t)g_ti[i].w) || !wr32(f, (uint32_t)g_ti[i].h) ||
            !wrstr(f, g_ti[i].label)) return 0;
    }
    if (!wr32(f, 12u)) return 0;
    for (int i = 0; i < 12; i++) if (!wrstr(f, g_choice_labels[i])) return 0;
    if (!ev) return 0;
    if (!wr32(f, (uint32_t)ev->type) || !wrstr(f, ev->speaker) ||
        !wrstr(f, ev->text) || !wrstr(f, ev->voice) ||
        !wr32(f, (uint32_t)ev->nopts)) return 0;
    for (int i = 0; i < ev->nopts && i < 12; i++) {
        if (!wrstr(f, ev->opt_text[i]) || !wrstr(f, ev->opt_label[i])) return 0;
    }
    if (!wr32(f, (uint32_t)ev->wait_ms) ||
        !wr32(f, (uint32_t)(have ? 1 : 0)) || !wr32(f, (uint32_t)sel)) return 0;
    return 1;
}

/* trailing animated-layer block (written by save_slot after the BGM tail;
   old saves without it load with an empty layer list) */
int vm_anim_serialize(FILE *f) {
    uint32_t an = 0;
    for (int i = 0; i < ANIM_MAX; i++) if (g_anims[i].used) an++;
    if (!wr32(f, an)) return 0;
    for (int i = 0; i < ANIM_MAX; i++) {
        AnimObj *a = &g_anims[i];
        if (!a->used) continue;
        uint64_t now = mono_ms();
        uint64_t el = now >= a->t0 ? now - a->t0 : 0;
        if (el > 0x7fffffffULL) el = 0x7fffffffULL;
        if (!wrstr(f, a->name) || !wr32(f, (uint32_t)a->slot) ||
            !wr32(f, (uint32_t)a->nparts) ||
            !wrf(f, a->x1) || !wrf(f, a->y1) || !wrf(f, a->x2) || !wrf(f, a->y2) ||
            !wrf(f, a->sx1) || !wrf(f, a->sy1) || !wrf(f, a->sx2) || !wrf(f, a->sy2) ||
            !wr32(f, (uint32_t)a->t_move) || !wr32(f, (uint32_t)a->t_scale) ||
            !wr32(f, (uint32_t)a->t_hold) || !wr32(f, (uint32_t)el)) return 0;
    }
    return 1;
}

int vm_anim_deserialize(FILE *f) {
    uint32_t an = 0;
    AnimObj tmp[ANIM_MAX];
    memset(tmp, 0, sizeof(tmp));
    if (!rd32f(f, &an) || an > ANIM_MAX) { anim_clear(); return 0; }
    for (uint32_t i = 0; i < an; i++) {
        AnimObj *a = &tmp[i];
        uint32_t v_slot, v_np, v_tm, v_ts, v_th, v_el;
        if (!rdstr(f, a->name, sizeof(a->name)) || !rd32f(f, &v_slot) ||
            !rd32f(f, &v_np) || !rdf(f, &a->x1) || !rdf(f, &a->y1) ||
            !rdf(f, &a->x2) || !rdf(f, &a->y2) || !rdf(f, &a->sx1) ||
            !rdf(f, &a->sy1) || !rdf(f, &a->sx2) || !rdf(f, &a->sy2) ||
            !rd32f(f, &v_tm) || !rd32f(f, &v_ts) || !rd32f(f, &v_th) ||
            !rd32f(f, &v_el)) { anim_clear(); return 0; }
        a->used = 1;
        a->slot = (int)v_slot;
        a->nparts = (int)v_np;
        a->t_move = (int)v_tm;
        a->t_scale = (int)v_ts;
        a->t_hold = (int)v_th;
        a->t0 = mono_ms() - (uint64_t)v_el;
    }
    /* re-seat layers into their slot index (P[1], stored as nparts) so the
       slot-overwrite semantics survive save/load; fall back to any free slot */
    AnimObj seated[ANIM_MAX];
    memset(seated, 0, sizeof(seated));
    for (uint32_t i = 0; i < an; i++) {
        AnimObj *a = &tmp[i];
        int lid = a->nparts;
        if (lid < 0 || lid >= 10 || seated[lid].used) {
            lid = -1;
            for (int k = 10; k < ANIM_MAX; k++) if (!seated[k].used) { lid = k; break; }
            if (lid < 0)
                for (int k = 0; k < 10; k++) if (!seated[k].used) { lid = k; break; }
        }
        if (lid >= 0) { seated[lid] = *a; seated[lid].used = 1; }
    }
    memcpy(g_anims, seated, sizeof(g_anims));
    if (getenv("SIM_TRACE")) fprintf(stderr, "[anim] loaded %u layers\n", (unsigned)an);
    return 1;
}

/* trailing script-menu block: preserves EV_MENU state (map/item choice
   screens and title menus) across save/load.  Optional: old saves end right
   after the anim block; for those, vm_menu_restore_fallback() re-parses the
   contiguous G10 menu-definition opcodes immediately before g_ip. */
#define MENU_BLOCK_MAGIC 0x554d4b4du  /* "MKMU" */

static int menu_setup_op_is(uint16_t op) {
    return op == 0x29 || op == 0x2a || op == 0x2b || op == 0x32 || op == 0x33 || op == 0x34;
}

int vm_menu_serialize(FILE *f) {
    if (!wr32(f, MENU_BLOCK_MAGIC)) return 0;
    if (!wr32(f, (uint32_t)g_menu_pending) || !wr32(f, (uint32_t)g_menu_waiting) ||
        !wr32(f, (uint32_t)g_menu_next_slot) || !wr32(f, (uint32_t)g_glow_cb) ||
        !wr32(f, (uint32_t)g_glow_cd) || !wr32(f, (uint32_t)g_mnitems)) return 0;
    for (int i = 0; i < g_mnitems; i++) {
        MItem *m = &g_mitems[i];
        if (!wr32(f, (uint32_t)m->kind) || !wr32(f, (uint32_t)m->x) ||
            !wr32(f, (uint32_t)m->y) || !wr32(f, (uint32_t)m->w) ||
            !wr32(f, (uint32_t)m->h) || !wr32(f, (uint32_t)m->sx) ||
            !wr32(f, (uint32_t)m->sy) || !wr32(f, (uint32_t)m->special) ||
            !wr32(f, (uint32_t)m->slot) || !wr32(f, (uint32_t)m->has_slot) ||
            !wrstr(f, m->label) || !wrstr(f, m->hover_se) ||
            !wrstr(f, m->click_se) || !wrstr(f, m->text)) return 0;
    }
    return 1;
}

int vm_menu_deserialize(FILE *f, int *loaded) {
    if (loaded) *loaded = 0;
    uint32_t magic = 0;
    if (!rd32f(f, &magic) || magic != MENU_BLOCK_MAGIC) return 0;
    uint32_t v[6];
    for (int i = 0; i < 6; i++) if (!rd32f(f, &v[i])) return 0;
    uint32_t mn = v[5];
    if (mn > MENU_MAX_ITEMS) return 0;
    MItem tmp[MENU_MAX_ITEMS];
    memset(tmp, 0, sizeof(tmp));
    for (uint32_t i = 0; i < mn; i++) {
        MItem *m = &tmp[i];
        uint32_t q[10];
        for (int k = 0; k < 10; k++) if (!rd32f(f, &q[k])) return 0;
        m->kind = (int)q[0]; m->x = (int)q[1]; m->y = (int)q[2];
        m->w = (int)q[3]; m->h = (int)q[4]; m->sx = (int)q[5];
        m->sy = (int)q[6]; m->special = (int)q[7]; m->slot = (int)q[8];
        m->has_slot = (int)q[9];
        if (!rdstr(f, m->label, sizeof(m->label)) ||
            !rdstr(f, m->hover_se, sizeof(m->hover_se)) ||
            !rdstr(f, m->click_se, sizeof(m->click_se)) ||
            !rdstr(f, m->text, sizeof(m->text))) return 0;
    }
    memcpy(g_mitems, tmp, sizeof(g_mitems));
    g_mnitems = (int)mn;
    g_menu_pending = (int)v[0];
    g_menu_waiting = (int)v[1];
    g_menu_next_slot = (int)v[2];
    g_glow_cb = (int)v[3];
    g_glow_cd = (int)v[4];
    if (loaded) *loaded = 1;
    return 1;
}

/* compatibility for saves written before the menu block existed: rebuild
   the menu from the contiguous definition opcodes before g_ip */
void vm_menu_restore_fallback(void) {
    if (!g_cur) return;
    int j = g_ip;
    while (j > 0) {
        Ins *in = &g_cur->ins[j - 1];
        if (in->g == 0x10 && menu_setup_op_is(in->op)) j--;
        else break;
    }
    if (j >= g_ip) return;
    menu_begin();
    for (int k = j; k < g_ip; k++) {
        Ins *in = &g_cur->ins[k];
        if (in->op == 0x29) parse_menu_on(in);
        else if (in->op == 0x2a) parse_menu_create(in);
        else if (in->op == 0x2b) parse_menu_def(in);
        else if (in->op == 0x32) parse_title_item(in);
        else if (in->op == 0x33) parse_menu_item33(in);
        else if (in->op == 0x34) parse_menu_item34(in);
    }
    g_menu_pending = 1;
    g_menu_waiting = 1;
    g_glow_cb = 0;
    g_glow_cd = 0;
    if (getenv("SIM_TRACE"))
        fprintf(stderr, "[menu] rebuilt %d items at ip=%d\n", g_mnitems, g_ip);
}

/* trailing overlay block (EFX / TIME / GLOW / item capture slot) */
#define EXT_BLOCK_MAGIC 0x58474b4du /* "MKGX" */
int vm_ext_serialize(FILE *f) {
    if (!wr32(f, EXT_BLOCK_MAGIC)) return 0;
    if (!wrstr(f, g_efx_name) || !wr32(f, (uint32_t)g_efx_tag) ||
        !wrstr(f, g_time_name) || !wr32(f, (uint32_t)g_time_show) ||
        !wrstr(f, g_glow_var) || !wr32(f, (uint32_t)g_glow_show) ||
        !wr32(f, (uint32_t)g_glow_val) || !wr32(f, (uint32_t)g_item_cap_slot)) return 0;
    return 1;
}

int vm_ext_deserialize(FILE *f, int *loaded) {
    if (loaded) *loaded = 0;
    uint32_t magic = 0;
    if (!rd32f(f, &magic) || magic != EXT_BLOCK_MAGIC) return 0;
    char efx[64] = "", tname[64] = "", gvar[32] = "";
    uint32_t tag = 0, tshow = 0, gshow = 0, gval = 0, cap = 0xffffffffu;
    if (!rdstr(f, efx, sizeof(efx)) || !rd32f(f, &tag) ||
        !rdstr(f, tname, sizeof(tname)) || !rd32f(f, &tshow) ||
        !rdstr(f, gvar, sizeof(gvar)) || !rd32f(f, &gshow) ||
        !rd32f(f, &gval) || !rd32f(f, &cap)) return 0;
    snprintf(g_efx_name, sizeof(g_efx_name), "%s", efx);
    g_efx_tag = (int)tag;
    snprintf(g_time_name, sizeof(g_time_name), "%s", tname);
    g_time_show = tshow ? 1 : 0;
    snprintf(g_glow_var, sizeof(g_glow_var), "%s", gvar);
    g_glow_show = gshow ? 1 : 0;
    g_glow_val = (int)gval;
    g_glow_disp = (float)g_glow_val; g_glow_from = g_glow_disp; g_glow_anim = 0;
    g_item_cap_slot = (cap == 0xffffffffu) ? -1 : (int)cap;
    if (loaded) *loaded = 1;
    return 1;
}

#define CG_BLOCK_MAGIC 0x47434b4du /* "MKCG" */
int vm_cg_serialize(FILE *f) {
    seen_load();
    if (!wr32(f, CG_BLOCK_MAGIC) || !wr32(f, (uint32_t)g_seen_cg_n) ||
        !wr32(f, (uint32_t)g_seen_hsc_n)) return 0;
    for (int i = 0; i < g_seen_cg_n; i++)
        if (!wr32(f, (uint32_t)g_seen_cg[i].on)) return 0;
    for (int i = 0; i < g_seen_hsc_n; i++)
        if (!wr32(f, (uint32_t)g_seen_hsc[i].on)) return 0;
    return 1;
}

int vm_cg_deserialize(FILE *f, int *loaded) {
    if (loaded) *loaded = 0;
    seen_load();
    uint32_t magic = 0, n1 = 0, n2 = 0;
    if (!rd32f(f, &magic) || magic != CG_BLOCK_MAGIC) return 0;
    if (!rd32f(f, &n1) || !rd32f(f, &n2)) return 0;
    if (n1 > 100000u || n2 > 100000u) return 0;
    for (uint32_t i = 0; i < n1; i++) {
        uint32_t v = 0;
        if (!rd32f(f, &v)) return 0;
        if (i < (uint32_t)g_seen_cg_n) g_seen_cg[i].on = v ? 1 : 0;
    }
    for (uint32_t i = 0; i < n2; i++) {
        uint32_t v = 0;
        if (!rd32f(f, &v)) return 0;
        if (i < (uint32_t)g_seen_hsc_n) g_seen_hsc[i].on = v ? 1 : 0;
    }
    if (loaded) *loaded = 1;
    return 1;
}

int vm_deserialize(FILE *f, Event *ev, int *have, int *sel) {
    uint32_t ip, fin, sp, cn, tn, cln, etype, nopts, hv, sv;
    char cur_name[32] = "", stk_names[64][32], mbase[64], mbtn[64], bg[64], fx[64];
    uint32_t stk_ip[64];
    int fxargs[6];
    static uint8_t tvars[7][2000];
    uint32_t bgmode = 0, wstyle = 1;
    CharSlot chars[8];
    TitleItem ti[8];
    char labels[12][64];
    Event tev;
    memset(chars, 0, sizeof(chars));
    memset(ti, 0, sizeof(ti));
    memset(labels, 0, sizeof(labels));
    memset(&tev, 0, sizeof(tev));
    if (!rdstr(f, cur_name, sizeof(cur_name)) || !rd32f(f, &ip) ||
        !rd32f(f, &fin) || !rd32f(f, &sp) || sp > 64) return 0;
    memset(stk_names, 0, sizeof(stk_names));
    for (uint32_t i = 0; i < sp; i++)
        if (!rdstr(f, stk_names[i], 32) || !rd32f(f, &stk_ip[i])) return 0;
    if (!rdstr(f, mbase, sizeof(mbase)) || !rdstr(f, mbtn, sizeof(mbtn)) ||
        !rdstr(f, bg, sizeof(bg)) || !rd32f(f, &bgmode) ||
        !rdstr(f, fx, sizeof(fx))) return 0;
    for (int i = 0; i < 6; i++) {
        uint32_t a;
        if (!rd32f(f, &a)) return 0;
        fxargs[i] = (int)a;
    }
    if (!rd32f(f, &wstyle)) return 0;
    for (int b = 0; b < 7; b++)
        if (fread(tvars[b], 1, (size_t)g_vbank_size[b], f) != (size_t)g_vbank_size[b]) return 0;
    if (!rd32f(f, &cn) || cn > 8) return 0;
    for (uint32_t i = 0; i < cn; i++)
        if (!rdstr(f, chars[i].name, 64) || !rdf(f, &chars[i].x) ||
            !rdf(f, &chars[i].sx) || !rdf(f, &chars[i].sy)) return 0;
    if (!rd32f(f, &tn) || tn > 8) return 0;
    for (uint32_t i = 0; i < tn; i++) {
        uint32_t x, y, w, h;
        if (!rd32f(f, &x) || !rd32f(f, &y) || !rd32f(f, &w) || !rd32f(f, &h) ||
            !rdstr(f, ti[i].label, sizeof(ti[i].label))) return 0;
        ti[i].x = (int)x; ti[i].y = (int)y; ti[i].w = (int)w; ti[i].h = (int)h;
    }
    if (!rd32f(f, &cln) || cln != 12) return 0;
    for (uint32_t i = 0; i < 12; i++)
        if (!rdstr(f, labels[i], 64)) return 0;
    if (!rd32f(f, &etype) || etype > EV_END || !rdstr(f, tev.speaker, sizeof(tev.speaker)) ||
        !rdstr(f, tev.text, sizeof(tev.text)) || !rdstr(f, tev.voice, sizeof(tev.voice)) ||
        !rd32f(f, &nopts) || nopts > 12) return 0;
    tev.type = (EvType)etype;
    tev.nopts = (int)nopts;
    for (uint32_t i = 0; i < nopts; i++)
        if (!rdstr(f, tev.opt_text[i], sizeof(tev.opt_text[i])) ||
            !rdstr(f, tev.opt_label[i], sizeof(tev.opt_label[i]))) return 0;
    { uint32_t wms; if (!rd32f(f, &wms)) return 0; tev.wait_ms = (int)wms; }
    if (!rd32f(f, &hv) || !rd32f(f, &sv)) return 0;

    /* resolve scripts; commit only after all reads succeeded */
    Script *cur = cur_name[0] ? load_script(cur_name) : NULL;
    if (cur_name[0] && !cur) return 0;
    Script *fs[64];
    for (uint32_t i = 0; i < sp; i++) {
        fs[i] = stk_names[i][0] ? load_script(stk_names[i]) : NULL;
        if (stk_names[i][0] && !fs[i]) return 0;
    }
    g_cur = cur;
    g_ip = (int)ip;
    g_finished = (int)fin;
    g_sp = (int)sp;
    for (uint32_t i = 0; i < sp; i++) { g_stack[i].s = fs[i]; g_stack[i].ip = (int)stk_ip[i]; }
    for (uint32_t i = 0; i < sp && i < 64; i++) g_stack_row[i] = official_script_evid(fs[i]);
    g_read_row = official_script_evid(g_cur);
    snprintf(g_menu_base, sizeof(g_menu_base), "%s", mbase);
    snprintf(g_menu_button, sizeof(g_menu_button), "%s", mbtn);
    snprintf(g_bg_name, sizeof(g_bg_name), "%s", bg);
    g_bg_mode = (int)bgmode;
    snprintf(g_fx_name, sizeof(g_fx_name), "%s", fx);
    for (int i = 0; i < 6; i++) g_fx_arg[i] = fxargs[i];
    g_win_style = (int)wstyle;
    for (int b = 0; b < 7; b++) memcpy(g_vars[b], tvars[b], (size_t)g_vbank_size[b]);
    g_char_n = (int)cn;
    for (int i = 0; i < 8; i++) { if (i < (int)cn) g_chars[i] = chars[i]; else memset(&g_chars[i], 0, sizeof(g_chars[i])); }
    g_ti_n = (int)tn;
    for (int i = 0; i < 8; i++) { if (i < (int)tn) g_ti[i] = ti[i]; else memset(&g_ti[i], 0, sizeof(g_ti[i])); }
    for (int i = 0; i < 12; i++) snprintf(g_choice_labels[i], sizeof(g_choice_labels[i]), "%s", labels[i]);
    /* never inherit a pending menu definition/wait from the state we were
       in before loading (e.g. title menu while LOAD was chosen): the old
       g_menu_pending=1 with zero items made vm_next return an unclickable
       EV_MENU forever.  The trailing menu block (or the setup-opcode
       fallback) restores the saved menu state afterwards. */
    vm_menu_clear();
    g_text_carry = 0; g_carry_read = 0;
    g_carry_speaker[0] = 0;
    g_carry_text[0] = 0;
    g_glow_cb = 0;
    g_glow_cd = 0;
    g_efx_name[0] = 0; g_efx_tag = 0;
    g_time_name[0] = 0; g_time_show = 0;
    g_glow_var[0] = 0; g_glow_show = 0; g_glow_val = 0;
    g_glow_disp = 0.0f; g_glow_from = 0.0f; g_glow_anim = 0;
    g_item_cap_slot = -1;
    g_flash_active = 0;
    g_shake_strength = 0;
    if (ev) *ev = tev;
    if (have) *have = hv ? 1 : 0;
    if (sel) *sel = (int)sv;
    return 1;
}

int vm_next(Event *ev) {
    memset(ev, 0, sizeof(*ev));
    g_roulette_active = 0;
    for (int iter = 0; iter < 20000; iter++) {
        if (g_finished || !g_cur) { ev->type = EV_END; return 1; }
        if (g_gal_wait_mus) {
            if (g_gal_nav[0]) {
                char nav[64];
                snprintf(nav, sizeof(nav), "%s", g_gal_nav);
                g_gal_nav[0] = 0;
                g_gal_wait_mus = 0;
                int idx = find_label(g_cur, nav);
                if (idx >= 0) { g_ip = idx; continue; }
            } else if (!g_gal_active) {
                g_gal_wait_mus = 0;
            } else {
                ev->type = EV_WAIT;
                ev->wait_ms = 16;
                return 1;
            }
        }
        if (g_ip >= g_cur->n_ins) {
            if (!stack_pop()) { g_finished = 1; ev->type = EV_END; return 1; }
            continue;
        }
        if (g_menu_pending) {
            Ins *pk = &g_cur->ins[g_ip];
            int setup = (pk->g == 0x10) &&
                        (pk->op == 0x29 || pk->op == 0x2b || pk->op == 0x32 ||
                         pk->op == 0x33 || pk->op == 0x34);
            /* Menu definition blocks may contain control flow between the
               setup instructions: 2018/Chinese-patched map menus wrap each
               G10/0034 item in G10/0004 IF / G10/0001 JMP / G10/0000 LABEL
               (e.g. 90_02_main builds FAMILY_A/KNIGHT_A conditionally).
               Execute those without ending the menu-build phase; keep
               accumulating items until the first real instruction. */
            int menu_flow = (pk->g == 0x10) &&
                            (pk->op == 0x00 || pk->op == 0x01 ||
                             pk->op == 0x04 || pk->op == 0x05);
            if (!setup && !menu_flow) {
                g_menu_waiting = 1;
                int k = 0;
                for (int mi = 0; mi < g_mnitems && k < 12; mi++) {
                    MItem *mm = &g_mitems[mi];
                    int vis = 1;
                    if (mm->kind != 1 && mm->kind != 2 && mm->kind != 3 && mm->kind != 6) continue;
                    if (mm->kind != 2) {
                        if (mm->has_slot && mm->slot >= 0 && mm->slot < 100 && g_vars[2][mm->slot] == 0) vis = 0;
                    }
                    if (!vis) continue;
                    snprintf(ev->opt_text[k], sizeof(ev->opt_text[k]), "%s", mm->label);
                    snprintf(ev->opt_label[k], sizeof(ev->opt_label[k]), "%s", mm->label);
                    k++;
                }
                if (k == 0) {
                    /* nothing selectable (e.g. map menu whose remaining
                       buttons were all hidden by G10/0004 conditions, only
                       non-clickable widget items left): do not block,
                       fall through and execute the pending instruction. */
                    g_menu_pending = 0;
                    g_menu_waiting = 0;
                    continue;
                }
                ev->nopts = k;
                ev->type = EV_MENU;
                g_text_carry = 0; g_carry_read = 0;
                if (getenv("SIM_TRACE"))
                    fprintf(stderr, "[menu] wait script=%s ip=%d items=%d visible=%d\n",
                            g_cur->name, g_ip, g_mnitems, k);
                return 1;
            }
        }
        Ins *in = &g_cur->ins[g_ip++];
        /* official token-start hook (0x4260a0 -> 0x42dec0/0x42df00):
           G50/0x14 sets the read row first, then test-and-set the bit for
           this token index.  token_was_read picks TEXT_READ_COLOR. */
        if (in->g == 0x50 && in->op == 0x14 && in->dlen >= 2) {
            uint32_t rv = (uint32_t)nibswap(in->data[0]) |
                          ((uint32_t)nibswap(in->data[1]) << 8);
            if (rv < READTEXT_ROWS) g_read_row = rv;
        }
        int token_was_read = readtext_test(g_read_row, (uint32_t)(g_ip - 1));
        if (!token_was_read) readtext_mark(g_read_row, (uint32_t)(g_ip - 1));
        if (!((in->g == 0x10 && in->op == 0x00) || (in->g == 0x10 && in->op == 0x14)))
            g_text_carry = 0; g_carry_read = 0;
        if (g_trace_cb) {
            char desc[96];
            trace_desc(in, desc, sizeof(desc));
            g_trace_cb(g_cur->name, g_ip - 1, in->g, in->op, desc);
        }
        if (getenv("SIM_TRACE")) fprintf(stderr, "[t] %s[%d] g=%x op=%x dlen=%u\n", g_cur->name, g_ip - 1, in->g, in->op, in->dlen);
        if (in->g == 0x00) {
            if (in->op == 0x50) {
                /* G00/0x50: message-window graphic style (1 or 2).  Exe
                   handler 0x426881 calls 0x4206e0(style) and stores it at
                   [ebp+0x7a060b]; selects sys_window_*01 / *02 assets. */
                uint8_t raw[8];
                uint32_t n = in->dlen < sizeof(raw) ? in->dlen : (uint32_t)sizeof(raw);
                if (n > 0) swap_into(in->data, n, raw);
                int v = 0;
                if (n >= 4) v = (int)((uint32_t)raw[0] | ((uint32_t)raw[1] << 8) |
                                      ((uint32_t)raw[2] << 16) | ((uint32_t)raw[3] << 24));
                else if (n >= 1) v = raw[0];
                if (v >= 0 && v <= 2) {
                    g_win_style = v;
                    if (getenv("SIM_TRACE")) fprintf(stderr, "[gfx] win_style=%d\n", g_win_style);
                }
                continue;
            }
            if (in->op == 0x14) {
                /* G00/0014 (exe 0x426547): official name input dialog.
                   payload[0] selects 1..5 fields (0=single, 1=氏/名,
                   2=+渾名, 3=+渾名1/2, 4=5 names); blocks until confirmed. */
                int mode = in->dlen > 0 ? nibswap(in->data[0]) : 0;
                if (mode > 4) mode = 0;
                g_text_carry = 0; g_carry_read = 0;
                g_carry_speaker[0] = 0;
                g_carry_text[0] = 0;
                ev->type = EV_NAME;
                ev->name_mode = mode;
                ev->speaker[0] = ev->text[0] = ev->voice[0] = 0;
                if (getenv("SIM_TRACE"))
                    fprintf(stderr, "[vm] G00/0014 name input mode=%d fields=%d\n", mode, mode + 1);
                return 1;
            }
            if (in->op == 0x51) {
                /* TEXT_OP51 (exe 0x4268ad): status-window tail state reset
                   (Status00[128] right before WAIT 300ms + RET); no text */
                if (getenv("SIM_TRACE")) fprintf(stderr, "[vm] G00/0051 status reset\n");
                continue;
            }
            char full[4096];
            if (!decode_utf8(in->data, in->dlen, full, sizeof(full))) continue;
            if (in->op == 0) {
                clean_text(full, ev->text, sizeof(ev->text));
                ev->speaker[0] = 0;
                ev->voice[0] = 0;
                ev->type = EV_TEXT;
                ev->read = token_was_read;
                g_carry_read = token_was_read;
                g_carry_speaker[0] = 0;
                snprintf(g_carry_text, sizeof(g_carry_text), "%s", ev->text);
                g_text_carry = 1;
                return 1;
            }
            char *parts[4];
            int np = split_commas(full, parts, 4);
            const char *spk = parts[0];
            const char *txt = (np >= 2) ? parts[1] : parts[0];
            const char *vid = "";
            if (in->op == 0x01) {
                spk = "";
                txt = parts[0];
                if (np >= 2 && is_voice_id(parts[1])) vid = parts[1];
            } else if (np >= 3 && is_voice_id(parts[2])) {
                vid = parts[2];
            }
            clean_text(spk, ev->speaker, sizeof(ev->speaker));
            clean_text(txt, ev->text, sizeof(ev->text));
            snprintf(ev->voice, sizeof(ev->voice), "%s", vid);
            ev->type = EV_TEXT;
            ev->read = token_was_read;
            g_carry_read = token_was_read;
            snprintf(g_carry_speaker, sizeof(g_carry_speaker), "%s", ev->speaker);
            snprintf(g_carry_text, sizeof(g_carry_text), "%s", ev->text);
            g_text_carry = 1;
            return 1;
        } else if (in->g == 0x10) {
            if (in->op == 0x00) continue;
            else if (in->op == 0x01) {
                int nav_done = 0;
                if (g_gal_active && g_gal_nav[0]) {
                    char nav[64];
                    snprintf(nav, sizeof(nav), "%s", g_gal_nav);
                    g_gal_nav[0] = 0;
                    int idx = find_label(g_cur, nav);
                    if (idx >= 0) { g_ip = idx; nav_done = 1; }
                }
                if (!nav_done) do_goto(in, 0, 0);
                if (g_gal_active && g_gal_yield) {
                    g_gal_yield = 0;
                    ev->type = EV_WAIT;
                    ev->wait_ms = 16;
                    return 1;
                }
            }
            else if (in->op == 0x02) do_goto(in, 1, 0);
            else if (in->op == 0x03) { if (!stack_pop()) g_finished = 1; }
            else if (in->op == 0x04) {
                /* IF_GOTO: 7-byte condition + branch kind byte + target.
                   kind 1 = local label, kind 2 = load script (call). */
                uint8_t raw[1024];
                uint32_t n = in->dlen < sizeof(raw) - 1 ? in->dlen : (uint32_t)(sizeof(raw) - 1);
                if (n > 0) swap_into(in->data, n, raw);
                raw[n] = 0;
                if (getenv("SIM_TRACE") && n >= 8) {
                    fprintf(stderr, "[cond] raw=[%s] eval=%d\n", (char *)raw + 8,
                            cond_eval(raw, n));
                }
                if (cond_eval(raw, n)) {
                    if (n >= 8) {
                        int kind = raw[7];
                        char *target = trim_ws((char *)raw + 8);
                        if (kind == 1) {
                            int idx = find_label(g_cur, target);
                            if (idx >= 0) g_ip = idx;
                        } else if (kind == 2) {
                            stack_push();
                            Script *sc = load_script(target);
                            if (sc) { g_cur = sc; g_ip = 0; }
                            else stack_pop();
                        }
                    }
                }
            }
            else if (in->op == 0x05) {
                /* conditional return: evaluate the 7-byte condition.  The
                   map scripts set $glo[255]=1 before CALL miniscenario2/3
                   and those scripts guard their body with G10/0005
                   ($glo[255] == 1): when the condition holds execution
                   continues into G10/0008 (UseItem 996 / status 995 modal),
                   otherwise the sub-scenario returns immediately. */
                uint8_t raw[64];
                uint32_t n = in->dlen < sizeof(raw) ? in->dlen : (uint32_t)sizeof(raw);
                if (n > 0) swap_into(in->data, n, raw);
                int c = cond_eval(raw, n);
                if (getenv("SIM_TRACE"))
                    fprintf(stderr, "[vm] G10/0005 cond=%d -> %s\n", c, c ? "continue" : "RET");
                if (!c) {
                    if (!stack_pop()) g_finished = 1;
                }
            }
            else if (in->op == 0x07) {
                /* exe 0x4275fa: call-stack depth [VM+0xb90] = 0. */
                g_sp = 0;
                g_menu_waiting = 0;
                g_menu_pending = 0;
                if (getenv("SIM_TRACE")) fprintf(stderr, "[vm] G10/0007 clear stack depth\n");
            }
            else if (in->op == 0x08) {
                /* internal snapshot save (exe 0x426d63): arg 1..3 selects
                   "%ssavedata.%03d" with 997 / 996 / 995.  miniscenario3
                   (status screen) ends with arg 3: the real engine keeps the
                   silhouette overlay modal until the player right-clicks, so
                   return a modal EV_STATUS event there instead of running the
                   caller's map-redraw (which would clear the overlay). */
                uint8_t raw[4] = {0, 0, 0, 0};
                uint32_t n = in->dlen < 4 ? in->dlen : 4;
                if (n > 0) swap_into(in->data, n, raw);
                int which = (n >= 2) ? (int)(raw[0] | (raw[1] << 8)) : (int)raw[0];
                int slot = (which == 1) ? 997 : (which == 2) ? 996 : (which == 3) ? 995 : 0;
                int loaded = 0;
                if (slot && g_internal_load_cb) loaded = g_internal_load_cb(slot);
                if (getenv("SIM_TRACE"))
                    fprintf(stderr, "[vm] G10/0008 internal snapshot arg=%d slot=%03d loaded=%d\n",
                            which, slot, loaded);
                if (which == 3) {
                    ev->type = EV_STATUS;
                    g_text_carry = 0; g_carry_read = 0;
                    return 1;
                }
            }
            else if (in->op == 0x5e) {
                /* roulette selection: exe 0x427ec5 loads macro _roulette_select
                   (entry named by the payload, e.g. "ROULETTE1") and runs it;
                   result lands in $glo[0] (90_ROULETTE branches on <=7..99).
                   Visual wheel is pending a real reference capture; meanwhile
                   roll the same 0..99 outcome so the reward branch works. */
                char nm[64] = "";
                uint8_t raw[64];
                uint32_t n = in->dlen < sizeof(raw) - 1 ? in->dlen : (uint32_t)(sizeof(raw) - 1);
                if (n > 0) swap_into(in->data, n, raw);
                raw[n] = 0;
                snprintf(nm, sizeof(nm), "%s", (char *)raw);
                g_char_n = 0;
                anim_clear();
                int roll = rand() % 100;
                g_vars[1][0] = (uint8_t)roll; /* $glo[0] */
                snprintf(g_roulette_name, sizeof(g_roulette_name), "%s", nm);
                g_roulette_result = roll;
                g_roulette_t0 = (int)mono_ms();
                g_roulette_active = 1;
                if (getenv("SIM_TRACE"))
                    fprintf(stderr, "[roulette] %s -> $glo[0]=%d spin 1500ms\n", nm, roll);
                ev->type = EV_WAIT;
                ev->wait_ms = 1500;
                return 1;
            }
            else if (in->op == 0x14) {
                int ck = parse_choice(in, ev);
                if (ck > 0) {
                    /* SYSTEM 射精設定: H-scene ejaculation choices carry
                       identifier labels (NOW/KEEP, KOUNAI/GANSHA, MUNENI,
                       SONOMAMA/HAZUSHITE).  When the corresponding spot is
                       set to auto, jump straight to the preferred option
                       instead of showing the choice UI. */
                    int auto_sel = -1;
                    if (ck >= 2) {
                        int has_now = 0, has_keep = 0, has_kounai = 0, has_gansha = 0;
                        int has_muneni = 0, has_sono = 0, has_hazu = 0;
                        for (int k = 0; k < ck; k++) {
                            const char *l = g_choice_labels[k];
                            if (!strcmp(l, "NOW")) has_now = 1;
                            else if (!strcmp(l, "KEEP")) has_keep = 1;
                            else if (!strcmp(l, "KOUNAI")) has_kounai = 1;
                            else if (!strcmp(l, "GANSHA")) has_gansha = 1;
                            else if (!strcmp(l, "MUNENI")) has_muneni = 1;
                            else if (!strcmp(l, "SONOMAMA")) has_sono = 1;
                            else if (!strcmp(l, "HAZUSHITE")) has_hazu = 1;
                        }
                        const char *want = NULL;
                        if (has_now || has_keep) {
                            int v = g_uc_espot[0];
                            want = (v == 1) ? "NOW" : (v == 2) ? "KEEP" : NULL;
                        } else if (has_muneni) {
                            int v = g_uc_espot[2];
                            want = (v == 1) ? "MUNENI" : (v == 2) ? "GANSHA" : NULL;
                        } else if (has_kounai) {
                            int v = g_uc_espot[1];
                            want = (v == 1) ? "KOUNAI" : (v == 2) ? "GANSHA" : NULL;
                        } else if (has_sono || has_hazu) {
                            int v = g_uc_espot[3];
                            want = (v == 1) ? "SONOMAMA" : (v == 2) ? "HAZUSHITE" : NULL;
                        }
                        (void)has_gansha;
                        if (want)
                            for (int k = 0; k < ck; k++)
                                if (!strcmp(g_choice_labels[k], want)) { auto_sel = k; break; }
                    }
                    if (auto_sel >= 0) {
                        int pos = find_label(g_cur, g_choice_labels[auto_sel]);
                        if (pos >= 0) {
                            if (getenv("SIM_TRACE"))
                                fprintf(stderr, "[choice] auto-select %s (espot=%d,%d,%d,%d)\n",
                                        g_choice_labels[auto_sel], g_uc_espot[0],
                                        g_uc_espot[1], g_uc_espot[2], g_uc_espot[3]);
                            g_ip = pos;
                            g_text_carry = 0; g_carry_read = 0;
                            g_carry_speaker[0] = 0;
                            g_carry_text[0] = 0;
                            continue;
                        }
                    }
                    ev->type = EV_CHOICE;
                    if (g_text_carry) {
                        /* prompt text stays visible below the options */
                        snprintf(ev->speaker, sizeof(ev->speaker), "%s", g_carry_speaker);
                        snprintf(ev->text, sizeof(ev->text), "%s", g_carry_text);
                        ev->voice[0] = 0;
                        ev->read = g_carry_read;
                        g_text_carry = 0; g_carry_read = 0;
                    }
                    return 1;
                }
            }
            else if (in->op == 0x28) {
                var_clear(1);
                g_gal_active = 0; g_gal_yield = 0; g_gal_wait_mus = 0; g_gal_n = 0; g_gal_nav[0] = 0;
            }
            else if (in->op == 0x29) {
                g_gal_active = 0; g_gal_yield = 0; g_gal_wait_mus = 0; g_gal_n = 0; g_gal_nav[0] = 0;
                parse_menu_on(in);
            }
            else if (in->op == 0x2a) { parse_menu_create(in); }
            else if (in->op == 0x2b) { parse_menu_def(in); }
            else if (in->op == 0x32) { parse_title_item(in); }
            else if (in->op == 0x33) { parse_menu_item33(in); }
            else if (in->op == 0x34) { parse_menu_item34(in); }
            else if (in->op == 0x37) {
                /* item-menu capture slot / menu state field (exe 0x79c822) */
                uint8_t raw[4] = {0,0,0,0};
                uint32_t n = in->dlen < 4 ? in->dlen : 4;
                swap_into(in->data, n, raw);
                g_item_cap_slot = (int16_t)(uint16_t)(raw[0] | (raw[1] << 8));
                if (getenv("SIM_TRACE"))
                    fprintf(stderr, "[menu] item cap slot=%d\n", g_item_cap_slot);
            }
        } else if (in->g == 0x20) {
            parse_gfx(in);
            if (g_movie_pending) {
                g_movie_pending = 0;
                ev->type = EV_MOVIE;
                snprintf(ev->movie, sizeof(ev->movie), "%s", g_movie_name);
                ev->movie_flag = g_movie_flag;
                ev->movie_arg = g_movie_arg;
                g_text_carry = 0; g_carry_read = 0;
                ev->speaker[0] = ev->text[0] = ev->voice[0] = 0;
                if (getenv("SIM_TRACE")) fprintf(stderr, "[vm] EV_MOVIE %s\n", ev->movie);
                return 1;
            }
        } else if (in->g == 0x30) {
            do_sound(in, ev);
        } else if (in->g == 0x40) {
            /* host actions driven by script G40 commands */
            uint8_t raw[2048];
            uint32_t n = in->dlen < sizeof(raw) - 1 ? in->dlen : (uint32_t)(sizeof(raw) - 1);
            if (n > 0) swap_into(in->data, n, raw);
            raw[n] = 0;
            if (in->op == 0x0000) {
                if (g_sys_cb) g_sys_cb(SYS_EXIT, NULL);
            } else if (in->op == 0x0017) {
                if (g_sys_cb) g_sys_cb(SYS_OPEN_URL, (const char *)raw);
            } else if (in->op == 0x0015) {
                if (g_sys_cb) g_sys_cb(SYS_OPEN_LOAD, NULL);
            } else if (in->op == 0x0014) {
                if (g_sys_cb) g_sys_cb(SYS_OPEN_SAVE, NULL);
            } else if (in->op == 0x003c && n >= 4) {
                /* gallery page setup: 4 comma-separated asset names */
                g_char_n = 0; anim_clear();
                gallery_clear_items();
                g_gal_scene[0] = 0;
                char *sp = (char *)raw + 4;
                for (int k = 0; k < 4; k++) {
                    char *c = strchr(sp, ',');
                    size_t l = c ? (size_t)(c - sp) : strlen(sp);
                    if (l >= sizeof(g_gal_assets[0])) l = sizeof(g_gal_assets[0]) - 1;
                    memcpy(g_gal_assets[k], sp, l);
                    g_gal_assets[k][l] = 0;
                    if (!c) { for (int j = k + 1; j < 4; j++) g_gal_assets[j][0] = 0; break; }
                    sp = c + 1;
                }
                g_gal_active = 1;
                g_gal_yield = 1;       /* G10 GOTO at loop end yields one frame */
                g_gal_wait_mus = 0;
                g_replay_active = 0;
                g_charaview_active = 0;
            } else if (in->op == 0x0046 && n >= 10) {
                if (g_gal_n < (int)(sizeof(g_gal_items) / sizeof(g_gal_items[0]))) {
                    GalItem *g = &g_gal_items[g_gal_n];
                    memset(g, 0, sizeof(*g));
                    g->type = (int)(int16_t)(raw[0] | (raw[1] << 8));
                    g->x1 = (int)(int16_t)(raw[2] | (raw[3] << 8));
                    g->y1 = (int)(int16_t)(raw[4] | (raw[5] << 8));
                    g->x2 = (int)(int16_t)(raw[6] | (raw[7] << 8));
                    g->y2 = (int)(int16_t)(raw[8] | (raw[9] << 8));
                    gallery_parse_names(g->names, sizeof(g->names), (char *)raw + 10);
                    if (g->type == 10) {
                        int seen = 0, tot = 0;
                        char *pp = (char *)raw + 10;
                        while (*pp) {
                            char *cm = strchr(pp, ',');
                            size_t l = cm ? (size_t)(cm - pp) : strlen(pp);
                            if (l > 0) {
                                char nm[64];
                                if (l >= sizeof(nm)) l = sizeof(nm) - 1;
                                memcpy(nm, pp, l); nm[l] = 0;
                                while (l > 0 && (nm[l-1] == ' ' || nm[l-1] == '\r')) nm[--l] = 0;
                                tot++;
                                if (seen_get_cg(nm)) seen++;
                            }
                            if (!cm) break;
                            pp = cm + 1;
                        }
                        g->seen = seen;
                        g->total = tot;
                        if (getenv("SIM_TRACE"))
                            fprintf(stderr, "[gallery] cell type10 (%d,%d)-(%d,%d) %d/%d\n",
                                    g->x1, g->y1, g->x2, g->y2, seen, tot);
                    } else if (g->type == 20) {
                        g->seen = seen_get_hsc(g->names) ? 1 : 0;
                        g->total = 1;
                        if (getenv("SIM_TRACE"))
                            fprintf(stderr, "[gallery] cell type20 (%d,%d)-(%d,%d) %s seen=%d\n",
                                    g->x1, g->y1, g->x2, g->y2, g->names, g->seen);
                    } else if (g->type == 22) {
                        char fkey[96], fscr[96];
                        flow_fields(g->names, fkey, sizeof(fkey), fscr, sizeof(fscr));
                        g->seen = seen_get_hsc(fkey) ? 1 : 0;
                        g->total = 1;
                        if (getenv("SIM_TRACE"))
                            fprintf(stderr, "[gallery] cell type22 (%d,%d)-(%d,%d) key=%s script=%s seen=%d\n",
                                    g->x1, g->y1, g->x2, g->y2, fkey, fscr, g->seen);
                    } else if (g->type == 0x1e || g->type == 0x1f) {
                        if (getenv("SIM_TRACE"))
                            fprintf(stderr, "[gallery] cell type%d (%d,%d)-(%d,%d) %s\n",
                                    g->type, g->x1, g->y1, g->x2, g->y2, g->names);
                    } else if (g->type == 2 && g_gal_active &&
                               strncasecmp(g_gal_assets[2], "musmode", 7) == 0) {
                        /* MUSMODE branch has no G10 loop after its type2
                           terminator; hold the script on this wait until the
                           RETURN/MENU nav button is clicked. */
                        g_gal_wait_mus = 1;
                        if (getenv("SIM_TRACE"))
                            fprintf(stderr, "[gallery] music page ready (%d cells), wait nav=%s\n",
                                    g_gal_n, g->names);
                    }
                    g_gal_n++;
                }
            } else if (in->op == 0x003e) {
                /* chara viewer open (view script label CHARA01, exe 0x443810):
                   clears gallery state and opens the CHARAVIEW modal screen
                   driven by the game's _charaview macro. */
                g_gal_active = 0;
                g_gal_yield = 0;
                g_gal_wait_mus = 0;
                g_gal_n = 0;
                g_gal_nav[0] = 0;
                g_gal_scene[0] = 0;
                g_replay_active = 0;
                g_charaview_active = 1;
                if (getenv("SIM_TRACE")) fprintf(stderr, "[charaview] open\n");
            } else if (in->op == 0x0018) {
                /* 引き継ぎ用セーブ画面 (INHERITSAVE sys_inherit_save_*):
                   exe 0x43b150 opens the carry-over save chooser. */
                g40_inherit_pending = 1;
                if (getenv("SIM_TRACE")) fprintf(stderr, "[vm] G40/0018 inherit save chooser\n");
                ev->type = EV_INHERIT;
                g_text_carry = 0; g_carry_read = 0;
                return 1;
            } else if (in->op == 0x0019) {
                /* 前作引き継ぎデータ読み込み (INHERITLOAD): opens the
                   previous-game inheritdata.NNN chooser.  Blocking; main.c
                   resolves it and copies $glo/$map from the chosen file. */
                g40_inherit_load_pending = 1;
                if (getenv("SIM_TRACE")) fprintf(stderr, "[vm] G40/0019 inherit load chooser\n");
                ev->type = EV_INHERIT_LOAD;
                g_text_carry = 0; g_carry_read = 0;
                ev->speaker[0] = ev->text[0] = ev->voice[0] = 0;
                return 1;
            } else if (in->op == 0x0028) {
                /* toggle object 0x200101 (exe 0x42b7b1 -> 0x420350) */
                g40_ui1_on = (n > 0 && raw[0] != 0);
                if (getenv("SIM_TRACE")) fprintf(stderr, "[vm] G40/0028 ui1=%d\n", g40_ui1_on);
            } else if (in->op == 0x0029) {
                /* toggle object 0x200102; zero clears b9/bd/c1 */
                if (n > 0 && raw[0] != 0) {
                    g40_bd = 1; g40_ui2_on = 1;
                } else {
                    g40_b9 = g40_bd = g40_c1 = 0; g40_ui2_on = 0;
                }
                if (getenv("SIM_TRACE")) fprintf(stderr, "[vm] G40/0029 ui2=%d\n", g40_ui2_on);
            } else if (in->op == 0x002a) {
                /* conditional object 0x200102 switch: [on][bank][idx u16]
                   exe compares two variables via 0x42dc60 and always enables
                   0x200102 when on != 0; off clears b9/bd/c1. */
                if (n > 0 && raw[0] != 0) {
                    int bank = n > 1 ? raw[1] : 0;
                    int idx = n > 3 ? (int)(raw[2] | (raw[3] << 8)) : 0;
                    int v = (bank >= 1 && bank <= 7) ? vm_var_get(bank, idx) : 0;
                    /* exe 0x42dc60: op 0 (==) compares $var[bank][idx] with 0 */
                    if (v == 0) g40_bd = 1; else g40_c1 = 1;
                    g40_ui2_on = 1;
                    if (getenv("SIM_TRACE"))
                        fprintf(stderr, "[vm] G40/002a cond bank=%d idx=%d v=%d -> ui2=1\n",
                                bank, idx, v);
                } else {
                    g40_b9 = g40_bd = g40_c1 = 0; g40_ui2_on = 0;
                    if (getenv("SIM_TRACE")) fprintf(stderr, "[vm] G40/002a off\n");
                }
            } else if (in->op == 0x002b) {
                /* toggles 0x5a6c16 inverted: payload 1 -> 0, payload 0 -> 1 */
                g40_flag16 = (n > 0 && raw[0] != 0) ? 0 : 1;
                if (getenv("SIM_TRACE")) fprintf(stderr, "[vm] G40/002b flag16=%d\n", g40_flag16);
            } else if (in->op == 0x002c) {
                /* fade/effect completion: payload 1 or 2 disables object
                   0x200101 once its fade flags 0x5a6bd8/9 are set (exe 0x42b8e9) */
                int sel = n > 0 ? raw[0] : 0;
                if (sel == 1 || sel == 2) g40_ui1_on = 0;
                if (getenv("SIM_TRACE")) fprintf(stderr, "[vm] G40/002c sel=%d ui1=0\n", sel);
            }
        } else if (in->g == 0x50) {
            if (in->op == 0x00) {
                var_clear(2); /* reset $tmp / $glo / $map */
            } else if (in->op == 0x01) {
                uint8_t raw[512];
                uint32_t n = in->dlen < sizeof(raw) ? in->dlen : (uint32_t)sizeof(raw);
                if (n > 0) swap_into(in->data, n, raw);
                var_arith(raw, n);
            } else if (in->op == 0x02) {
                /* conditional assignment: cond[7] + varop[7] */
                uint8_t raw[512];
                uint32_t n = in->dlen < sizeof(raw) ? in->dlen : (uint32_t)sizeof(raw);
                if (n > 0) swap_into(in->data, n, raw);
                if (n >= 14 && cond_eval(raw, n)) var_arith(raw + 7, n - 7);
            } else if (in->op == 0x03) {
                /* exe 0x42e130/0x42e160: set/clear ALL seen flags of both
                   tables (CG [HCG] and scene [HSC]); EXTRA MENU
                   MEMORY COMPLETE 100% / 0% buttons */
                uint8_t raw[8];
                uint32_t n = in->dlen < sizeof(raw) ? in->dlen : (uint32_t)sizeof(raw);
                if (n > 0) swap_into(in->data, n, raw);
                uint8_t v = (n > 0 && raw[0]) ? 1 : 0;
                seen_load();
                int changed = 0;
                for (int i = 0; i < g_seen_cg_n; i++) {
                    if (g_seen_cg[i].on != v) changed = 1;
                    g_seen_cg[i].on = v;
                }
                for (int i = 0; i < g_seen_hsc_n; i++) {
                    if (g_seen_hsc[i].on != v) changed = 1;
                    g_seen_hsc[i].on = v;
                }
                /* official 0x42e130/0x42e160 clear/fill the full 2000 /
                   5000 byte banks as well */
                memset(g_vars[5], v ? 1 : 0, 2000);
                memset(g_vars[6], v ? 1 : 0, 5000);
                if (changed) seen_save();
                if (getenv("SIM_TRACE"))
                    fprintf(stderr, "[seen] all flags = %d (CG=%d HSC=%d)\n",
                            v, g_seen_cg_n, g_seen_hsc_n);
            } else if (in->op == 0x04) {
                /* viewed flag: [on u8][name]; exe handler 0x42be85 tries
                   table A (CG [HCG], 0x42dfa0/0x42dfd0) first, then table B
                   (scene [HSC], 0x42e000/0x42e030). Names not in either
                   master list are ignored. */
                uint8_t raw[600];
                uint32_t n = in->dlen < sizeof(raw) - 1 ? in->dlen : (uint32_t)(sizeof(raw) - 1);
                if (n > 0) swap_into(in->data, n, raw);
                raw[n] = 0;
                if (n >= 2) {
                    int on = raw[0] != 0;
                    char *nm = (char *)raw + 1;
                    seen_load();
                    if (!seen_set_cg(nm, on)) (void)seen_set_hsc(nm, on);
                    if (getenv("SIM_TRACE"))
                        fprintf(stderr, "[seen] %s = %d\n", nm, on);
                }
            } else if (in->op == 0x1e) {
                /* random roll: stores rand()%n (exe 0x42bf7e; title/effect) */
                uint8_t wt[2] = {0, 0};
                uint32_t wn = in->dlen < 2 ? in->dlen : 2;
                for (uint32_t wi = 0; wi < wn; wi++) wt[wi] = nibswap(in->data[wi]);
                int n = wn >= 2 ? (wt[0] | (wt[1] << 8)) : 0;
                if (n > 0) {
                    g_rnd_val[g_rnd_n & 1] = rand() % n;
                    g_rnd_n++;
                    if (getenv("SIM_TRACE"))
                        fprintf(stderr, "[rand] G50/001e %% %d = %d\n", n, g_rnd_val[(g_rnd_n - 1) & 1]);
                }
            } else if (in->op == 0x12d) {
                /* random cursor warp inside rect [x,y,w,h] u16 x4 (exe 0x42c593):
                   SetCursorPos(client origin + (x+rand()%w, y+rand()%h));
                   used by refusal loops (N1_0030_012, 90_MAP06). */
                uint8_t wt[8] = {0};
                uint32_t wn = in->dlen < 8 ? in->dlen : 8;
                for (uint32_t wi = 0; wi < wn; wi++) wt[wi] = nibswap(in->data[wi]);
                if (wn >= 8) {
                    int rx = wt[0] | (wt[1] << 8);
                    int ry = wt[2] | (wt[3] << 8);
                    int rw = wt[4] | (wt[5] << 8);
                    int rh = wt[6] | (wt[7] << 8);
                    if (rw > 0 && rh > 0) {
                        g_warp_x = rx + rand() % rw;
                        g_warp_y = ry + rand() % rh;
                        g_warp_pending = 1;
                        if (getenv("SIM_TRACE"))
                            fprintf(stderr, "[cursor] rand warp rect=%d,%d,%d,%d -> %d,%d\n",
                                    rx, ry, rw, rh, g_warp_x, g_warp_y);
                    }
                }
            } else if (in->op == 0xca || in->op == 0xcc) {
                /* widget geometry config for the UseItem / status overlays:
                   8 u16: x, y, ?, ?, w, h, ?, ? (exe 0x42c13b / 0x42c1af) */
                uint8_t wt[16];
                uint32_t wn = in->dlen < sizeof(wt) ? in->dlen : (uint32_t)sizeof(wt);
                for (uint32_t wi = 0; wi < wn; wi++) wt[wi] = nibswap(in->data[wi]);
                if (wn >= 12) {
                    int idx = (in->op == 0xca) ? 0 : 1;
                    int f[8];
                    for (int k = 0; k < 8; k++)
                        f[k] = (int)(int16_t)(wt[k * 2] | (wt[k * 2 + 1] << 8));
                    if (f[4] > 0 && f[5] > 0) {
                        g_hud_rect[idx][0] = f[0]; g_hud_rect[idx][1] = f[1];
                        g_hud_rect[idx][2] = f[4]; g_hud_rect[idx][3] = f[5];
                    }
                    if (getenv("SIM_TRACE"))
                        fprintf(stderr, "[hud] rect%d x=%d y=%d w=%d h=%d\n",
                                idx, g_hud_rect[idx][0], g_hud_rect[idx][1],
                                g_hud_rect[idx][2], g_hud_rect[idx][3]);
                }
            } else if (in->op == 0xcb || in->op == 0xcd) {
                int on = 0;
                if (in->dlen > 0) on = nibswap(in->data[0]) != 0;
                if (in->op == 0xcb) g_glow_cb = on; else g_glow_cd = on;
            } else if (in->op == 0x12c) {
                /* warp cursor to logical (x,y): [x u16][y u16] */
                uint8_t wt[4] = {0, 0, 0, 0};
                uint32_t wn = in->dlen < 4 ? in->dlen : 4;
                for (uint32_t wi = 0; wi < wn; wi++) wt[wi] = nibswap(in->data[wi]);
                if (wn >= 4) {
                    g_warp_x = wt[0] | (wt[1] << 8);
                    g_warp_y = wt[2] | (wt[3] << 8);
                    g_warp_pending = 1;
                    if (getenv("SIM_TRACE"))
                        fprintf(stderr, "[cursor] warp %d,%d\n", g_warp_x, g_warp_y);
                }
            } else if (in->op == 0x28 || in->op == 0x29) {
                uint8_t wt[8];
                uint32_t wn = in->dlen < 4 ? in->dlen : 4;
                for (uint32_t wi = 0; wi < wn; wi++) wt[wi] = nibswap(in->data[wi]);
                uint32_t ms = 0;
                if (wn >= 4) ms = (uint32_t)wt[0] | ((uint32_t)wt[1] << 8) |
                                  ((uint32_t)wt[2] << 16) | ((uint32_t)wt[3] << 24);
                if (ms > 0 && !getenv("SIM_NOWAIT")) {
                    ev->type = EV_WAIT;
                    ev->wait_ms = (int)ms;
                    return 1;
                }
            } else if (in->op == 0x15) {
                char t[512];
                if (decode_utf8(in->data, in->dlen, t, sizeof(t))) {
                    char m[160];
                    snprintf(m, sizeof(m), "TITLE %s", t);
                    info(m);
                }
            } else if (in->op == 0x37) {
                /* frame/render sync marker (empty payload) used after
                   character 0xcb changes and before UI scripts */
                if (getenv("SIM_TRACE")) fprintf(stderr, "[vm] G50/0037 sync\n");
            }
        }
    }
    return 0;
}

/* ====================================================================== */
/* Official 42,631-byte slot format bridge (old 2016 engine)               */
/* Layout (16 fwrite chunks from exe 0x4527f0 / read at 0x452e80):         */
/*   0x0000 0x02f4  header: SYSTEMTIME[8], CP932 comment@0x10,             */
/*                          $glo[256]@0x190, $map[100]@0x290               */
/*   0x02f4 0x008c  current script frame: char name[128], u32 ip, prev, x  */
/*   0x0380 0x0004  u32 1                                                  */
/*   0x0384 0x0af0  20 saved call frames, same 140-byte layout             */
/*   0x0e74 0x4812  scene block: BG name@+0, actor records@+0x1806          */
/*   0x5686 0x0780  15 actor slots x 0x80                                  */
/*   0x5e06 0x04f8  6 sound channels x 0xd4 (name[128] + params)           */
/*   0x62fe 0x0f50 / 0x724e 0x0f4c / ... default engine tables              */
/* ====================================================================== */
#ifndef OFF_SAVE_LEN
#define OFF_SAVE_LEN 42631u
#endif

static uint32_t off_rd32(const unsigned char *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
static void off_wr32(unsigned char *p, uint32_t v) {
    p[0] = (unsigned char)(v & 0xff);
    p[1] = (unsigned char)((v >> 8) & 0xff);
    p[2] = (unsigned char)((v >> 16) & 0xff);
    p[3] = (unsigned char)((v >> 24) & 0xff);
}

int vm_cp932_to_utf8(const unsigned char *src, int n, char *dst, size_t dsz) {
    if (!src || !dst || dsz == 0) return 0;
    if (n < 0) n = (int)strlen((const char *)src);
    int len = n;
    for (int i = 0; i < n; i++) if (src[i] == 0) { len = i; break; }
    dst[0] = 0;
    iconv_t cd = g_icd;
    int own = 0;
    if (cd == (iconv_t)-1) { cd = iconv_open("UTF-8", "CP932"); own = 1; }
    if (cd == (iconv_t)-1) return 0;
    iconv(cd, NULL, NULL, NULL, NULL);
    char *inp = (char *)src;
    size_t inleft = (size_t)len;
    char *outp = dst;
    size_t outleft = dsz - 1;
    while (inleft > 0) {
        size_t r = iconv(cd, &inp, &inleft, &outp, &outleft);
        if (r == (size_t)-1) {
            if (outleft < 3) break;
            *outp++ = '?'; outleft--; inp++; inleft--;
            iconv(cd, NULL, NULL, NULL, NULL);
        }
    }
    *outp = 0;
    if (own) iconv_close(cd);
    return 1;
}

/* Read a text-macro entry (e.g. _charaview) from srp.pac as UTF-8 lines.
   Macro entries are a sequence of u16-length-prefixed CP932 lines. */
int vm_get_macro_text(const char *name, char *out, size_t outsz) {
    if (!out || outsz == 0) return 0;
    out[0] = 0;
    int ei = find_ent(name);
    if (ei < 0) return 0;
    const uint8_t *raw = g_ents[ei].data;
    uint32_t size = g_ents[ei].size, p = 0;
    size_t o = 0;
    while (p + 2 <= size) {
        uint16_t ln = rd16(raw + p);
        if (ln == 0 || p + 2u + ln > size) break;
        char line[2048];
        int n = ln < (uint16_t)(sizeof(line) - 1) ? ln : (int)(sizeof(line) - 1);
        if (!vm_cp932_to_utf8(raw + p + 2, n, line, sizeof(line))) break;
        size_t ll = strlen(line);
        if (o + ll + 2 >= outsz) break;
        memcpy(out + o, line, ll);
        o += ll;
        out[o++] = '\n';
        out[o] = 0;
        p += 2u + ln;
    }
    return o > 0;
}

int vm_utf8_to_cp932(const char *src, char *dst, size_t dsz) {
    if (!src || !dst || dsz == 0) return 0;
    dst[0] = 0;
    iconv_t cd = iconv_open("CP932", "UTF-8");
    if (cd == (iconv_t)-1) {
        size_t k = 0;
        for (const char *p = src; *p && k + 1 < dsz; p++) {
            unsigned char c = (unsigned char)*p;
            dst[k++] = (c < 0x80) ? (char)c : '?';
        }
        dst[k] = 0;
        return 1;
    }
    char *inp = (char *)src;
    size_t inleft = strlen(src);
    char *outp = dst;
    size_t outleft = dsz - 1;
    while (inleft > 0) {
        size_t r = iconv(cd, &inp, &inleft, &outp, &outleft);
        if (r == (size_t)-1) {
            if (outleft < 2) break;
            unsigned char c = (unsigned char)*inp;
            dst[outp - dst] = (c < 0x80) ? (char)c : '?';
            outp++; outleft--; inp++; inleft--;
            iconv(cd, NULL, NULL, NULL, NULL);
        }
    }
    *outp = 0;
    iconv_close(cd);
    return 1;
}

/* Restore VM state from an official 42,631-byte slot image.
   Returns 1 on success; fills bgm name. Event is left empty so main's
   normal vm_next() re-emits the instruction at the restored PC. */
int vm_official_restore(const unsigned char *buf, uint32_t len,
                        char *bgm, size_t bgmsz) {
    if (!buf || len < OFF_SAVE_LEN) return 0;
    char nm[129];
    memcpy(nm, buf + 0x2f4, 128); nm[128] = 0;
    if (!nm[0]) return 0;
    Script *cur = load_script(nm);
    if (!cur) {
        if (getenv("SIM_TRACE")) fprintf(stderr, "[off] script not found: %s\n", nm);
        return 0;
    }
    uint32_t f0 = off_rd32(buf + 0x2f4 + 128);
    uint32_t f1 = off_rd32(buf + 0x2f4 + 132);
    int ip = (int)f1;
    if (ip < 0 || ip >= cur->n_ins) ip = (int)f0;
    if (ip < 0 || ip >= cur->n_ins) ip = 0;

    /* vars: only $tmp/$glo/$map live in slot saves */
    memset(g_vars[0], 0, (size_t)g_vbank_size[0]);
    memcpy(g_vars[1], buf + 0x190, (size_t)g_vbank_size[1]);
    memcpy(g_vars[2], buf + 0x290, (size_t)g_vbank_size[2]);
    /* $sta (bank 4) and $sys (bank 5) are global system-save banks
       (savedata.000 offsets 0x000/0x100); slot saves do not contain them,
       so preserve the values loaded by sysdata_load().  Story-flow progress
       keys live in $sta[11..153] and must survive loading any slot. */

    g_cur = cur;
    g_ip = ip;
    g_read_row = official_script_evid(cur);
    g_finished = 0;
    g_sp = 0;
    {
        uint32_t depth = off_rd32(buf + 0x380);
        if (depth > 20u) depth = 20u;
        for (uint32_t i = 0; i < depth && g_sp < 64; i++) {
            const unsigned char *r = buf + 0x384 + (size_t)i * 0x8c;
            char sn[129];
            memcpy(sn, r, 128); sn[128] = 0;
            if (!sn[0]) continue;
            Script *fs = load_script(sn);
            if (!fs) continue;
            g_stack[g_sp].s = fs;
            g_stack[g_sp].ip = (int)off_rd32(r + 128);
            g_stack_row[g_sp] = official_script_evid(fs);
            g_sp++;
        }
    }

    char bg[129];
    memcpy(bg, buf + 0x0e74, 128); bg[128] = 0;
    snprintf(g_bg_name, sizeof(g_bg_name), "%s",
             (strcmp(bg, "bl") == 0 || strcmp(bg, "wh") == 0) ? "" : bg);
    g_bg_mode = 1;
    g_fx_name[0] = 0;
    g_cg_anim_active = 0; g_cg_anim_name[0] = 0;
    for (int si = 0; si < 10; si++) g_shake[si].active = 0;
    g_movie_pending = 0;
    g_efx_name[0] = 0; g_efx_tag = 0;
    g_time_name[0] = 0; g_time_show = 0;
    {
        char tn[33];
        memcpy(tn, buf + 0x62fe + 0xf10, 32); tn[32] = 0;
        if (tn[0]) {
            snprintf(g_time_name, sizeof(g_time_name), "%s", tn);
            g_time_show = off_rd32(buf + 0x62fe + 0xf30) ? 1 : 0;
        }
    }
    g_glow_var[0] = 0; g_glow_show = 0; g_glow_val = 0;
    g_glow_disp = 0.0f; g_glow_from = 0.0f; g_glow_anim = 0;
    g_glow_cb = 0; g_glow_cd = 0;
    g_item_cap_slot = -1;
    g_flash_active = 0;
    g_shake_strength = 0;
    g_char_n = 0; g_ti_n = 0;
    vm_menu_clear();
    /* stale script-menu presentation state from the previous scene must not
       survive a load: e.g. loading a map save from the title screen left
       g_menu_base="title2" so draw_script_menu() painted the full-screen
       title over the restored background.  Official restores menu state from
       defaults (or the script re-declares it after the restored ip). */
    snprintf(g_menu_base, sizeof(g_menu_base), "%s", "2_Select_base");
    snprintf(g_menu_button, sizeof(g_menu_button), "%s", "2_Select_button");
    g_menu_bg[0] = 0;
    g_ti_n = 0;
    anim_clear();
    {
        /* chunk5 15 groups x 30 records x 41 bytes: groups 5..14 hold
           the 10 layer slots (name[32], flag@20, x/prio@21, t@25);
           chunk6 has 15 x 0x80 transform slots (x,y,+0x18 sx,+0x1c sy). */
        for (int lid = 0; lid < 10; lid++) {
            const unsigned char *rec = buf + 0x0e74 +
                (size_t)(5 + lid) * 30u * 41u;
            char an[33];
            memcpy(an, rec, 32); an[32] = 0;
            if (!an[0]) continue;
            const unsigned char *sl = buf + 0x5686 + (size_t)(5 + lid) * 0x80;
            float fx = 0.0f, fy = 0.0f, fsx = 1.0f, fsy = 1.0f;
            memcpy(&fx, sl + 0, 4); memcpy(&fy, sl + 4, 4);
            memcpy(&fsx, sl + 0x18, 4); memcpy(&fsy, sl + 0x1c, 4);
            AnimObj *a = &g_anims[lid];
            memset(a, 0, sizeof(*a));
            a->used = 1; a->slot = lid; a->nparts = lid;
            snprintf(a->name, sizeof(a->name), "%s", an);
            a->x1 = a->x2 = fx; a->y1 = a->y2 = fy;
            a->sx1 = a->sx2 = fsx; a->sy1 = a->sy2 = fsy;
            a->t_move = a->t_scale = a->t_hold = 0;
            a->t0 = mono_ms();
            /* decoded official extras: rec +0x20 flag, +0x21 xoff, +0x25 yoff;
               slot +0x4c width / +0x50 height (e.g. fm_C08c 743x2048) */
            a->rec_flag = rec[32];
            a->rec_xoff = (int)off_rd32(rec + 33);
            a->rec_yoff = (int)off_rd32(rec + 37);
            a->img_w = (int)off_rd32(sl + 0x4c);
            a->img_h = (int)off_rd32(sl + 0x50);
        }
    }
    g_text_carry = 0; g_carry_read = 0;
    g_carry_speaker[0] = 0;
    g_carry_text[0] = 0;

    if (bgm && bgmsz) {
        char bn[129];
        memcpy(bn, buf + 0x5e06, 128); bn[128] = 0;
        /* ch0 kind (record+0xc4): 4 = BGM playing, 0 = stopped/empty;
           name[192] + kind@+0xc4, volume@+0xc8 (centi-dB), freq@+0xd0 */
        if (off_rd32(buf + 0x5e06 + 196) == 0) bn[0] = 0;
        snprintf(bgm, bgmsz, "%s", bn);
    }
    if (getenv("SIM_TRACE"))
        fprintf(stderr, "[off] restore script=%s ip=%d (f0=%u f1=%u) sp=%d bg=%s\n",
                nm, g_ip, f0, f1, g_sp, g_bg_name);
    return 1;
}

/* Frame third dword in official saves is the script event id from its
   first instruction G50/0x14 payload u16 (e.g. 90_MAP08 -> 0x3f1=1009). */
static uint32_t official_script_evid(Script *sc) {
    if (!sc || sc->n_ins <= 0) return 0;
    Ins *in = &sc->ins[0];
    if (in->g == 0x50 && in->op == 0x14 && in->dlen >= 2) {
        uint32_t a = nibswap(in->data[0]);
        uint32_t b = nibswap(in->data[1]);
        return a | (b << 8);
    }
    return 0;
}

/* Restore presentation/global state from an internal snapshot archive
   (savedata.995..997). Internal snapshots are taken before entering HUD
   sub-scenes; keep the live VM frame/call stack and modal UI layers so the
   current script can finish its own screen flow. */
int vm_internal_restore(const unsigned char *buf, uint32_t len) {
    if (!buf || len < OFF_SAVE_LEN) return 0;
    memcpy(g_vars[1], buf + 0x190, (size_t)g_vbank_size[1]);
    memcpy(g_vars[2], buf + 0x290, (size_t)g_vbank_size[2]);
    char bn[129];
    memcpy(bn, buf + 0x0e74, 128); bn[128] = 0;
    if (bn[0] && strcmp(bn, "bl") != 0 && strcmp(bn, "wh") != 0)
        snprintf(g_bg_name, sizeof(g_bg_name), "%s", bn);
    char tn[33];
    memcpy(tn, buf + 0x62fe + 0xf10, 32); tn[32] = 0;
    if (tn[0]) {
        snprintf(g_time_name, sizeof(g_time_name), "%s", tn);
        g_time_show = off_rd32(buf + 0x62fe + 0xf30) ? 1 : 0;
    } else {
        g_time_name[0] = 0; g_time_show = 0;
    }
    char bgm[129];
    memcpy(bgm, buf + 0x5e06, 128); bgm[128] = 0;
    if (bgm[0] && g_snd_cb) g_snd_cb(SND_BGM_PLAY, bgm, 0);
    return 1;
}

/* Write the engine-owned fields into an official-format slot buffer that
   was pre-filled with the template and header (time/comment). */
int vm_official_fill(unsigned char *buf, uint32_t len, const char *bgm) {
    if (!buf || len < OFF_SAVE_LEN) return 0;
    memcpy(buf + 0x190, g_vars[1], (size_t)g_vbank_size[1]);
    memcpy(buf + 0x290, g_vars[2], (size_t)g_vbank_size[2]);

    memset(buf + 0x2f4, 0, 0x8c);
    if (g_cur) snprintf((char *)buf + 0x2f4, 128, "%s", g_cur->name);
    off_wr32(buf + 0x2f4 + 128, (uint32_t)g_ip);
    off_wr32(buf + 0x2f4 + 132, (uint32_t)(g_ip > 0 ? g_ip - 1 : 0));
    off_wr32(buf + 0x2f4 + 136, official_script_evid(g_cur));
    int depth = g_sp;
    if (depth < 0) depth = 0;
    if (depth > 20) depth = 20;
    off_wr32(buf + 0x380, (uint32_t)depth);

    memset(buf + 0x384, 0, 0xaf0);
    for (int i = 0; i < depth; i++) {
        unsigned char *r = buf + 0x384 + (size_t)i * 0x8c;
        if (g_stack[i].s) snprintf((char *)r, 128, "%s", g_stack[i].s->name);
        off_wr32(r + 128, (uint32_t)g_stack[i].ip);
        off_wr32(r + 132, (uint32_t)(g_stack[i].ip > 0 ? g_stack[i].ip - 1 : 0));
        off_wr32(r + 136, official_script_evid(g_stack[i].s));
    }

    memset(buf + 0x0e74, 0, 0x80);
    const char *bg = g_bg_name;
    if (bg && bg[0] && strcmp(bg, "bl") != 0 && strcmp(bg, "wh") != 0)
        snprintf((char *)buf + 0x0e74, 128, "%s", bg);
    /* chunk5 actor layer records: groups 5..14, record 0 = name[32] */
    memset(buf + 0x267a, 0, 0x300c);
    memset(buf + 0x5686 + 5 * 0x80, 0, 10 * 0x80);
    {
        uint64_t now = mono_ms();
        for (int lid = 0; lid < 10; lid++) {
            AnimObj *a = &g_anims[lid];
            if (!a->used || !a->name[0]) continue;
            unsigned char *rec = buf + 0x267a + (size_t)lid * 0x4ce;
            memset(rec, 0, 41);
            snprintf((char *)rec, 32, "%s", a->name);
            int iw = a->img_w, ih = a->img_h;
            if (iw <= 0) anim_query_size(a), iw = a->img_w, ih = a->img_h;
            int xoff = a->rec_xoff;
            if (xoff == 0 && iw > 0) xoff = anim_center_xoff(iw);
            /* 41-byte record tail: byte +0x20 flag, dword +0x21 center xoff,
               dword +0x25 yoff (0 in official saves; exe 0x41a0e0/0x433e40) */
            rec[32] = (unsigned char)(a->rec_flag & 0xff);
            off_wr32(rec + 33, (uint32_t)xoff);
            off_wr32(rec + 37, (uint32_t)a->rec_yoff);
            unsigned char *sl = buf + 0x5686 + (size_t)(5 + lid) * 0x80;
            uint64_t el = now >= a->t0 ? now - a->t0 : 0;
            float pm = a->t_move > 0 ? (float)el / (float)a->t_move : 1.0f;
            if (pm < 0) pm = 0; if (pm > 1) pm = 1;
            float ps = a->t_scale > 0 ? (float)el / (float)a->t_scale : 1.0f;
            if (ps < 0) ps = 0; if (ps > 1) ps = 1;
            float fx = a->x1 + (a->x2 - a->x1) * pm;
            float fy = a->y1 + (a->y2 - a->y1) * pm;
            float fsx = a->sx1 + (a->sx2 - a->sx1) * ps;
            float fsy = a->sy1 + (a->sy2 - a->sy1) * ps;
            memcpy(sl + 0, &fx, 4); memcpy(sl + 4, &fy, 4);
            memcpy(sl + 0x18, &fsx, 4); memcpy(sl + 0x1c, &fsy, 4);
            { float one = 1.0f;
              for (int k = 0; k < 6; k++) memcpy(sl + 0x20 + k * 4, &one, 4); }
            /* slot canvas size consumed by exe 0x433e40 as image w/h */
            off_wr32(sl + 0x4c, (uint32_t)(iw > 0 ? iw : 743));
            off_wr32(sl + 0x50, (uint32_t)(ih > 0 ? ih : 2048));
        }
    }

    /* g8 tail time overlay (name[32] @+0xf10, show u32 @+0xf30) */
    {
        unsigned char *tmr = buf + 0x62fe + 0xf10;
        memset(tmr, 0, 32);
        const char *tn = g_time_name;
        if (g_time_show && tn && tn[0]) snprintf((char *)tmr, 32, "%s", tn);
        off_wr32(buf + 0x62fe + 0xf30, (g_time_show && tn && tn[0]) ? 1u : 0u);
    }

    /* chunk7 audio channels: 6 x 0xd4, name[192] + 20-byte params */
    memset(buf + 0x5e06, 0, 0x4f8);
    {
        unsigned char *r0 = buf + 0x5e06;
        if (bgm && bgm[0]) snprintf((char *)r0, 192, "%s", bgm);
        off_wr32(r0 + 192, 1u);
        off_wr32(r0 + 196, (bgm && bgm[0]) ? 4u : 0u);
        off_wr32(r0 + 200, 0xfffff735u);
        off_wr32(r0 + 204, 0u);
        off_wr32(r0 + 208, 44100u);
        for (int k = 1; k < 6; k++) {
            unsigned char *r = buf + 0x5e06 + (size_t)k * 0xd4;
            off_wr32(r + 192, 1u);           /* initialized flag */
            if (k == 5) snprintf((char *)r, 192, "%s", "sse_002");
            off_wr32(r + 196, k == 5 ? 1u : 0u); /* channel kind */
            off_wr32(r + 200, k == 1 ? 0xfffffe0bu : 0xfffffc17u);
            off_wr32(r + 204, 0u);           /* pan */
            off_wr32(r + 208, 0u);
        }
    }
    return 1;
}
