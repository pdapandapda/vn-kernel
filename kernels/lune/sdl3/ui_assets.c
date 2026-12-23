#include "ui_assets.h"
#include "engine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef __GLIBC__
#include <malloc.h>
#endif

#define UI_CACHE_MAX 256
#define UI_TEX_DEFAULT_MB 96

typedef struct {
    char name[64];
    int tint;
    UiTex t;
    int used;
    size_t bytes;
} Entry;

static Entry g_cache[UI_CACHE_MAX];
static int g_ncache;
static size_t g_cache_bytes;
static size_t g_budget_bytes;
static int g_frame;
static SDL_Renderer *g_uren;
float ui_global_alpha = 1.0f;

static void ensure_budget(void) {
    if (g_budget_bytes == 0) {
        const char *e = getenv("SIM_TEX_MB");
        int mb = (e && *e) ? atoi(e) : UI_TEX_DEFAULT_MB;
        if (mb < 16) mb = 16;
        if (mb > 4096) mb = 4096;
        g_budget_bytes = (size_t)mb * 1024u * 1024u;
    }
}

/* Frame counter: textures referenced during the current frame are pinned
   (never evicted mid-frame) because the background pointers stored in
   main.c point straight into cache entries. */
void ui_tex_frame_tick(void) {
    g_frame++;
    if (g_frame == 0) g_frame = 1;
}

static void entry_evict(int i) {
    Entry *e = &g_cache[i];
    if (!e->used) return;
    if (e->t.tex) SDL_DestroyTexture(e->t.tex);
    if (e->bytes && g_cache_bytes >= e->bytes) g_cache_bytes -= e->bytes;
    else g_cache_bytes = 0;
    memset(e, 0, sizeof(*e));
    if (g_ncache > 0) g_ncache--;
}

/* pick least recently used entry that was not touched in the current frame;
   entries with no texture (negative cache) are preferred first */
static int pick_victim(int protect) {
    int best = -1;
    uint64_t best_lru = 0;
    int best_null = -1;
    for (int i = 0; i < UI_CACHE_MAX; i++) {
        if (i == protect || !g_cache[i].used) continue;
        if (g_cache[i].t.lru == g_frame && g_frame != 0) continue;
        if (!g_cache[i].t.tex) { best_null = i; break; }
        if (best < 0 || (uint64_t)g_cache[i].t.lru < best_lru) {
            best = i; best_lru = (uint64_t)g_cache[i].t.lru;
        }
    }
    return best_null >= 0 ? best_null : best;
}

void ui_tex_shutdown(void) {
    for (int i = 0; i < UI_CACHE_MAX; i++) {
        if (g_cache[i].used) entry_evict(i);
    }
    g_ncache = 0;
    g_cache_bytes = 0;
}

UiTex *ui_tex_get(SDL_Renderer *ren, const char *name, int tint_dark) {
    g_uren = ren;
    ensure_budget();
    if (!name || !*name) return NULL;
    for (int i = 0; i < UI_CACHE_MAX; i++) {
        Entry *e = &g_cache[i];
        if (e->used && e->tint == tint_dark && strcmp(e->name, name) == 0) {
            e->t.lru = g_frame;
            return &e->t;
        }
    }
    int slot = -1;
    if (g_ncache < UI_CACHE_MAX) {
        for (int i = 0; i < UI_CACHE_MAX; i++)
            if (!g_cache[i].used) { slot = i; break; }
    } else {
        slot = pick_victim(-1);
    }
    if (slot < 0) return NULL;
    if (g_cache[slot].used) entry_evict(slot);
    Entry *e = &g_cache[slot];
    memset(e, 0, sizeof(*e));
    snprintf(e->name, sizeof(e->name), "%s", name);
    e->tint = tint_dark;
    e->used = 1;
    g_ncache++;
    e->t.lru = g_frame;
    Image im;
    memset(&im, 0, sizeof(im));
    if (ui_load(name, &im) && im.w > 0 && im.h > 0) {
        if (getenv("SIM_TRACE") && strncmp(name, "title", 5) == 0) {
            fprintf(stderr, "[tex] %s %dx%d canvas=%dx%d px=%d pt=%d\n", name, im.w, im.h, im.canvas_w, im.canvas_h, im.place_x, im.place_top);
        }
        if (getenv("SIM_TRACE") && name[0] == 'C' && name[1] == '0') {
            int z = 0;
            for (int i = 0; i < im.w * im.h; i++) if (im.rgba[i * 4 + 3] == 0) z++;
            fprintf(stderr, "[tex] %s %dx%d alpha0=%d\n", name, im.w, im.h, z);
        }
        if (tint_dark == 2) {
            /* G20/0x0001 style 1 sepia/monochrome flashback filter:
               measured against Lutris screenshots (average gray + warm ramp) */
            for (int i = 0; i < im.w * im.h; i++) {
                float r = im.rgba[i * 4 + 0], g = im.rgba[i * 4 + 1], b = im.rgba[i * 4 + 2];
                float gray = (r + g + b) / 3.0f;
                float nr = gray * 0.955f + 43.3f;
                float ng = gray * 0.9785f + 31.1f;
                float nb = gray * 1.0f;
                im.rgba[i * 4 + 0] = (uint8_t)(nr > 255 ? 255 : (nr < 0 ? 0 : nr));
                im.rgba[i * 4 + 1] = (uint8_t)(ng > 255 ? 255 : (ng < 0 ? 0 : ng));
                im.rgba[i * 4 + 2] = (uint8_t)(nb > 255 ? 255 : (nb < 0 ? 0 : nb));
            }
        } else if (tint_dark) {
            for (int i = 0; i < im.w * im.h; i++) {
                im.rgba[i * 4 + 0] = (uint8_t)(im.rgba[i * 4 + 0] * 0.105f);
                im.rgba[i * 4 + 1] = (uint8_t)(im.rgba[i * 4 + 1] * 0.10f);
                im.rgba[i * 4 + 2] = (uint8_t)(im.rgba[i * 4 + 2] * 0.115f);
            }
        }
        SDL_Texture *t = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32,
                                           SDL_TEXTUREACCESS_STATIC, im.w, im.h);
        if (t) {
            SDL_UpdateTexture(t, NULL, im.rgba, im.w * 4);
            int ok = SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
            SDL_BlendMode bm = SDL_BLENDMODE_NONE;
            SDL_GetTextureBlendMode(t, &bm);
            if (getenv("SIM_TRACE")) fprintf(stderr, "[blend] %s set=%d bm=%d\n", name, ok, (int)bm);
            e->t.tex = t;
            e->t.w = im.w;
            e->t.h = im.h;
            e->t.px = im.place_x;
            e->t.py = im.place_y;
            e->t.pt = im.place_top;
            e->t.cw = im.canvas_w;
            e->t.ch = im.canvas_h;
            e->bytes = (size_t)im.w * (size_t)im.h * 4u;
            g_cache_bytes += e->bytes;
        }
    }
    free(im.rgba);
    /* evict least-recently-used textures until back inside the budget;
       never evict anything touched this frame (bg / prev-bg / UI sheets) */
    while (g_cache_bytes > g_budget_bytes) {
        int v = pick_victim(slot);
        if (v < 0) break;
        if (getenv("SIM_TRACE"))
            fprintf(stderr, "[tex] evict %s (%zuKB) total=%zuKB\n",
                    g_cache[v].name, g_cache[v].bytes / 1024, g_cache_bytes / 1024);
        entry_evict(v);
    }
    /* freshly freed decode buffers (up to several MB per image) tend to stay
       in glibc's heap arenas; hand pages back to the OS after an eviction */
