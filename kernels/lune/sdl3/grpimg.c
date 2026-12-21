#include "engine.h"
#include "patch.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <strings.h>

typedef struct { char name[64]; uint32_t off, size; } GrpEnt;
typedef struct { char path[1200]; GrpEnt *ge; int n; } GrpPac;
static GrpPac g_pacs[8];
static int g_npacs;
static void load_chara_macro(const char *srp_path);
static void load_file_macro(const char *srp_path);

static uint16_t r16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t r32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}


/* Resolve a path whose file name may differ in case (Linux is case-sensitive;
   some releases ship AGRD.PAC/MUS.PAC etc.).  Falls back to a case-insensitive
   directory scan.  Returns 1 and stores the real path in out. */
static int resolve_ci(const char *path, char *out, size_t osz) {
    if (fopen(path, "rb")) { snprintf(out, osz, "%s", path); return 1; }
    char dir[600]; const char *base;
    const char *slash = strrchr(path, '/');
    if (slash) {
        size_t n = (size_t)(slash - path + 1);
        if (n >= sizeof(dir)) return 0;
        memcpy(dir, path, n); dir[n] = 0; base = slash + 1;
    } else { dir[0] = 0; base = path; }
    DIR *d = opendir(dir[0] ? dir : ".");
    if (!d) return 0;
    struct dirent *de; int ok = 0;
    while ((de = readdir(d))) {
        if (strcasecmp(de->d_name, base) == 0) {
            snprintf(out, osz, "%s%s", dir, de->d_name);
            ok = 1; break;
        }
    }
    closedir(d);
    return ok;
}

static int add_pac(const char *path) {
    char real[1200];
    if (!resolve_ci(path, real, sizeof(real))) return 0;
    FILE *f = fopen(real, "rb");
    if (!f) return 0;
    uint8_t h[7];
    if (fread(h, 1, 7, f) != 7) { fclose(f); return 0; }
    int cnt = r16(h), nl = h[2];
    uint32_t data_off = r32(h + 3);
    uint8_t *idx = (uint8_t *)malloc((size_t)cnt * (nl + 12));
    if (!idx) { fclose(f); return 0; }
    if (fread(idx, 1, (size_t)cnt * (nl + 12), f) != (size_t)cnt * (nl + 12)) {
        free(idx); fclose(f); return 0;
    }
    fclose(f);
    if (g_npacs >= 8) { free(idx); return 0; }
    GrpPac *p = &g_pacs[g_npacs++];
    snprintf(p->path, sizeof(p->path), "%s", real);
    p->ge = (GrpEnt *)calloc((size_t)cnt, sizeof(GrpEnt));
    p->n = cnt;
    for (int i = 0; i < cnt; i++) {
        const uint8_t *e = idx + (size_t)i * (nl + 12);
        int k = 0;
        while (k < nl && k < 63 && e[k]) { p->ge[i].name[k] = (char)e[k]; k++; }
        p->ge[i].name[k] = 0;
        p->ge[i].off = data_off + r32(e + nl);
        p->ge[i].size = r32(e + nl + 8);
    }
    free(idx);
    return 1;
}

int ui_init(const char *srp_path) {
    (void)srp_path;
    const char *names[] = { "Agrd.pac", "Bgrd.pac", "Cgrd.pac", "Dgrd.pac", "grd_2.pac", NULL };
    for (int i = 0; names[i]; i++) {
        char path[1200];
        if (patch_resolve(names[i], path, sizeof(path))) add_pac(path);
    }
    load_chara_macro(NULL);
    load_file_macro(NULL);
    return g_npacs > 0;
}

static int grp_rle(const uint8_t *src, int n, uint8_t *dst, int expect) {
    int i = 0, o = 0;
    while (i < n && o < expect) {
        int c = src[i++];
        int cnt = c & 0x7f;
        if (cnt == 0) { if (c & 0x80) i++; continue; }
        if (c & 0x80) {
            if (i >= n) break;
            uint8_t v = src[i++];
            while (cnt-- > 0 && o < expect) dst[o++] = v;
        } else {
            while (cnt-- > 0 && i < n && o < expect) dst[o++] = src[i++];
        }
    }
    return o;
}


/* ---- 2018 engine GRP method 0xa2: Huffman + escape-byte LZSS ----------
   Each channel block (length L from the 32-byte GRP header):
     u32 nsym, u32 L, u32 freq[256], then Huffman bitstream (LSB-first).
   Huffman output is a buffer starting with:
     u32 plane_size, u32 buf_len, u32 escape, then LZSS data of buf_len-12
   bytes (backreferences: esc, dist(>esc ? dist-1), len). */
