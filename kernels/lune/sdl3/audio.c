#include "audio.h"
#include "patch.h"
#include "debug.h"
#include <SDL3/SDL.h>
#include <vorbis/vorbisfile.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <strings.h>

#define OUT_RATE 44100

/* ------------------------------------------------------------------ */
/* pac index (name[namelen] + u32 rel + u32 pad + u32 size)            */
/* ------------------------------------------------------------------ */
typedef struct {
    FILE *f;
    uint32_t data_off;
    int nl, count;
    char *names;
    uint32_t *rel, *size;
    int valid;
} SndPac;

static SndPac g_mus, g_se, g_sse, g_vic, g_vic2;

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int ci_ncmp(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        int ca = (unsigned char)a[i], cb = (unsigned char)b[i];
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cb >= 'A' && cb <= 'Z') cb += 32;
        if (ca != cb) return ca - cb;
        if (!ca) return 0;
    }
    return 0;
}


static int audio_resolve_ci(const char *path, char *out, size_t osz) {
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
static int pac_open(SndPac *p, const char *path) {
    memset(p, 0, sizeof(*p));
    char real[1200];
    if (!audio_resolve_ci(path, real, sizeof(real))) return 0;
    p->f = fopen(real, "rb");
    if (!p->f) return 0;
    uint8_t h[7];
    if (fread(h, 1, 7, p->f) != 7) { fclose(p->f); p->f = NULL; return 0; }
    p->count = h[0] | (h[1] << 8);
    p->nl = h[2];
    p->data_off = rd32(h + 3);
    if (p->count <= 0 || p->nl <= 0 || p->nl > 64) { fclose(p->f); p->f = NULL; return 0; }
    size_t el = (size_t)p->nl + 12;
    uint8_t *tmp = (uint8_t *)malloc(el * (size_t)p->count);
    if (!tmp) { fclose(p->f); p->f = NULL; return 0; }
    if (fread(tmp, 1, el * (size_t)p->count, p->f) != el * (size_t)p->count) {
        free(tmp); fclose(p->f); p->f = NULL; return 0;
    }
    p->names = (char *)malloc((size_t)p->count * (size_t)p->nl);
    p->rel = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)p->count);
    p->size = (uint32_t *)malloc(sizeof(uint32_t) * (size_t)p->count);
    if (!p->names || !p->rel || !p->size) {
        free(tmp); fclose(p->f); p->f = NULL; return 0;
    }
    for (int i = 0; i < p->count; i++) {
        const uint8_t *e = tmp + (size_t)i * el;
        memcpy(p->names + (size_t)i * p->nl, e, (size_t)p->nl);
        p->rel[i] = rd32(e + p->nl);
        p->size[i] = rd32(e + p->nl + 8);
    }
    free(tmp);
    p->valid = 1;
    return 1;
}

static int pac_find(SndPac *p, const char *name) {
    if (!p->valid || !name || !*name) return -1;
    size_t ql = strlen(name);
    if (ql > (size_t)p->nl) return -1;
    for (int i = 0; i < p->count; i++) {
        const char *nm = p->names + (size_t)i * p->nl;
        size_t l = 0;
        while (l < (size_t)p->nl && nm[l]) l++;
        if (l == ql && ci_ncmp(nm, name, ql) == 0) return i;
    }
    return -1;
}

static uint8_t *pac_read(SndPac *p, int idx, size_t *out_len) {
    if (!p->valid || idx < 0) return NULL;
    uint32_t sz = p->size[idx];
    if (sz == 0 || sz > 64u * 1024 * 1024) return NULL;
    uint8_t *b = (uint8_t *)malloc(sz);
    if (!b) return NULL;
    if (fseek(p->f, (long)(p->data_off + p->rel[idx]), SEEK_SET) != 0 ||
        fread(b, 1, sz, p->f) != sz) {
        free(b);
        return NULL;
    }
    *out_len = sz;
    return b;
}

static void pac_close(SndPac *p) {
    if (p->f) fclose(p->f);
    free(p->names); free(p->rel); free(p->size);
    memset(p, 0, sizeof(*p));
}

/* ------------------------------------------------------------------ */
/* Ogg Vorbis decode (memory) -> stereo s16 @ 44100                    */
/* ------------------------------------------------------------------ */
typedef struct { const uint8_t *data; size_t len, pos; } MemStream;

