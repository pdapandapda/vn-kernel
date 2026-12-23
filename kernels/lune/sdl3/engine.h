#ifndef ENGINE_H
#define ENGINE_H

#include <stdint.h>
#include <stddef.h>
#include <stdio.h>

typedef enum { EV_NONE = 0, EV_TEXT, EV_CHOICE, EV_MENU, EV_END, EV_WAIT, EV_STATUS, EV_INHERIT, EV_NAME, EV_INHERIT_LOAD, EV_MOVIE } EvType;

typedef struct {
    EvType type;
    char speaker[96];
    char text[4096];
    char voice[48];
    int nopts;
    char opt_text[12][512];
    char opt_label[12][64];
    char info[160];
    int wait_ms;
    int name_mode; /* EV_NAME: 0=1 field, 1=氏/名, 2=+渾名, 3=+渾名1/2, 4=5 fields */
    int read;      /* text line already seen (official read-text bit) */
    char movie[96]; /* EV_MOVIE: G20/012c movie file name */
    int movie_flag; /* EV_MOVIE: payload u8 */
    int movie_arg;  /* EV_MOVIE: payload u16 */
} Event;

typedef struct {
    int w, h;
    int place_x, place_y;
    int place_top;
    int canvas_w, canvas_h;
    int has_alpha;
    uint8_t *rgba;
} Image;

int  vm_init(const char *pac_path);
int  vm_set_entry(const char *name);
int  vm_next(Event *ev);
void vm_choose(int idx);
int  vm_title_count(void);
void vm_title_rect(int i, int *x, int *y, int *w, int *h);
const char *vm_title_label(int i);
void vm_title_pick(int idx);
const char *vm_cur_script(void);
int  vm_stack_depth(void);
void vm_set_info_cb(void (*cb)(const char *msg));

typedef enum {
    SND_BGM_PLAY = 0,
    SND_BGM_STOP,
    SND_SE_PLAY,
    SND_SE_STOP,
    SND_VOICE_PLAY,
    SND_VOICE_STOP,
    SND_GENERIC_PLAY,
    SND_VOLUME
} SoundKind;

void vm_set_sound_cb(void (*cb)(int kind, const char *name, int arg));
typedef enum { SYS_EXIT = 0, SYS_OPEN_URL, SYS_OPEN_LOAD, SYS_OPEN_SAVE } SysKind;
void vm_set_sys_cb(void (*cb)(int kind, const char *arg));
void vm_set_trace_cb(void (*cb)(const char *script, int ip, int g, int op, const char *arg));
int  vm_cur_ip(void);
int  vm_cur_ins_count(void);
const char *vm_stack_script(int i);
int  vm_stack_ip(int i);
int  vm_anim_count(void);
int  vm_anim_get(int idx, char *name, size_t nsz, float *x, float *y, float *sx, float *sy);
int  vm_var_get(int bank, int idx);
int  vm_var_set(int bank, int idx, int val);
const char *vm_var_bank_name(int bank);
int  vm_serialize(FILE *f, const Event *ev, int have, int sel);
int  vm_deserialize(FILE *f, Event *ev, int *have, int *sel);
int  vm_var_name_get(const char *name);
const char *vm_efx_name(void);
int  vm_efx_tag(void);
const char *vm_time_name(void);
int  vm_time_show(void);
const char *vm_glow_var(void);
int  vm_glow_show(void);
int  vm_glow_value(void);
float vm_glow_value_f(void);
int  vm_glow_rev(void);
int  vm_hud_show(int which);
int  vm_take_cursor_warp(int *x, int *y);
int  vm_hud_rect(int which, int *x, int *y, int *w, int *h);
int  vm_item_cap_slot(void);
int  vm_call_script(const char *name);
int  vm_seen_get(const char *name);
void vm_seen_store_system(unsigned char *hsc, unsigned char *cgv);
void vm_seen_load_system(const unsigned char *hsc, const unsigned char *cgv);
void vm_readtext_load_system(const unsigned char *mat);
void vm_readtext_store_system(unsigned char *mat);
int  vm_cg_percent(void);
int  vm_cg_seen_total(int *seen, int *total);
int  vm_rnd_val(void);
int  vm_gallery_active(void);
int  vm_charaview_active(void);
void vm_charaview_close(void);
int  vm_replay_active(void); /* HSCENE scene replaying from EXTRA gallery */
int  vm_gallery_count(void);
int  vm_gallery_item(int i, int *type, int *x1, int *y1, int *x2, int *y2,
                     char *names, size_t nsz);
