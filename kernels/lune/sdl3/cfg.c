#include "cfg.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CFG_MAX_ENT 3600

typedef struct {
    char sec[40];
    char key[64];
    char val[512];
} CfgEnt;

static CfgEnt g_ent[CFG_MAX_ENT];
static int g_nent;

static void add_ent(const char *sec, const char *key, const char *val) {
    if (g_nent >= CFG_MAX_ENT) return;
    CfgEnt *e = &g_ent[g_nent++];
    snprintf(e->sec, sizeof(e->sec), "%s", sec);
    snprintf(e->key, sizeof(e->key), "%s", key);
    snprintf(e->val, sizeof(e->val), "%s", val);
}

int cfg_init(const char *srp_path) {
    if (g_nent > 0) return 1;
    FILE *f = fopen(srp_path, "rb");
    if (!f) return 0;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 16) { fclose(f); return 0; }
    unsigned char *buf = (unsigned char *)malloc((size_t)sz);
    if (!buf) { fclose(f); return 0; }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) { fclose(f); free(buf); return 0; }
    fclose(f);

    /* Find the tokenised config start: u16 len=12 followed by "[GAMESYSTEM]" */
    const unsigned char sig[16] = { 12, 0, '[', 'G', 'A', 'M', 'E', 'S', 'Y',
                                    'S', 'T', 'E', 'M', ']' };
    long p = -1;
    for (long i = 0; i + 14 <= sz; i++) {
        if (memcmp(buf + i, sig, 14) == 0) { p = i; break; }
    }
    if (p < 0) { free(buf); return 0; }

    char cur_sec[40] = "";
    while (p + 2 <= sz) {
        int ln = (int)(buf[p] | (buf[p + 1] << 8));
        if (ln <= 0 || ln > 500 || p + 2 + ln > sz) break;
        const unsigned char *t = buf + p + 2;
        p += 2 + ln;
        char line[512];
        int k = 0;
        for (int i = 0; i < ln && k < (int)sizeof(line) - 1; i++) {
            unsigned char c = t[i];
            if (c == '\r' || c == '\n') continue;
            line[k++] = (char)c;
        }
        line[k] = 0;
        if (line[0] == '[' && k > 1) {
            snprintf(cur_sec, sizeof(cur_sec), "%.*s", k - 2, line + 1);
            continue;
        }
        if (cur_sec[0] == '[') continue; /* skip token comment lines before first section */
        char *eq = strchr(line, '=');
        if (!eq) {
            /* key-only entries (e.g. the [HCG] / [HSC] master lists of CG and
               scene recollection names) are stored with an empty value */
            if (k > 0) add_ent(cur_sec, line, "");
            continue;
        }
        *eq = 0;
        add_ent(cur_sec, line, eq + 1);
    }
    free(buf);
    return g_nent > 0;
}

static const char *find_ent(const char *sec, const char *key) {
    for (int i = 0; i < g_nent; i++) {
        if (strcmp(g_ent[i].sec, sec) == 0 && strcmp(g_ent[i].key, key) == 0)
            return g_ent[i].val;
    }
    return NULL;
}

const char *cfg_get(const char *sec, const char *key) {
    return find_ent(sec, key);
}

int cfg_int(const char *sec, const char *key, int def) {
    const char *v = find_ent(sec, key);
    if (!v || !*v) return def;
    return atoi(v);
}

float cfg_float(const char *sec, const char *key, float def) {
    const char *v = find_ent(sec, key);
    if (!v || !*v) return def;
    return (float)atof(v);
}

int cfg_count(const char *sec) {
    int n = 0;
    for (int i = 0; i < g_nent; i++)
        if (strcmp(g_ent[i].sec, sec) == 0) n++;
    return n;
}

const char *cfg_key_at(const char *sec, int idx) {
    int n = 0;
    for (int i = 0; i < g_nent; i++) {
        if (strcmp(g_ent[i].sec, sec) == 0) {
            if (n == idx) return g_ent[i].key;
            n++;
        }
    }
    return NULL;
}

const char *cfg_val_at(const char *sec, int idx) {
    int n = 0;
    for (int i = 0; i < g_nent; i++) {
        if (strcmp(g_ent[i].sec, sec) == 0) {
            if (n == idx) return g_ent[i].val;
            n++;
        }
    }
    return NULL;
}

void cfg_color(const char *sec, const char *key, unsigned def,
               unsigned char *r, unsigned char *g, unsigned char *b) {
    const char *v = find_ent(sec, key);
    unsigned u = def;
    if (v && *v) u = (unsigned)strtoul(v, NULL, 16);
    *r = (unsigned char)((u >> 16) & 0xff);
    *g = (unsigned char)((u >> 8) & 0xff);
    *b = (unsigned char)(u & 0xff);
}