static size_t mem_read(void *ptr, size_t size, size_t nmemb, void *src) {
    MemStream *m = (MemStream *)src;
    size_t want = size * nmemb;
    if (size == 0 || want == 0) return 0;
    size_t avail = m->len - m->pos;
    if (want > avail) want = avail;
    memcpy(ptr, m->data + m->pos, want);
    m->pos += want;
    return want / size;
}
static int mem_seek(void *src, ogg_int64_t off, int whence) {
    MemStream *m = (MemStream *)src;
    long long base = 0;
    if (whence == SEEK_SET) base = 0;
    else if (whence == SEEK_CUR) base = (long long)m->pos;
    else if (whence == SEEK_END) base = (long long)m->len;
    else return -1;
    long long np = base + off;
    if (np < 0 || np > (long long)m->len) return -1;
    m->pos = (size_t)np;
    return 0;
}
static long mem_tell(void *src) { return (long)((MemStream *)src)->pos; }

static int16_t *decode_ogg(const uint8_t *data, size_t len, size_t *out_frames) {
    *out_frames = 0;
    if (len < 64 || memcmp(data, "OggS", 4) != 0) return NULL;
    MemStream ms = { data, len, 0 };
    ov_callbacks cb = { mem_read, mem_seek, NULL, mem_tell };
    OggVorbis_File vf;
    if (ov_open_callbacks(&ms, &vf, NULL, 0, cb) != 0) return NULL;
    vorbis_info *vi = ov_info(&vf, -1);
    int ch = vi ? vi->channels : 1;
    long rate = vi ? (long)vi->rate : OUT_RATE;
    if (ch < 1) ch = 1;
    if (rate <= 0) rate = OUT_RATE;
    size_t cap = (size_t)rate * 2; /* ~1s stereo frames */
    int16_t *pcm = (int16_t *)malloc(cap * 4);
    if (!pcm) { ov_clear(&vf); return NULL; }
    size_t frames = 0;
    int16_t tmp[8192];
    int bs_any = 0;
    long got;
    while ((got = ov_read(&vf, (char *)tmp, (int)sizeof(tmp), 0, 2, 1, &bs_any)) > 0) {
        int samples = (int)(got / 2);
        int fr = samples / ch;
        if (frames + (size_t)fr + 1 > cap) {
            size_t nc = cap * 2 + (size_t)fr + 16;
            int16_t *np = (int16_t *)realloc(pcm, nc * 4);
            if (!np) break;
            pcm = np; cap = nc;
        }
        for (int i = 0; i < fr; i++) {
            int16_t l, r;
            if (ch == 1) { l = r = tmp[i]; }
            else { l = tmp[i * ch]; r = tmp[i * ch + 1]; }
            pcm[frames * 2] = l;
            pcm[frames * 2 + 1] = r;
            frames++;
        }
    }
    ov_clear(&vf);
    if (rate != OUT_RATE && frames > 0) {
        size_t ofr = (size_t)((double)frames * (double)OUT_RATE / (double)rate);
        if (ofr < 1) ofr = 1;
        int16_t *o = (int16_t *)malloc(ofr * 4);
        if (o) {
            for (size_t i = 0; i < ofr; i++) {
                double sp = (double)i * (double)rate / (double)OUT_RATE;
                size_t i0 = (size_t)sp;
                double f = sp - (double)i0;
                if (i0 >= frames) i0 = frames - 1;
                size_t i1 = (i0 + 1 < frames) ? i0 + 1 : frames - 1;
                for (int c = 0; c < 2; c++) {
                    double v = pcm[i0 * 2 + c] * (1.0 - f) + pcm[i1 * 2 + c] * f;
                    o[i * 2 + c] = (int16_t)v;
                }
            }
            free(pcm);
            pcm = o;
            frames = ofr;
        }
    }
    *out_frames = frames;
    return pcm;
}

/* ------------------------------------------------------------------ */
/* playback state                                                      */
/* ------------------------------------------------------------------ */
static SDL_AudioStream *g_stream;
static int g_trace, g_stat;
static uint64_t g_mix_frames;
static int g_peak;
static FILE *g_dump;