const char *vm_gallery_asset(int i);
int  vm_gallery_counts(int i, int *seen, int *total);
int  vm_gallery_click(int mx, int my);
const char *vm_gallery_take_scene(void);
void vm_set_capture_cb(void (*cb)(int slot));
void vm_set_internal_load_cb(int (*cb)(int slot));
int  vm_dummy_block(void);
int  vm_roulette_state(int *elapsed_ms, int *result, const char **name);
int  vm_inherit_pending(void);
int  vm_inherit_load_pending(void);
void vm_inherit_load_resolve(int slot);
void vm_inherit_resolve(int slot);
int  vm_internal_restore(const unsigned char *buf, uint32_t len);
void vm_set_asset_size_cb(void (*cb)(const char *name, int *w, int *h));
int  vm_flash_get(float *r, float *g, float *b, float *alpha);
int  vm_shake_get(float *dx, float *dy);
int  vm_anim_serialize(FILE *f);
int  vm_anim_deserialize(FILE *f);
int  vm_menu_serialize(FILE *f);
int  vm_ext_serialize(FILE *f);
int  vm_ext_deserialize(FILE *f, int *loaded);
int  vm_cg_serialize(FILE *f);
int  vm_cg_deserialize(FILE *f, int *loaded);
int  vm_menu_deserialize(FILE *f, int *loaded);
void vm_menu_restore_fallback(void);

#define OFF_SAVE_LEN 42631u
int  vm_official_restore(const unsigned char *buf, uint32_t len, char *bgm, size_t bgmsz);
int  vm_official_fill(unsigned char *buf, uint32_t len, const char *bgm);
int  vm_cp932_to_utf8(const unsigned char *src, int n, char *dst, size_t dsz);
int  vm_get_macro_text(const char *name, char *out, size_t outsz);
const uint8_t *vm_script_entry(const char *name, uint32_t *size);
int  vm_utf8_to_cp932(const char *src, char *dst, size_t dsz);
const char *vm_player_name(int idx);
const char *vm_player_default_name(int idx);
void vm_player_name_set(int idx, const char *utf8);
void vm_player_default_name_set(int idx, const char *utf8);
int  vm_player_name_valid(const char *utf8);


int  ui_init(const char *srp_path);
int  ui_load(const char *name, Image *out);
int  ui_chara_layers(const char *fm_name, char out[4][64]);
int  ui_file_layers(const char *fm_name, char out[4][64]);
const char *vm_menu_base(void);
const char *vm_menu_button(void);
const char *vm_menu_bg(void);

/* ---------- generic script menus (G10/0x29,0x2b,0x32,0x33,0x34) ---------- */
typedef struct {
    int kind;          /* 1 = image button (0x34 cmd 0x20), 2 = title hit rect
                          (0x32), 3 = text button (0x33/0x34 0x10), 4 = value text */
    int x, y, w, h;    /* destination rect */
    int sx, sy;        /* source rect in vm_menu_sheet() (kind 1) */
    int visible;       /* shown under current $map / glow flags */
    int special;       /* 1 = UseItem, 2 = status widget */
    char label[64];    /* jump target label */
    char hover_se[32];
    char click_se[32];
    char text[96];     /* extra text (kind 4 variable name etc.) */
    int slot;          /* index used for $map visibility */
} MenuItemView;

int  vm_menu_view_count(void);
int  vm_menu_view_get(int i, MenuItemView *out);
const char *vm_menu_sheet(void);
int  vm_menu_pick(int i);
int  vm_menu_back(void);
int  vm_status_close(void);
int  vm_menu_waiting(void);
void vm_menu_clear(void);
void vm_set_glow_flags(int cb, int cd);

const char *vm_bg_name(void);
int vm_bg_mode(void);
/* G20/000c animated CG layer (tall-CG scroll / bg pan-zoom) */
int vm_cg_anim_get(char *name, size_t nsz, int *x1, int *y1, int *x2, int *y2,
                   int *sx1, int *sy1, int *sx2, int *sy2, int *dur, int *kind);
unsigned vm_cg_anim_serial(void);
/* G20/0262: 10-slot per-layer shake/tween controller */
int vm_shake_slot_get(int idx, int *active, int *xs, int *xe, int *ys, int *ye,
                      int *dur, int *count, int *mode6, unsigned *serial);
const char *vm_fx_name(void);
const int *vm_fx_args(void);
void vm_fx_end(void);
int  vm_char_count(void);
void vm_char_get(int i, char *name, size_t nsz, float *x, float *sx, float *sy);
int  vm_win_style(void);
void vm_set_win_style(int s);
/* runtime SYSTEM-menu settings that affect VM behaviour: ejaculation-spot
   auto choices (espot I/F/P/E: 0 = show choices, 1 = first, 2 = second),
   finish flash/SE toggle, ecstasy-navigation on/off + start count 1..5. */
void vm_set_user_cfg(int espot_i, int espot_f, int espot_p, int espot_e,
                     int finish_effect, int ecstasy_on, int ecstasy_count);
#endif