typedef struct { long w[512]; int l[512], r[512], par[512], root, n; } HTree;

static int htree_build(HTree *t, const uint32_t *freq) {
    for (int i = 0; i < 256; i++) {
        t->w[i] = (long)freq[i]; t->l[i] = t->r[i] = -1; t->par[i] = -1;
    }
    t->n = 256;
    for (int step = 0; step < 255; step++) {
        int a = -1, b = -1;
        for (int i = 0; i < t->n; i++) {
            if (t->par[i] != -1) continue;
            if (a < 0 || t->w[i] < t->w[a]) { b = a; a = i; }
            else if (b < 0 || t->w[i] < t->w[b]) { b = i; }
        }
        if (a < 0 || b < 0) return 0;
        int p = t->n++;
        t->w[p] = t->w[a] + t->w[b];
        t->l[p] = a; t->r[p] = b; t->par[p] = -1;
        t->par[a] = p; t->par[b] = p;
    }
    t->root = t->n - 1;
    return 1;
}

static uint8_t *grp_decode_a2(const uint8_t *src, uint32_t L, uint32_t *out_len) {
    if (L < 1032) return NULL;
    uint32_t nsym = r32(src), blen = r32(src + 4);
    if (blen > L) blen = L;
    if (nsym == 0 || nsym > 16u * 1024 * 1024) return NULL;
    uint32_t freq[256];
    for (int i = 0; i < 256; i++) freq[i] = r32(src + 8 + (size_t)i * 4);
    HTree t;
    if (!htree_build(&t, freq)) return NULL;
    const uint8_t *bits = src + 1032;
    uint32_t nbits = (blen > 1032) ? (blen - 1032) * 8 : 0;
    uint8_t *hb = (uint8_t *)malloc(nsym);
    if (!hb) return NULL;
    uint32_t bp = 0;
    for (uint32_t i = 0; i < nsym; i++) {
        int node = t.root;
        while (node >= 256) {
            if (bp >= nbits) { free(hb); return NULL; }
            int bit = (bits[bp >> 3] >> (bp & 7)) & 1;
            bp++;
            node = bit ? t.r[node] : t.l[node];
        }
        hb[i] = (uint8_t)node;
    }
    if (nsym < 12) { free(hb); return NULL; }
    uint32_t outsz = r32(hb), inlen = r32(hb + 4), esc = r32(hb + 8);
    if (inlen < 12 || inlen - 12 > nsym || outsz == 0 || outsz > 8u * 1024 * 1024) {
        free(hb); return NULL;
    }
    uint8_t *ob = (uint8_t *)calloc(outsz, 1);
    if (!ob) { free(hb); return NULL; }
    uint32_t o = 0, in = 12, inend = inlen;
    int escv = (int)(esc & 0xff);
    while (in < inend && o < outsz) {
        int c = hb[in++];
        if (c != escv) {
            ob[o++] = (uint8_t)c;
        } else {
            if (in >= inend) break;
            int n = hb[in++];
            if (n == escv) {
                ob[o++] = (uint8_t)c;
            } else {
                if (n > escv) n--;
                if (in >= inend) break;
                int m = hb[in++];
                for (int k = 0; k < m && o < outsz; k++) {
                    ob[o] = (n > 0 && (uint32_t)n <= o) ? ob[o - n] : 0;
                    o++;
                }
            }
        }
    }
    free(hb);
    *out_len = outsz;
    return ob;
}

/* The GRP colour planes store arbitrary RGB (often pure white) in fully
   transparent pixels: expression overlays are sparse patches whose alpha=0
   area was filled with white.  Straight-alpha textures are sampled with
   bilinear filtering when sprites are scaled (e.g. character viewer at
   ~0.43x), so the transparent white neighbours get interpolated into the
   edge colour and produce the bright outline/seam around face parts.
   Bleed colour from adjacent visible texels into alpha=0 texels (keeping
   straight alpha and the normal BLEND mode); a 1-texel rim is all the
   bilinear tap can reach, and leaving alpha untouched keeps the coverage
   identical while removing the white fringe. */