/* BGM: mus.pac entry = 'D' + u32 loop_bytes + u32 data_bytes + pcm s16le */
static uint8_t *g_bgm_blob;
static size_t g_bgm_bytes;      /* pcm bytes (multiple of 4) */
static size_t g_bgm_loop_bytes;
static size_t g_bgm_pos_bytes;
static int g_bgm_on;
static char g_bgm_name[32];
static float g_bgm_gain = 1.0f;
static float g_vol_mul[4] = { 1.0f, 1.0f, 1.0f, 1.0f };
static int g_hse_on[8] = {1,1,1,1,1,1,1,1};
static int g_vp_mode[3] = {0,0,0};      /* 0 = default, 1 = custom volume */
static int g_vp_vol[3] = {80,80,80};    /* attenuation percent while voice plays */
static int g_chara_vol[8] = {70,70,70,70,70,70,70,70};
static const float VP_DEFAULT[3] = {0.50f, 0.50f, 0.50f};

/* The main loop feeds the audio stream once per frame, keeping only ~45ms
   queued.  Scene transitions and asset decoding can block that thread for
   hundreds of milliseconds, which underruns the device stream (audible
   stutter/cut-outs).  A dedicated mixer thread keeps the stream filled while
   the game thread loads/renders; all shared mixer state is protected by
   g_lock.  Decoding (Ogg/pac reads) stays on the game thread outside the
   lock so the mixer never waits on I/O. */
static SDL_Mutex *g_lock;
static SDL_Thread *g_mixer_thread;
static SDL_AtomicInt g_mixer_run;
static int g_movie_mode; /* main thread pushes movie PCM directly */

#define AUDIO_LOCK() do { if (g_lock) SDL_LockMutex(g_lock); } while (0)
#define AUDIO_UNLOCK() do { if (g_lock) SDL_UnlockMutex(g_lock); } while (0)

void audio_set_user_volume(int idx, int vol100) {
    if (idx < 0 || idx > 3) return;
    if (vol100 < 0) vol100 = 0;
    if (vol100 > 100) vol100 = 100;
    AUDIO_LOCK();
    g_vol_mul[idx] = (float)vol100 / 100.0f;
    AUDIO_UNLOCK();
}
void audio_set_hse_on(const int on[8]) {
    if (!on) return;
    AUDIO_LOCK();
    for (int i = 0; i < 8; i++) g_hse_on[i] = on[i] ? 1 : 0;
    AUDIO_UNLOCK();
}
void audio_set_vp_cfg(const int mode[3], const int vol[3]) {
    AUDIO_LOCK();
    if (mode) for (int i = 0; i < 3; i++) g_vp_mode[i] = mode[i] ? 1 : 0;
    if (vol) for (int i = 0; i < 3; i++) {
        int v = vol[i]; if (v < 0) v = 0; if (v > 100) v = 100;
        g_vp_vol[i] = v;
    }
    AUDIO_UNLOCK();
}
void audio_set_chara_vol(const int vol[8]) {
    if (!vol) return;
    AUDIO_LOCK();
    for (int i = 0; i < 8; i++) {
        int v = vol[i]; if (v < 0) v = 0; if (v > 100) v = 100;
        g_chara_vol[i] = v;
    }
    AUDIO_UNLOCK();
}
static int hse_category(const char *name) {
    if (!name || (name[0] != 'S' && name[0] != 's') ||
        (name[1] != 'E' && name[1] != 'e') ||
        (name[2] != 'H' && name[2] != 'h') || name[3] != '_') return -1;
    switch (name[4]) {
    case 'E': case 'e': return 0; /* 射精音 */
    case 'F': case 'f': return 1; /* キス・フェラ音 */
    case 'K': case 'k': return 2; /* 愛撫音 */
    case 'I': case 'i': return 3; /* 挿入音 */
    case 'P': case 'p': return 4; /* 打ち付け音 */
    case 'V': case 'v': return 5; /* 吐息・鳴き声 */
    case 'T': case 't': return 6; /* 器具音 */
    default: return 7;             /* その他 */
    }
}
static int voice_char_index(const char *name) {
    if (!name || (name[0] != 'C' && name[0] != 'c')) return -1;
    if (name[1] < '0' || name[1] > '9' || name[2] < '0' || name[2] > '9') return -1;
    int n = (name[1] - '0') * 10 + (name[2] - '0');
    if (n < 1 || n > 8) return -1;
    return n - 1;
}
static const float SE_GAIN = 0.72f, VOICE_GAIN = 0.85f, BGM_BASE = 0.60f;

#define MAX_SE 16

/* Decoded SE / voice PCM cache (bounded LRU).  Previously every SE play
   decoded the Ogg file into a fresh malloc and freed it when the channel was
   reused: repeated hover/click sounds meant constant vorbis decode + heap
   churn.  Cache decoded PCM by name; channels hold a reference so active
   sounds are never evicted. */