#ifdef __GLIBC__
    if (g_cache_bytes > 0) malloc_trim(0);
#endif
    return &e->t;
}

void ui_draw(UiTex *t, float x, float y) {
    if (!t) return;
    t->lru = g_frame;
    if (!t->tex) return;
    if (ui_global_alpha < 1.0f) {
        Uint8 a = (Uint8)((ui_global_alpha <= 0 ? 0 : ui_global_alpha) * 255.0f);
        SDL_SetTextureBlendMode(t->tex, SDL_BLENDMODE_BLEND);
        SDL_SetTextureAlphaMod(t->tex, a);
    }
    SDL_FRect dst = { x, y, (float)t->w, (float)t->h };
    SDL_RenderTexture(g_uren, t->tex, NULL, &dst);
    if (ui_global_alpha < 1.0f) SDL_SetTextureAlphaMod(t->tex, 255);
}

void ui_draw_crop(UiTex *t, float sx, float sy, float sw, float sh,
                  float dx, float dy, float dw, float dh) {
    if (!t) return;
    t->lru = g_frame;
    if (!t->tex || sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0) return;
    SDL_SetTextureBlendMode(t->tex, SDL_BLENDMODE_BLEND);
    if (ui_global_alpha < 1.0f) {
        Uint8 a = (Uint8)((ui_global_alpha <= 0 ? 0 : ui_global_alpha) * 255.0f);
        SDL_SetTextureAlphaMod(t->tex, a);
    }
    SDL_FRect src = { sx, sy, sw, sh };
    SDL_FRect dst = { dx, dy, dw, dh };
    SDL_RenderTexture(g_uren, t->tex, &src, &dst);
    if (ui_global_alpha < 1.0f) SDL_SetTextureAlphaMod(t->tex, 255);
}

void ui_draw_scaled(UiTex *t, float x, float y, float w, float h) {
    if (!t) return;
    t->lru = g_frame;
    if (!t->tex) return;
    SDL_SetTextureBlendMode(t->tex, SDL_BLENDMODE_BLEND);
    if (ui_global_alpha < 1.0f) {
        Uint8 a = (Uint8)((ui_global_alpha <= 0 ? 0 : ui_global_alpha) * 255.0f);
        SDL_SetTextureAlphaMod(t->tex, a);
    }
    float sx0 = 0, sy0 = 0, sx1 = (float)t->w, sy1 = (float)t->h;
    float x0 = x, y0 = y, x1 = x + w, y1 = y + h;
    if (x0 < 0) { sx0 += (-x0) / w * t->w; x0 = 0; }
    if (y0 < 0) { sy0 += (-y0) / h * t->h; y0 = 0; }
    if (x1 > 1280) { sx1 -= (x1 - 1280) / w * t->w; x1 = 1280; }
    if (y1 > 720) { sy1 -= (y1 - 720) / h * t->h; y1 = 720; }
    if (x1 <= x0 || y1 <= y0) {
        if (ui_global_alpha < 1.0f) SDL_SetTextureAlphaMod(t->tex, 255);
        return;
    }
    SDL_FRect src = { sx0, sy0, sx1 - sx0, sy1 - sy0 };
    SDL_FRect dst = { x0, y0, x1 - x0, y1 - y0 };
    SDL_RenderTexture(g_uren, t->tex, &src, &dst);
    if (ui_global_alpha < 1.0f) SDL_SetTextureAlphaMod(t->tex, 255);
}
