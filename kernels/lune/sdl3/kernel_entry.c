/*
 * lune kernel entry for the unified vnrun frontend.
 *
 * The original lune-emu executable is built from sdl3/*.c with main() renamed
 * to lune_main() (-Dmain=lune_main on main.c only). This wrapper exports the
 * common vn_kernel_api and turns whatever path the frontend hands over into
 * the .pac file lune expects.
 */
#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "vn_kernel.h"

/* Defined in main.c (compiled with -Dmain=lune_main). */
extern int lune_main(int argc, char **argv);

static int is_regular_file(const char *p)
{
    struct stat st;
    return p && stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

static int is_directory(const char *p)
{
    struct stat st;
    return p && stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static int join_exists(const char *dir, const char *name, char *out, size_t outsz)
{
    int n = snprintf(out, outsz, "%s/%s", dir, name);
    return n > 0 && n < (int)outsz && is_regular_file(out);
}

/* Find the RUNE script archive for a user-supplied file or directory. */
static int resolve_lune_pac(const char *path, char *out, size_t outsz)
{
    if (is_regular_file(path)) {
        snprintf(out, outsz, "%s", path);
        return 1;
    }
    if (!is_directory(path)) return 0;

    /* Preferred names inside the game dir / GameData sub dir. */
    static const char *cands[] = {
        "srp.pac", "GameData/srp.pac", "game/srp.pac",
        "Agrd.pac", "GameData/Agrd.pac",
    };
    for (size_t i = 0; i < sizeof(cands) / sizeof(cands[0]); i++) {
        if (join_exists(path, cands[i], out, outsz)) return 1;
    }

    /* Fallback: first *.pac file in the directory. */
    DIR *d = opendir(path);
    if (!d) return 0;
    struct dirent *de;
    int found = 0;
    while ((de = readdir(d)) != NULL) {
        size_t l = strlen(de->d_name);
        if (l > 4 && strcasecmp(de->d_name + l - 4, ".pac") == 0) {
            if (join_exists(path, de->d_name, out, outsz)) { found = 1; break; }
        }
    }
    closedir(d);
    return found;
}

static int lune_kernel_run(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "lune kernel: missing game path\n");
        return 2;
    }
    char pac[PATH_MAX];
    if (!resolve_lune_pac(argv[1], pac, sizeof(pac))) {
        fprintf(stderr, "lune kernel: no RUNE data file (srp.pac / *.pac) under: %s\n", argv[1]);
        return 2;
    }

    /* lune main: lune <srp.pac> [entry-script] [extra options] */
    int run_argc = 2 + (argc - 2);
    char **run_argv = (char **)calloc((size_t)run_argc + 1, sizeof(char *));
    if (!run_argv) return 1;
    run_argv[0] = (char *)"lune";
    run_argv[1] = pac;
    for (int i = 2; i < argc; i++) run_argv[i] = argv[i];

    int rc = lune_main(run_argc, run_argv);
    free(run_argv);
    return rc;
}

static const vn_kernel_api g_api = {
    VN_KERNEL_ABI_VERSION,
    "lune",
    "RUNE (lune-emu)",
    "RUNE (ルネ) .pac script engine",
    lune_kernel_run,
};

VN_KERNEL_EXPORT const vn_kernel_api *vn_kernel_get_api(void)
{
    return &g_api;
}