typedef struct PcmEnt {
    int used;
    char name[32];
    int16_t *pcm;
    size_t frames;
    size_t bytes;
    int refs;
    Uint64 last;
} PcmEnt;

#define PCM_CACHE_MAX 96
#define PCM_CACHE_BUDGET (32u * 1024u * 1024u)
static PcmEnt g_pcm[PCM_CACHE_MAX];
static Uint64 g_pcm_seq;

typedef struct {
    const int16_t *pcm;
    PcmEnt *ce;
    size_t frames, pos;
    int active;
    int cat;        /* 0 = normal SE, 1 = HSE, 2 = background voice */
    float extra;    /* per-channel gain (character voice volume etc.) */
} Chan;
static Chan g_se_ch[MAX_SE];
static Chan g_voice;

static void chan_release(Chan *c) {
    if (c->ce) {
        if (c->ce->refs > 0) c->ce->refs--;
        c->ce = NULL;
    }
    c->pcm = NULL;
}

static void chan_clear(Chan *c) {
    chan_release(c);
    c->frames = 0; c->pos = 0; c->active = 0;
}

static void chan_stop_all(Chan *arr, int n) {
    for (int i = 0; i < n; i++) chan_clear(&arr[i]);
}

static void bgm_stop_locked(void) {
    free(g_bgm_blob);
    g_bgm_blob = NULL;
    g_bgm_bytes = 0; g_bgm_loop_bytes = 0; g_bgm_pos_bytes = 0;
    g_bgm_on = 0; g_bgm_name[0] = 0;
}

static void bgm_stop(void) {
    AUDIO_LOCK();
    bgm_stop_locked();
    AUDIO_UNLOCK();
}

/* search list of pacs for entry, decode and return pcm */
static int16_t *load_named(SndPac **pacs, int np, const char *name, size_t *frames) {
    for (int i = 0; i < np; i++) {
        int idx = pac_find(pacs[i], name);
        if (idx < 0) continue;
        size_t len = 0;
        uint8_t *blob = pac_read(pacs[i], idx, &len);
        if (!blob) continue;
        int16_t *pcm = decode_ogg(blob, len, frames);
        free(blob);
        if (pcm && *frames > 0) return pcm;
        free(pcm);
    }
    return NULL;
}

static void bgm_play(const char *name) {
    AUDIO_LOCK();
    int same = g_bgm_on && ci_ncmp(g_bgm_name, name, 31) == 0;
    AUDIO_UNLOCK();
    if (same) return; /* same track keeps playing */
    int idx = pac_find(&g_mus, name);
    if (idx < 0) { if (g_trace) lune_logf("[audio] missing BGM %s\n", name); return; }
    size_t len = 0;
    uint8_t *blob = pac_read(&g_mus, idx, &len);
    if (!blob) return;
    if (len < 9 || blob[0] != 0x44) { free(blob); return; }
    uint32_t loop_b = rd32(blob + 1);
    uint32_t data_b = rd32(blob + 5);
    size_t avail = len - 9;
    if (data_b == 0 || data_b > avail) data_b = (uint32_t)avail;
    data_b &= ~3u;
    size_t loop_bytes = (loop_b > 0 && loop_b < data_b) ? (loop_b & ~3u) : 0;
    AUDIO_LOCK();
    bgm_stop_locked();
    g_bgm_blob = blob;
    g_bgm_bytes = data_b;
    g_bgm_loop_bytes = loop_bytes;
    g_bgm_pos_bytes = 0;
    g_bgm_on = 1;
    snprintf(g_bgm_name, sizeof(g_bgm_name), "%s", name);
    AUDIO_UNLOCK();
    if (g_trace) {
        lune_logf("[audio] BGM %s data=%zu bytes (%.1fs) loop=%zu\n",
                name, (size_t)data_b, (double)data_b / (OUT_RATE * 4.0), loop_bytes);
    }
}

static int pcm_in_use(PcmEnt *e) {
    if (g_voice.ce == e && g_voice.active) return 1;
    for (int i = 0; i < MAX_SE; i++)
        if (g_se_ch[i].ce == e && g_se_ch[i].active) return 1;
    return e->refs > 0;
}