static void bleed_transparent_rgb(uint8_t *rgba, int w, int h) {
    if (!rgba || w <= 0 || h <= 0) return;
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            uint8_t *p = rgba + ((size_t)y * (size_t)w + (size_t)x) * 4;
            if (p[3] != 0) continue;
            unsigned sr = 0, sg = 0, sb = 0, sw = 0;
            for (int dy = -1; dy <= 1; dy++) {
                int ny = y + dy;
                if (ny < 0 || ny >= h) continue;
                const uint8_t *row = rgba + (size_t)ny * (size_t)w * 4;
                for (int dx = -1; dx <= 1; dx++) {
                    if (dx == 0 && dy == 0) continue;
                    int nx = x + dx;
                    if (nx < 0 || nx >= w) continue;
                    const uint8_t *q = row + (size_t)nx * 4;
                    unsigned a = q[3];
                    if (a == 0) continue;
                    sr += (unsigned)q[0] * a;
                    sg += (unsigned)q[1] * a;
                    sb += (unsigned)q[2] * a;
                    sw += a;
                }
            }
            if (sw) {
                p[0] = (uint8_t)((sr + sw / 2) / sw);
                p[1] = (uint8_t)((sg + sw / 2) / sw);
                p[2] = (uint8_t)((sb + sw / 2) / sw);
            }
        }
    }
}

int ui_load(const char *name, Image *out) {
    memset(out, 0, sizeof(*out));
    for (int pi = 0; pi < g_npacs; pi++) {
        GrpPac *p = &g_pacs[pi];
        int idx = -1;
        for (int i = 0; i < p->n; i++)
            if (strcmp(p->ge[i].name, name) == 0) { idx = i; break; }
        if (idx < 0) continue;
        FILE *f = fopen(p->path, "rb");
        if (!f) continue;
        uint32_t sz = p->ge[idx].size;
        uint8_t *b = (uint8_t *)malloc(sz);
        if (!b) { fclose(f); continue; }
        fseek(f, (long)p->ge[idx].off, SEEK_SET);
        size_t got = fread(b, 1, sz, f);
        fclose(f);
        if (got != sz || sz < 32) { free(b); continue; }
        int mode = r16(b), cw = r16(b + 2), ch = r16(b + 4);
        int w8 = r16(b + 8), w10 = r16(b + 10), w12 = r16(b + 12), w14 = r16(b + 14);
        uint32_t ssz[4] = { r32(b + 16), r32(b + 20), r32(b + 24), r32(b + 28) };
        if (mode == 0xf002 || (ssz[0] == 0 && ssz[1] == 0 && ssz[2] == 0 && ssz[3] == 0)) {
            out->canvas_w = cw; out->canvas_h = ch;
            free(b);
            return 1;
        }
        int W = (w10 - w8) & 0xffff, H = (w14 - w12) & 0xffff;
        if (W <= 0 || H <= 0 || W > 4096 || H > 4096) { free(b); continue; }
        int plane = W * H;
        uint8_t *chs[4];
        for (int c = 0; c < 4; c++) chs[c] = (uint8_t *)calloc((size_t)plane, 1);
        int off = 32;
        int method = b[1];
        for (int c = 0; c < 4; c++) {
            if (ssz[c] && ssz[c] <= sz - 32) {
                if (method == 0xa2) {
                    uint32_t olen = 0;
                    uint8_t *dec = grp_decode_a2(b + off, ssz[c], &olen);
                    if (dec) {
                        size_t cp = olen < (uint32_t)plane ? olen : (size_t)plane;
                        memcpy(chs[c], dec, cp);
                        free(dec);
                    }
                } else {
                    grp_rle(b + off, (int)ssz[c], chs[c], plane);
                }
            }
            off += (int)ssz[c];
        }
        int has_alpha = ssz[0] != 0;
        uint8_t *rgba = (uint8_t *)malloc((size_t)W * H * 4);
        for (int y = 0; y < H; y++) {
            int sy = H - 1 - y;
            for (int x = 0; x < W; x++) {
                int si = sy * W + x, di = (y * W + x) * 4;
                rgba[di + 0] = chs[1][si];
                rgba[di + 1] = chs[2][si];
                rgba[di + 2] = chs[3][si];
                rgba[di + 3] = has_alpha ? chs[0][si] : 255;
            }
        }
        for (int c = 0; c < 4; c++) free(chs[c]);
        if (has_alpha) bleed_transparent_rgb(rgba, W, H);
        out->w = W; out->h = H;
        out->place_x = w8; out->place_y = w12;
        out->place_top = ch - w14;
        out->canvas_w = cw; out->canvas_h = ch;
        out->rgba = rgba; out->has_alpha = has_alpha;
        free(b);
        return 1;
    }
    return 0;
}

