/*
 * Generic vnrun kernel wrapper for engines whose runtime is a standalone
 * executable (currently the Rust kernels yuris / siglus and C++ artemis).
 *
 * It exports the same vn_kernel_get_api() C ABI as the in-process kernels, but
 * instead of calling engine code it execv()s the real executable placed next
 * to the wrapper shared library:
 *
 *     <libdir>/lib<id>_kernel.so  ->  <libdir>/<VN_KERNEL_BIN>
 *
 * The frontend's argument convention stays identical:
 *     argv[0] = id, argv[1] = resolved game path, argv[2..] = extra options.
 * They are forwarded verbatim to the underlying executable, which is already
 * able to accept a game directory or its native archive file:
 *   yu-cli       <game-dir|data.ypf>  [...]
 *   siglus_engine <game-dir|Scene.pck> [...]
 *   artemis-linux <game-dir|root.pfs> [...]
 *
 * Build-time macros: VN_KERNEL_ID, VN_KERNEL_NAME, VN_KERNEL_DESC,
 * VN_KERNEL_BIN.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "vn_kernel.h"

#ifndef VN_KERNEL_ID
#error "VN_KERNEL_ID must be defined"
#endif
#ifndef VN_KERNEL_NAME
#error "VN_KERNEL_NAME must be defined"
#endif
#ifndef VN_KERNEL_DESC
#error "VN_KERNEL_DESC must be defined"
#endif
#ifndef VN_KERNEL_BIN
#error "VN_KERNEL_BIN must be defined"
#endif

static int join_if_exec(const char *dir, const char *name, char *out, size_t outsz)
{
    if (!dir || !*dir) return -1;
    int n = snprintf(out, outsz, "%s/%s", dir, name);
    if (n <= 0 || n >= (int)outsz) return -1;
    return access(out, X_OK) == 0 ? 0 : -1;
}

/* Locate the real executable: allow an explicit override, then prefer the
 * directory holding this shared library, then the installed kernel dir. */
static void append_limited(char *dst, size_t dstsz, const char *src)
{
    size_t used = strlen(dst);
    if (used + 1 >= dstsz) return;
    size_t room = dstsz - used - 1;
    size_t n = strlen(src);
    if (n > room) n = room;
    memcpy(dst + used, src, n);
    dst[used + n] = '\0';
}

static int resolve_binary(char *out, size_t outsz, char *tried, size_t triedsz)
{
    char candidates[4][PATH_MAX];
    int nc = 0;

    const char *env_dir = getenv("VN_KERNEL_BIN_DIR");
    if (env_dir && *env_dir) {
        snprintf(candidates[nc], sizeof(candidates[nc]), "%s", env_dir);
        nc++;
    }

    Dl_info info;
    if (dladdr((void *)&vn_kernel_get_api, &info) && info.dli_fname && info.dli_fname[0]) {
        char resolved[PATH_MAX];
        const char *src = info.dli_fname;
        if (realpath(src, resolved)) src = resolved;
        char dir[PATH_MAX];
        snprintf(dir, sizeof(dir), "%s", src);
        char *slash = strrchr(dir, '/');
        if (slash) *slash = '\0';
        else snprintf(dir, sizeof(dir), ".");
        snprintf(candidates[nc], sizeof(candidates[nc]), "%s", dir);
        nc++;
    }

    snprintf(candidates[nc], sizeof(candidates[nc]), "%s", "/usr/local/lib/vn-kernel");
    nc++;

    if (tried && triedsz) tried[0] = '\0';
    for (int i = 0; i < nc; i++) {
        if (join_if_exec(candidates[i], VN_KERNEL_BIN, out, outsz) == 0)
            return 0;
        if (tried && triedsz) {
            append_limited(tried, triedsz, "  ");
            append_limited(tried, triedsz, candidates[i]);
            append_limited(tried, triedsz, "/");
            append_limited(tried, triedsz, VN_KERNEL_BIN);
            append_limited(tried, triedsz, "\n");
        }
    }
    return -1;
}

static int kernel_run(int argc, char **argv)
{
    if (argc < 2 || !argv[1] || !argv[1][0]) {
        fprintf(stderr, "%s kernel: missing game path\n", VN_KERNEL_ID);
        return 2;
    }

    char bin[PATH_MAX];
    char tried[1024];
    if (resolve_binary(bin, sizeof(bin), tried, sizeof(tried)) != 0) {
        fprintf(stderr,
                "%s kernel: cannot find runtime executable '%s' (searched:\n%s)\n"
                "hint: run make / make install, or set VN_KERNEL_BIN_DIR.\n",
                VN_KERNEL_ID, VN_KERNEL_BIN, tried);
        return 127;
    }

    /* new argv: [basename, game path, extra args..., NULL] */
    char **run_argv = (char **)calloc((size_t)argc + 1, sizeof(char *));
    if (!run_argv) {
        fprintf(stderr, "%s kernel: out of memory\n", VN_KERNEL_ID);
        return 1;
    }
    run_argv[0] = (char *)VN_KERNEL_BIN;
    for (int i = 1; i < argc; i++) run_argv[i] = argv[i];
    run_argv[argc] = NULL;

    execv(bin, run_argv);
    fprintf(stderr, "%s kernel: failed to exec %s: %s\n", VN_KERNEL_ID, bin,
            strerror(errno));
    free(run_argv);
    return 127;
}

static const vn_kernel_api g_api = {
    VN_KERNEL_ABI_VERSION,
    VN_KERNEL_ID,
    VN_KERNEL_NAME,
    VN_KERNEL_DESC,
    kernel_run,
};

VN_KERNEL_EXPORT const vn_kernel_api *vn_kernel_get_api(void)
{
    return &g_api;
}