static int pcm_pick_slot(int protect) {
    int freei = -1, victim = -1;
    Uint64 oldest = UINT64_MAX;
    for (int i = 0; i < PCM_CACHE_MAX; i++) {
        PcmEnt *e = &g_pcm[i];
        if (i == protect) continue;
        if (!e->used) { if (freei < 0) freei = i; continue; }
        if (pcm_in_use(e)) continue;
        if (e->last < oldest) { oldest = e->last; victim = i; }
    }
    return freei >= 0 ? freei : victim;
}

static void pcm_cache_trim(int protect) {
    size_t total = 0;
    for (int i = 0; i < PCM_CACHE_MAX; i++)
        if (g_pcm[i].used) total += g_pcm[i].bytes;
    while (total > PCM_CACHE_BUDGET) {
        int v = -1;
        Uint64 oldest = UINT64_MAX;
        for (int i = 0; i < PCM_CACHE_MAX; i++) {
            PcmEnt *e = &g_pcm[i];
            if (i == protect || !e->used || pcm_in_use(e)) continue;
            if (e->last < oldest) { oldest = e->last; v = i; }
        }
        if (v < 0) break;
        total -= g_pcm[v].bytes;
        free(g_pcm[v].pcm);
        memset(&g_pcm[v], 0, sizeof(g_pcm[v]));
    }
}

static void pcm_cache_clear(void) {
    for (int i = 0; i < PCM_CACHE_MAX; i++) {
        if (!g_pcm[i].used) continue;
        free(g_pcm[i].pcm);
        memset(&g_pcm[i], 0, sizeof(g_pcm[i]));
    }
}

/* caller must hold g_lock */
static PcmEnt *pcm_find_locked(const char *name) {
    for (int i = 0; i < PCM_CACHE_MAX; i++) {
        if (g_pcm[i].used && ci_ncmp(g_pcm[i].name, name, 31) == 0) {
            g_pcm[i].last = ++g_pcm_seq;
            return &g_pcm[i];
        }
    }
    return NULL;
}

/* caller must hold g_lock; takes ownership of pcm on success */
static PcmEnt *pcm_insert_locked(const char *name, int16_t *pcm, size_t frames) {
    int slot = pcm_pick_slot(-1);
    if (slot < 0) return NULL;
    PcmEnt *e = &g_pcm[slot];
    if (e->used) { free(e->pcm); memset(e, 0, sizeof(*e)); }
    e->used = 1;
    snprintf(e->name, sizeof(e->name), "%s", name);
    e->pcm = pcm;
    e->frames = frames;
    e->bytes = frames * 4;
    e->refs = 0;
    e->last = ++g_pcm_seq;
    pcm_cache_trim(slot);
    return e;
}

/* caller must hold g_lock */
static void chan_start_voice_locked(PcmEnt *ce, float extra) {
    ce->refs++;
    chan_clear(&g_voice);
    g_voice.ce = ce;
    g_voice.pcm = ce->pcm; g_voice.frames = ce->frames; g_voice.pos = 0;
    g_voice.active = 1; g_voice.cat = 0; g_voice.extra = extra;
}

/* caller must hold g_lock */
static void chan_start_se_locked(PcmEnt *ce, int cat, float extra) {
    ce->refs++;
    Chan *slot = NULL;
    for (int i = 0; i < MAX_SE; i++) if (!g_se_ch[i].active) { slot = &g_se_ch[i]; break; }
    if (!slot) slot = &g_se_ch[0];
    if (slot->ce) chan_clear(slot);
    else { slot->frames = 0; slot->pos = 0; slot->active = 0; }
    slot->ce = ce;
    slot->pcm = ce->pcm; slot->frames = ce->frames; slot->pos = 0;
    slot->active = 1; slot->cat = cat; slot->extra = extra;
}