/* 2018 engine srp.pac macros: _filemacro has ~2580 entries, _charafilemacro
   ~1660 entries; the 2016 tables were smaller (1200/1700).  Keep enough room
   for both builds so late entries like fm_069_0001 / fm_102_0001 resolve. */
#define CMAP_MAX 4096
#define FCMAP_MAX 4096
typedef struct { char key[52]; char lv[4][52]; int n; } CMap;
static CMap g_cmap[CMAP_MAX];
static int g_cmap_n;
static CMap g_fcmap[FCMAP_MAX];
static int g_fcmap_n;
static CMap *g_cmap_ptr = g_cmap;
static CMap *g_fcmap_ptr = g_fcmap;

static void add_cmap_line(const char *t) {
    const char *eq = strchr(t, '=');
    if (!eq || g_cmap_n >= CMAP_MAX) return;
    CMap *m = &g_cmap[g_cmap_n];
    size_t kl = (size_t)(eq - t);
    if (kl >= sizeof(m->key)) kl = sizeof(m->key) - 1;
    memcpy(m->key, t, kl);
    m->key[kl] = 0;
    const char *p = eq + 1;
    m->n = 0;
    while (*p && m->n < 4) {
        const char *sl = strchr(p, '/');
        size_t l = sl ? (size_t)(sl - p) : strlen(p);
        if (l >= sizeof(m->lv[0])) l = sizeof(m->lv[0]) - 1;
        memcpy(m->lv[m->n], p, l);
        m->lv[m->n][l] = 0;
        m->n++;
        if (!sl) break;
        p = sl + 1;
    }
    g_cmap_n++;
}

static void load_macro_entry(const char *srp_path, const char *want, CMap **tab, int *tab_n, int maxn) {
    (void)srp_path;
    uint32_t size = 0;
    const uint8_t *b = vm_script_entry(want, &size);
    if (!b || size == 0) return;
    uint32_t p = 0;
    while (p + 2 <= size) {
        int ln = (int)r16(b + p);
        p += 2;
        if (ln <= 0 || p + (uint32_t)ln > size) break;
        if (ln < 200) {
            char t[256];
            memcpy(t, b + p, (size_t)ln);
            t[ln] = 0;
            const char *eq = strchr(t, '=');
            if (eq && t[0] != '[' && *tab_n < maxn) {
                CMap *m = &(*tab)[(*tab_n)++];
                size_t kl = (size_t)(eq - t);
                if (kl >= sizeof(m->key)) kl = sizeof(m->key) - 1;
                memcpy(m->key, t, kl); m->key[kl] = 0;
                const char *pp = eq + 1;
                m->n = 0;
                while (*pp && m->n < 4) {
                    const char *sl = strchr(pp, '/');
                    size_t l = sl ? (size_t)(sl - pp) : strlen(pp);
                    if (l >= sizeof(m->lv[0])) l = sizeof(m->lv[0]) - 1;
                    memcpy(m->lv[m->n], pp, l);
                    m->lv[m->n][l] = 0;
                    m->n++;
                    if (!sl) break;
                    pp = sl + 1;
                }
            }
        }
        p += (uint32_t)ln;
    }
}
static void load_chara_macro(const char *srp_path) {
    load_macro_entry(srp_path, "_charafilemacro", &g_cmap_ptr, &g_cmap_n, CMAP_MAX);
}

/* [FILEMACRO] table: fm_* names for backgrounds / event CGs (layered) */
static void load_file_macro(const char *srp_path) {
    load_macro_entry(srp_path, "_filemacro", &g_fcmap_ptr, &g_fcmap_n, FCMAP_MAX);
}

int ui_file_layers(const char *fm_name, char out[4][64]) {
    for (int i = 0; i < g_fcmap_n; i++) {
        if (strcmp(g_fcmap[i].key, fm_name) == 0) {
            for (int j = 0; j < g_fcmap[i].n; j++)
                snprintf(out[j], 64, "%s", g_fcmap[i].lv[j]);
            return g_fcmap[i].n;
        }
    }
    return 0;
}

int ui_chara_layers(const char *fm_name, char out[4][64]) {
    for (int i = 0; i < g_cmap_n; i++) {
        if (strcmp(g_cmap[i].key, fm_name) == 0) {
            for (int j = 0; j < g_cmap[i].n; j++)
                snprintf(out[j], 64, "%s", g_cmap[i].lv[j]);
            return g_cmap[i].n;
        }
    }
    return 0;
}
