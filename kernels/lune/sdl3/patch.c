#include "patch.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <dirent.h>
#include <strings.h>

static char g_pac_arg[900];
static char g_game_dir[900];   /* with trailing '/' unless cwd */
static char g_patch_dir[920];  /* <game>/patch/ */

/* Resolve a concrete path case-insensitively (some releases use upper-case
   archive names); returns 1 and fills out when the file exists. */
static int resolve_ci(const char *path, char *out, size_t osz) {
    FILE *f = fopen(path, "rb");
    if (f) { fclose(f); snprintf(out, osz, "%s", path); return 1; }
    char dir[900]; const char *base;
    const char *slash = strrchr(path, '/');
    if (slash) {
        size_t n = (size_t)(slash - path + 1);
        if (n >= sizeof(dir)) return 0;
        memcpy(dir, path, n); dir[n] = 0; base = slash + 1;
    } else {
        dir[0] = 0; base = path;
    }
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

void patch_init(const char *pac_path) {
    snprintf(g_pac_arg, sizeof(g_pac_arg), "%s", pac_path ? pac_path : "");
    g_game_dir[0] = 0;
    const char *slash = strrchr(g_pac_arg, '/');
    if (slash) {
        size_t n = (size_t)(slash - g_pac_arg + 1);
        if (n >= sizeof(g_game_dir)) n = sizeof(g_game_dir) - 1;
        memcpy(g_game_dir, g_pac_arg, n);
        g_game_dir[n] = 0;
    }
    snprintf(g_patch_dir, sizeof(g_patch_dir), "%spatch/", g_game_dir);
}

const char *patch_game_dir(void) { return g_game_dir; }

static int resolve_in(const char *dir, const char *name, char *out, size_t osz) {
    char path[1400];
    snprintf(path, sizeof(path), "%s%s", dir, name);
    return resolve_ci(path, out, osz);
}

int patch_resolve(const char *name, char *out, size_t outsz) {
    if (!name || !*name || !out || outsz == 0) return 0;
    if (name[0] == '/') return resolve_ci(name, out, outsz);
    if (resolve_in(g_patch_dir, name, out, outsz)) return 1;
    return resolve_in(g_game_dir, name, out, outsz);
}

/* Does the file contain the tokenised [GAMESYSTEM] config marker? */
static int has_config_marker(const char *path) {
    static const unsigned char sig[14] = { 12, 0, '[', 'G', 'A', 'M', 'E', 'S',
                                           'Y', 'S', 'T', 'E', 'M', ']' };
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    unsigned char buf[65536 + 16];
    size_t keep = 0;
    int found = 0;
    for (;;) {
        size_t got = fread(buf + keep, 1, 65536, f);
        size_t total = keep + got;
        if (total >= sizeof(sig)) {
            for (size_t i = 0; i + sizeof(sig) <= total; i++) {
                if (memcmp(buf + i, sig, sizeof(sig)) == 0) { found = 1; break; }
            }
        }
        if (found || got == 0) break;
        keep = sizeof(sig) - 1;
        if (total > keep) memmove(buf, buf + total - keep, keep);
    }
    fclose(f);
    return found;
}

/* Highest-priority script archive (srp_10 .. srp_2, srp.pac) that carries
   the config trailer; patch/archive wins over the game archive. */
int patch_config_source(char *out, size_t outsz) {
    if (!out || outsz == 0) return 0;
    char name[32], path[1200];
    for (int n = 10; n >= 2; n--) {
        snprintf(name, sizeof(name), "srp_%d.pac", n);
        if (patch_resolve(name, path, sizeof(path)) && has_config_marker(path)) {
            snprintf(out, outsz, "%s", path);
            return 1;
        }
    }
    if (patch_resolve("srp.pac", path, sizeof(path)) && has_config_marker(path)) {
        snprintf(out, outsz, "%s", path);
        return 1;
    }
    if (g_pac_arg[0]) {
        snprintf(out, outsz, "%s", g_pac_arg);
        return 1;
    }
    return 0;
}