static void se_play(const char *name, int is_voice, int generic) {
    SndPac *order[5]; int np = 0;
    if (is_voice) {
        order[np++] = &g_vic; order[np++] = &g_vic2;
        order[np++] = &g_se; order[np++] = &g_sse;
    } else if (generic) {
        order[np++] = &g_vic; order[np++] = &g_vic2;
        order[np++] = &g_se; order[np++] = &g_sse;
    } else {
        order[np++] = &g_se; order[np++] = &g_sse;
        order[np++] = &g_vic; order[np++] = &g_vic2;
    }
    int cat = 0;
    float extra = 1.0f;
    int ci = voice_char_index(name);
    if (is_voice || generic) {
        if (ci >= 0) {
            AUDIO_LOCK();
            extra = (float)g_chara_vol[ci] / 100.0f;
            AUDIO_UNLOCK();
        }
        if (generic) cat = 2; /* background voice (c01a_name / c01a_title / c01a_bland) */
    } else {
        int hc = hse_category(name);
        if (hc >= 0) {
            int hse_on;
            AUDIO_LOCK();
            hse_on = g_hse_on[hc];
            AUDIO_UNLOCK();
            if (!hse_on) {
                if (g_trace) lune_logf("[audio] HSE suppressed cat=%d %s\n", hc, name);
                return;
            }
            cat = 1;
        }
    }
    AUDIO_LOCK();
    PcmEnt *ce = pcm_find_locked(name);
    if (ce) {
        if (is_voice) chan_start_voice_locked(ce, extra);
        else chan_start_se_locked(ce, cat, extra);
        size_t cframes = ce->frames;
        int refs = ce->refs;
        AUDIO_UNLOCK();
        if (g_trace) {
            lune_logf("[audio] %s %s frames=%zu (%.2fs)%s\n",
                    is_voice ? "VOICE" : "SE", name, cframes,
                    (double)cframes / OUT_RATE, refs > 1 ? " [cached]" : "");
        }
        return;
    }
    AUDIO_UNLOCK();
    size_t frames = 0;
    int16_t *pcm = load_named(order, np, name, &frames);
    if (!pcm || frames == 0) {
        free(pcm);
        if (g_trace) lune_logf("[audio] missing %s %s\n", is_voice ? "VOICE" : "SE", name);
        return;
    }
    AUDIO_LOCK();
    PcmEnt *ce2 = pcm_find_locked(name);
    if (ce2) {
        free(pcm);
        ce = ce2;
    } else {
        ce = pcm_insert_locked(name, pcm, frames);
        if (!ce) { AUDIO_UNLOCK(); free(pcm); return; }
    }
    if (is_voice) chan_start_voice_locked(ce, extra);
    else chan_start_se_locked(ce, cat, extra);
    size_t cframes = ce->frames;
    int refs = ce->refs;
    AUDIO_UNLOCK();
    if (g_trace) {
        lune_logf("[audio] %s %s frames=%zu (%.2fs)%s\n",
                is_voice ? "VOICE" : "SE", name, cframes,
                (double)cframes / OUT_RATE, refs > 1 ? " [cached]" : "");
    }
}

int audio_voice_active(void) {
    AUDIO_LOCK();
    int active = g_voice.active ? 1 : 0;
    AUDIO_UNLOCK();
    return active;
}

const char *audio_bgm_name(void) {
    return g_bgm_on ? g_bgm_name : "";
}

uint64_t audio_bgm_pos_frames(void) {
    AUDIO_LOCK();
    uint64_t frames = g_bgm_on ? (uint64_t)(g_bgm_pos_bytes / 4) : 0;
    AUDIO_UNLOCK();
    return frames;
}

void audio_restore_bgm(const char *name, uint64_t pos_frames) {
    AUDIO_LOCK();
    chan_stop_all(g_se_ch, MAX_SE);
    chan_clear(&g_voice);
    int same = name && *name && g_bgm_on && ci_ncmp(g_bgm_name, name, 31) == 0;
    AUDIO_UNLOCK();
    if (!name || !*name) { bgm_stop(); return; }
    if (!same) bgm_play(name);
    AUDIO_LOCK();
    if (g_bgm_on) {
        size_t total = g_bgm_bytes / 4;
        size_t p = (size_t)pos_frames;
        if (p >= total) p = 0;
        g_bgm_pos_bytes = p * 4;
    }
    AUDIO_UNLOCK();
}

void audio_on_sound(int kind, const char *name, int arg) {
    switch (kind) {
    case SND_BGM_PLAY:
        if (name && *name) bgm_play(name);
        break;
    case SND_BGM_STOP:
        bgm_stop();
        break;
    case SND_SE_PLAY:
        if (name && *name) se_play(name, 0, 0);
        break;
    case SND_GENERIC_PLAY:
        if (name && *name) se_play(name, 0, 1);
        break;
    case SND_SE_STOP:
        AUDIO_LOCK();
        chan_stop_all(g_se_ch, MAX_SE);
        AUDIO_UNLOCK();
        break;
    case SND_VOICE_PLAY:
        if (name && *name) se_play(name, 1, 0);
        break;
    case SND_VOICE_STOP:
        AUDIO_LOCK();
        chan_clear(&g_voice);
        AUDIO_UNLOCK();
        break;
    case SND_VOLUME: {
        float v = (float)arg / 10000.0f;
        if (v < 0.0f) v = 0.0f;
        if (v > 1.0f) v = 1.0f;
        AUDIO_LOCK();
        g_bgm_gain = v;
        AUDIO_UNLOCK();
        break;
    }
    default:
        break;
    }
}

/* ------------------------------------------------------------------ */
/* mixing                                                              */
/* ------------------------------------------------------------------ */
static void mix_chan(Chan *c, int32_t *acc, int frames, float gain) {
    if (!c->active || !c->pcm) return;
    for (int i = 0; i < frames; i++) {
        if (c->pos >= c->frames) { c->active = 0; break; }
        acc[i * 2] += (int32_t)(c->pcm[c->pos * 2] * gain);
        acc[i * 2 + 1] += (int32_t)(c->pcm[c->pos * 2 + 1] * gain);
        c->pos++;
    }
    if (c->pos >= c->frames) {
        c->active = 0;
        chan_release(c);
        c->frames = 0;
        c->pos = 0;
    }
}

static void mix_frames(int16_t *out, int frames) {
    static int32_t acc[2048 * 2];
    for (int i = 0; i < frames * 2; i++) acc[i] = 0;

    if (g_bgm_on && g_bgm_blob && g_bgm_bytes >= 4) {
        const int16_t *pcm = (const int16_t *)(g_bgm_blob + 9);
        size_t total_frames = g_bgm_bytes / 4;
        size_t loop_frames = g_bgm_loop_bytes / 4;
        if (loop_frames >= total_frames) loop_frames = 0;
        size_t pos = g_bgm_pos_bytes / 4;
        for (int i = 0; i < frames; i++) {
            if (pos >= total_frames) pos = loop_frames;
            acc[i * 2] += (int32_t)(pcm[pos * 2] * g_bgm_gain * BGM_BASE * g_vol_mul[0]);
            acc[i * 2 + 1] += (int32_t)(pcm[pos * 2 + 1] * g_bgm_gain * BGM_BASE * g_vol_mul[0]);
            pos++;
        }
        g_bgm_pos_bytes = pos * 4;
    }

    mix_chan(&g_voice, acc, frames, VOICE_GAIN * g_vol_mul[1] * g_voice.extra);
    int voice_on = g_voice.active;
    for (int c = 0; c < MAX_SE; c++) {
        Chan *ch = &g_se_ch[c];
        if (!ch->active) continue;
        int cat = ch->cat;
        float g;
        if (cat == 2) g = VOICE_GAIN * g_vol_mul[1];
        else if (cat == 1) g = SE_GAIN * g_vol_mul[3];
        else g = SE_GAIN * g_vol_mul[2];
        if (voice_on && cat >= 0 && cat < 3) {
            float duck = (g_vp_mode[cat] == 1) ? (float)g_vp_vol[cat] / 100.0f : VP_DEFAULT[cat];
            g *= duck;
        }
        g *= ch->extra;
        mix_chan(ch, acc, frames, g);
    }

    for (int i = 0; i < frames * 2; i++) {
        int32_t v = (int32_t)(acc[i] * 0.85);
        if (v > 32767) v = 32767;
        if (v < -32768) v = -32768;
        out[i] = (int16_t)v;
        if (g_stat) {
            int a = v < 0 ? -v : v;
            if (a > g_peak) g_peak = a;
        }
    }
}

/* caller must hold g_lock */
static void pump_locked(void) {
    if (!g_stream || g_movie_mode) return;
    int queued = SDL_GetAudioStreamQueued(g_stream);
    /* Keep only ~45ms of PCM queued ahead of the device.  The old 0.5s
       look-ahead meant a sound triggered now (menu click, SE, voice) was
       already preceded by half a second of pre-mixed BGM, so every new SE
       only became audible long after the script had moved on. */
    const int target = OUT_RATE * 4 * 45 / 1000; /* 45ms of s16 stereo */
    int guard = 0;
    while (queued < target && guard++ < 32) {
        int16_t buf[256 * 2];
        mix_frames(buf, 256);
        SDL_PutAudioStreamData(g_stream, buf, (int)sizeof(buf));
        if (g_dump) fwrite(buf, 1, sizeof(buf), g_dump);
        g_mix_frames += 256;
        queued += (int)sizeof(buf);
    }
}

void audio_pump(void) {
    AUDIO_LOCK();
    pump_locked();
    AUDIO_UNLOCK();
}

static int SDLCALL audio_pump_thread(void *data) {
    (void)data;
    while (SDL_GetAtomicInt(&g_mixer_run)) {
        audio_pump();
        SDL_Delay(5);
    }
    return 0;
}

/* G20/012c movie audio: raw 44.1k stereo S16 frames are fed straight to the
   device stream while the blocking movie player runs (the normal game
   mixer is suspended during playback via g_movie_mode). */
void audio_movie_push(const int16_t *pcm, int frames) {
    if (!pcm || frames <= 0) return;
    AUDIO_LOCK();
    if (g_stream) SDL_PutAudioStreamData(g_stream, pcm, frames * 2 * (int)sizeof(int16_t));
    AUDIO_UNLOCK();
}
void audio_movie_clear(void) {
    AUDIO_LOCK();
    g_movie_mode = 1;
    if (g_stream) SDL_ClearAudioStream(g_stream);
    AUDIO_UNLOCK();
}
void audio_movie_end(void) {
    AUDIO_LOCK();
    g_movie_mode = 0;
    AUDIO_UNLOCK();
}

/* ------------------------------------------------------------------ */
/* init / shutdown                                                     */
/* ------------------------------------------------------------------ */
int audio_init(const char *srp_pac_path) {
    g_trace = getenv("SIM_TRACE") != NULL;
    g_stat = getenv("SIM_AUDIO_STAT") != NULL;
    { const char *dp = getenv("SIM_AUDIO_DUMP"); if (dp && *dp) g_dump = fopen(dp, "wb"); }
    (void)srp_pac_path;
    if (!g_lock) g_lock = SDL_CreateMutex();
    SDL_SetAtomicInt(&g_mixer_run, 0);
    char path[1200];
    if (patch_resolve("mus.pac", path, sizeof(path))) pac_open(&g_mus, path);
    if (patch_resolve("se.pac", path, sizeof(path))) pac_open(&g_se, path);
    if (patch_resolve("sse.pac", path, sizeof(path))) pac_open(&g_sse, path);
    if (patch_resolve("vic.pac", path, sizeof(path))) pac_open(&g_vic, path);
    if (patch_resolve("vic_2.pac", path, sizeof(path))) pac_open(&g_vic2, path);
    if (g_trace) {
        lune_logf("[audio] pacs mus=%d se=%d sse=%d vic=%d vic2=%d\n",
                g_mus.valid, g_se.valid, g_sse.valid, g_vic.valid, g_vic2.valid);
    }
    if (!SDL_WasInit(SDL_INIT_AUDIO)) SDL_InitSubSystem(SDL_INIT_AUDIO);
    SDL_AudioSpec spec;
    spec.format = SDL_AUDIO_S16;
    spec.channels = 2;
    spec.freq = OUT_RATE;
    g_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
    if (g_stream) {
        SDL_ResumeAudioStreamDevice(g_stream);
        if (g_trace) lune_logf("[audio] output %d Hz stereo s16\n", OUT_RATE);
        SDL_SetAtomicInt(&g_mixer_run, 1);
        g_mixer_thread = SDL_CreateThread(audio_pump_thread, "lune-audio", NULL);
        if (!g_mixer_thread) {
            lune_logf("[audio] mixer thread failed: %s\n", SDL_GetError());
        } else if (g_trace) {
            lune_logf("[audio] mixer thread started\n");
        }
    } else {
        lune_logf("[audio] no playback device: %s\n", SDL_GetError());
    }
    return 1;
}

void audio_shutdown(void) {
    if (g_mixer_thread) {
        SDL_SetAtomicInt(&g_mixer_run, 0);
        SDL_WaitThread(g_mixer_thread, NULL);
        g_mixer_thread = NULL;
    }
    AUDIO_LOCK();
    if (g_stat) {
        lune_logf("[audio] mixed %llu frames peak=%d\n",
                (unsigned long long)g_mix_frames, g_peak);
    }
    bgm_stop_locked();
    chan_clear(&g_voice);
    chan_stop_all(g_se_ch, MAX_SE);
    pcm_cache_clear();
    if (g_dump) { fclose(g_dump); g_dump = NULL; }
    if (g_stream) { SDL_DestroyAudioStream(g_stream); g_stream = NULL; }
    AUDIO_UNLOCK();
    pac_close(&g_mus); pac_close(&g_se); pac_close(&g_sse);
    pac_close(&g_vic); pac_close(&g_vic2);
    if (g_lock) { SDL_DestroyMutex(g_lock); g_lock = NULL; }
}
