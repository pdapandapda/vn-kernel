/*
 * vnrun - unified frontend for the lune / advhd / krkr / yuris / siglus /
 * artemis emulator kernels.
 *
 * It inspects the game path, decides which engine kernel understands it,
 * dlopen()s the matching kernel shared library and calls its run() entry.
 * (The yuris / siglus / artemis libraries are thin exec wrappers around their
 * standalone runtime executables but expose the same vn_kernel_api ABI.)
 */
#define _GNU_SOURCE
/* 1 = debug build (vnrun-debug): all kernels emit their diagnostics by
   default; 0 = clean build (vnrun): kernels stay silent unless the user
   explicitly overrides with VN_DEBUG=1. */
#ifndef VNRUN_DEBUG
#define VNRUN_DEBUG 0
#endif
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "vn_kernel.h"

typedef struct kernel_desc {
    const char *id;
    const char *lib;   /* file name of the shared library */
    const char *name;
    const char *description;
} kernel_desc;

static const kernel_desc g_kernels[] = {
    {"lune",  "liblune_kernel.so",  "RUNE",
     "RUNE (ルネ) .pac script engine  [lune-emu]"},
    {"advhd", "libadvhd_kernel.so", "AdvHD",
     "AdvHD (WillPlus) .arc/.ws2 script engine  [advhd-emu]"},
    {"krkr",  "libkrkr_kernel.so",  "KiriKiri",
     "KiriKiri (吉里吉里) .xp3 script engine  [krkrsdl3]"},
    {"yuris", "libyuris_kernel.so", "YU-RIS",
     "YU-RIS .ypf script engine  [yuris-kernel]"},
    {"siglus", "libsiglus_kernel.so", "Siglus",
     "SiglusEngine / RealLive / AVG32 / UK2  [siglus_rs]"},
    {"artemis", "libartemis_kernel.so", "Artemis",
     "Artemis Engine .pfs runtime  [artemis-compat]"},
};
#define KERNEL_COUNT ((int)(sizeof(g_kernels) / sizeof(g_kernels[0])))

static const char *g_prog = "vnrun";

/* Candidates found when scanning a parent directory of games. */
#define MAX_CHILDREN 64
static char g_cand_path[MAX_CHILDREN][PATH_MAX];
static const char *g_cand_id[MAX_CHILDREN];
static int g_cand_count;

/* ------------------------------------------------------------------ */
/* small path helpers                                                  */
/* ------------------------------------------------------------------ */

static int is_dir(const char *p)
{
    struct stat st;
    return p && stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

static int is_file(const char *p)
{
    struct stat st;
    return p && stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

static int jexists(const char *dir, const char *name)
{
    char buf[PATH_MAX];
    int n = snprintf(buf, sizeof(buf), "%s/%s", dir, name);
    return n > 0 && n < (int)sizeof(buf) && is_file(buf);
}

/* Does `dir` contain a regular file with the given (case-insensitive) suffix?
 * If `out` is not NULL, stores the first matching file name in it. */
static int dir_has_suffix(const char *dir, const char *suffix, char *out, size_t outsz)
{
    DIR *d = opendir(dir);
    if (!d) return 0;
    size_t sl = strlen(suffix);
    int found = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        const char *n = de->d_name;
        size_t nl = strlen(n);
        if (nl <= sl) continue;
        int eq = 1;
        for (size_t i = 0; i < sl; i++) {
            char a = n[nl - sl + i], b = suffix[i];
            if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
            if (a != b) { eq = 0; break; }
        }
        if (!eq) continue;
        char full[PATH_MAX];
        if (snprintf(full, sizeof(full), "%s/%s", dir, n) >= (int)sizeof(full)) continue;
        if (!is_file(full)) continue;
        found = 1;
        if (out) snprintf(out, outsz, "%s", n);
        break;
    }
    closedir(d);
    return found;
}

/* ------------------------------------------------------------------ */
/* engine detection                                                    */
/* ------------------------------------------------------------------ */

typedef struct detect_result {
    const char *id;          /* NULL = nothing recognised */
    int score;               /* 0 = not recognised, higher = more sure */
    char target[PATH_MAX];   /* resolved game dir or file to hand to kernel */
} detect_result;

static void score_dir(const char *dir, int scores[KERNEL_COUNT])
{
    int i;
    for (i = 0; i < KERNEL_COUNT; i++) scores[i] = 0;

    /* 0 = lune (RUNE .pac) */
    if (jexists(dir, "srp.pac")) {
        scores[0] = (jexists(dir, "Agrd.pac") || jexists(dir, "Bgrd.pac")) ? 95 : 85;
    } else if (jexists(dir, "Agrd.pac") || jexists(dir, "Bgrd.pac")) {
        scores[0] = 70;
    } else if (jexists(dir, "mus.pac") && jexists(dir, "se.pac")) {
        scores[0] = 55;
    }

    /* 1 = advhd (WillPlus .arc / .ws2) */
    if (jexists(dir, "ArcFileName.lua") || jexists(dir, "AdvHD.arc")) {
        scores[1] = 95;
    } else if (dir_has_suffix(dir, ".arc", NULL, 0)) {
        scores[1] = 80;
    } else if (dir_has_suffix(dir, ".ws2", NULL, 0)) {
        scores[1] = 60;
    }

    /* 2 = krkr (KiriKiri .xp3) */
    if (jexists(dir, "data.xp3")) {
        scores[2] = 95;
    } else if (dir_has_suffix(dir, ".xp3", NULL, 0)) {
        scores[2] = 80;
    }

    /* 3 = yuris (YU-RIS .ypf；常见于根目录 data.ypf 或 pac 子目录) */
    {
        char pac[PATH_MAX];
        pac[0] = '\0';
        if (snprintf(pac, sizeof(pac), "%s/pac", dir) >= (int)sizeof(pac))
            pac[0] = '\0';
        if (jexists(dir, "data.ypf")) {
            scores[3] = 95;
        } else if (dir_has_suffix(dir, ".ypf", NULL, 0)) {
            scores[3] = 85;
        } else if (pac[0] && is_dir(pac) && dir_has_suffix(pac, ".ypf", NULL, 0)) {
            scores[3] = 85;
        }
        if (scores[3] > 0 && jexists(dir, "yscfg.dat"))
            scores[3] += 5;
    }

    /* 4 = siglus (SiglusEngine: Scene.pck / Gameexe.dat|ini) */
    if (jexists(dir, "Scene.pck")) {
        scores[4] = jexists(dir, "Gameexe.dat") ? 98 : 95;
    } else if (jexists(dir, "Gameexe.dat") || jexists(dir, "Gameexe.ini")) {
        scores[4] = 80;
    }

    /* 5 = artemis (Artemis Engine: root.pfs 或其它 *.pfs) */
    if (jexists(dir, "root.pfs")) {
        scores[5] = 95;
    } else if (dir_has_suffix(dir, ".pfs", NULL, 0)) {
        scores[5] = 85;
    }
}

static void set_result(detect_result *r, int idx, int score, const char *target)
{
    r->id = g_kernels[idx].id;
    r->score = score;
    snprintf(r->target, sizeof(r->target), "%s", target);
}

/* Evaluate a single directory (including well-known nested data dirs). */
static detect_result detect_dir(const char *dir)
{
    static const char *subdirs[] = {"", "GameData", "game", "Game", "data"};
    detect_result best;
    memset(&best, 0, sizeof(best));

    for (size_t s = 0; s < sizeof(subdirs) / sizeof(subdirs[0]); s++) {
        char cand[PATH_MAX];
        if (subdirs[s][0] == '\0') {
            snprintf(cand, sizeof(cand), "%s", dir);
        } else {
            snprintf(cand, sizeof(cand), "%s/%s", dir, subdirs[s]);
            if (!is_dir(cand)) continue;
        }
        int scores[KERNEL_COUNT];
        score_dir(cand, scores);
        for (int i = 0; i < KERNEL_COUNT; i++) {
            if (scores[i] > best.score) set_result(&best, i, scores[i], cand);
        }
    }
    return best;
}

/* Try to recognise a file path directly by its name/extension. */
static detect_result detect_file(const char *path)
{
    detect_result r;
    memset(&r, 0, sizeof(r));
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    size_t len = strlen(base);

    if (len > 4 && strcasecmp(base + len - 4, ".xp3") == 0) {
        r.id = "krkr";
        r.score = strcasecmp(base, "data.xp3") == 0 ? 100 : 90;
        snprintf(r.target, sizeof(r.target), "%s", path);
    } else if (len > 4 && strcasecmp(base + len - 4, ".pac") == 0) {
        if (strcasecmp(base, "srp.pac") == 0) r.score = 95;
        else if (strcasecmp(base, "agrd.pac") == 0 || strcasecmp(base, "bgrd.pac") == 0) r.score = 80;
        else r.score = 65;
        r.id = "lune";
        snprintf(r.target, sizeof(r.target), "%s", path);
    } else if ((len > 4 && strcasecmp(base + len - 4, ".arc") == 0) ||
               (len > 4 && strcasecmp(base + len - 4, ".ws2") == 0) ||
               (len > 4 && strcasecmp(base + len - 4, ".pna") == 0)) {
        r.id = "advhd";
        r.score = 80;
        snprintf(r.target, sizeof(r.target), "%s", path);
    } else if (len > 4 && strcasecmp(base + len - 4, ".ypf") == 0) {
        r.id = "yuris";
        r.score = strcasecmp(base, "data.ypf") == 0 ? 100 : 90;
        snprintf(r.target, sizeof(r.target), "%s", path);
    } else if (len > 4 && strcasecmp(base + len - 4, ".pck") == 0) {
        r.id = "siglus";
        r.score = strcasecmp(base, "Scene.pck") == 0 ? 100 : 85;
        snprintf(r.target, sizeof(r.target), "%s", path);
    } else if (len > 4 && strcasecmp(base + len - 4, ".pfs") == 0) {
        r.id = "artemis";
        r.score = strcasecmp(base, "root.pfs") == 0 ? 100 : 90;
        snprintf(r.target, sizeof(r.target), "%s", path);
    }
    return r;
}

/* Scan immediate subdirectories when the given directory itself has no
 * recognisable fingerprint (e.g. a parent folder holding several games).
 * Exactly one recognisable child -> use it; several -> report them as
 * ambiguous instead of silently picking one. */
static detect_result detect_children(const char *dir)
{
    detect_result best;
    memset(&best, 0, sizeof(best));
    g_cand_count = 0;

    DIR *d = opendir(dir);
    if (!d) return best;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.') continue;
        char sub[PATH_MAX];
        if (snprintf(sub, sizeof(sub), "%s/%s", dir, de->d_name) >= (int)sizeof(sub)) continue;
        if (!is_dir(sub)) continue;
        detect_result r = detect_dir(sub);
        if (r.score == 0) continue;
        if (g_cand_count < MAX_CHILDREN) {
            snprintf(g_cand_path[g_cand_count], PATH_MAX, "%s", r.target);
            g_cand_id[g_cand_count] = r.id;
            g_cand_count++;
        }
        if (r.score > best.score) best = r;
    }
    closedir(d);

    if (g_cand_count > 1) {
        best.id = NULL;
        best.score = -1; /* ambiguous: several child dirs recognised */
        best.target[0] = '\0';
    }
    return best;
}

static detect_result detect_path(const char *path)
{
    detect_result r;
    memset(&r, 0, sizeof(r));
    if (is_file(path)) return detect_file(path);
    if (!is_dir(path)) return r; /* caller already checked existence */

    r = detect_dir(path);
    if (r.score > 0) return r;
    return detect_children(path);
}

/* ------------------------------------------------------------------ */
/* kernel library lookup / loading                                     */
/* ------------------------------------------------------------------ */

static int file_readable(const char *p)
{
    return p && access(p, R_OK) == 0 && is_file(p);
}

static int find_kernel_lib(const kernel_desc *k, const char *libdir_override,
                           char *out, size_t outsz, char *tried, size_t triedsz)
{
    char exe[PATH_MAX] = "";
    ssize_t n = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (n > 0) exe[n] = '\0';
    char exedir[PATH_MAX] = "";
    if (exe[0]) snprintf(exedir, sizeof(exedir), "%s", exe);
    char *slash = strrchr(exedir, '/');
    if (slash) *slash = '\0';

    char cand[8][PATH_MAX];
    int nc = 0;
    const char *env = getenv("VN_KERNEL_DIR");
    if (libdir_override && *libdir_override) {
        snprintf(cand[nc], PATH_MAX, "%s/%s", libdir_override, k->lib); nc++;
    }
    if (env && *env) { snprintf(cand[nc], PATH_MAX, "%s/%s", env, k->lib); nc++; }
    if (exedir[0]) {
        snprintf(cand[nc], PATH_MAX, "%s/../lib/%s", exedir, k->lib); nc++;
        snprintf(cand[nc], PATH_MAX, "%s/lib/%s", exedir, k->lib); nc++;
        snprintf(cand[nc], PATH_MAX, "%s/%s", exedir, k->lib); nc++;
    }
    snprintf(cand[nc], PATH_MAX, "%s/%s", "/usr/local/lib/vn-kernel", k->lib); nc++;

    if (tried && triedsz) tried[0] = '\0';
    for (int i = 0; i < nc; i++) {
        if (file_readable(cand[i])) {
            if (realpath(cand[i], out)) return 1;
            snprintf(out, outsz, "%.*s", (int)outsz - 1, cand[i]);
            return 1;
        }
        if (tried && triedsz) {
            size_t used = strlen(tried);
            snprintf(tried + used, triedsz - used, "  %s\n", cand[i]);
        }
    }
    return 0;
}

static const kernel_desc *find_kernel_desc(const char *id)
{
    for (int i = 0; i < KERNEL_COUNT; i++)
        if (strcmp(g_kernels[i].id, id) == 0) return &g_kernels[i];
    return NULL;
}

/* ------------------------------------------------------------------ */
/* usage / list                                                        */
/* ------------------------------------------------------------------ */

static void usage(FILE *f)
{
    fprintf(f,
        "用法: %s [选项] <游戏路径或文件> [传给内核的参数...]\n"
        "\n"
        "统一前端会识别 <路径> 属于哪种引擎，dlopen 对应内核动态库并调用它。\n"
        "\n"
        "选项（必须写在 <路径> 之前）:\n"
        "  -k, --kernel <id>    强制使用指定内核（不再自动识别）:\n"
        "                       lune | advhd | krkr | yuris | siglus | artemis\n"
        "  -p, --probe          只打印识别结果，不启动内核\n"
        "  -L, --libdir <dir>   指定内核动态库所在目录（默认: 程序同级/../lib）\n"
        "  -l, --list           列出所有内核及其动态库状态\n"
        "  -h, --help           显示本帮助\n"
        "\n"
        "内核参数示例:\n"
        "  %s \"<游戏目录>\"                          # advhd: 自动追加游戏目录\n"
        "  %s \"<游戏目录>\" --autoplay --no-audio   # 其余参数原样转发给内核\n"
        "  %s \"<目录>/data.xp3\" -render=vulkan\n"
        "  %s \"<目录>\" --mode headless --frames 60 --shot out.png   # yuris\n"
        "  %s \"<目录>\" --capture-png out.png --exit-after-capture # siglus\n"
        "  %s \"<目录>\" --snapshot out.png@60 --frames 60           # artemis\n"
        "\n"
        "环境变量: VN_KERNEL_DIR 覆盖默认动态库目录\n"
        "          VN_DEBUG=1 让普通 vnrun 也输出内核调试信息（vnrun-debug 默认开启）\n",
        g_prog, g_prog, g_prog, g_prog, g_prog, g_prog, g_prog);
}

static void print_list(const char *libdir_override)
{
    printf("%-8s %-9s %-22s %s\n", "ID", "引擎", "动态库", "说明");
    for (int i = 0; i < KERNEL_COUNT; i++) {
        const kernel_desc *k = &g_kernels[i];
        char lib[PATH_MAX], tried[2048];
        int ok = find_kernel_lib(k, libdir_override, lib, sizeof(lib), tried, sizeof(tried));
        printf("%-8s %-9s %-22s %s\n", k->id, k->name, k->lib, k->description);
        printf("       库状态: %s\n", ok ? lib : "(未找到)");
        if (!ok) printf("       已查找:\n%s", tried);
    }
}

/* ------------------------------------------------------------------ */
/* diagnostics mode                                                    */
/* ------------------------------------------------------------------ */

/* VN_DEBUG is the single switch understood by every kernel:
 *   "0" = quiet (errors/warnings only), "1" = verbose/trace.
 * vnrun-debug defaults to 1, vnrun defaults to 0.  The debug build also
 * exports the kernels' native verbose variables so no extra debug binary
 * (lune-debug etc.) is needed.  Explicit kernel variables already present
 * in the environment are preserved in debug mode. */
static int g_vn_debug;

static void setup_debug_env(void)
{
    int dbg = VNRUN_DEBUG ? 1 : 0;
    const char *env = getenv("VN_DEBUG");
    if (env && *env) dbg = atoi(env) != 0;
    g_vn_debug = dbg;
    setenv("VN_DEBUG", dbg ? "1" : "0", 1);
    if (dbg) {
        setenv("SIM_DEBUG", "1", 1);      /* lune: dbg overlay + input/vm logs */
        setenv("SIM_TRACE", "1", 1);      /* lune: gfx/vm/audio trace            */
        /* yuris / siglus: verbose engine diagnostics without dependency spam.
           Override YU_LOG=debug / RUST_LOG=debug in the environment if needed. */
        setenv("YU_LOG", "info", 0);
        setenv("YURIS_DEBUG_MODE", "1", 0);
        setenv("RUST_LOG", "info", 0);
    } else {
        unsetenv("SIM_DEBUG");
        unsetenv("SIM_TRACE");
        unsetenv("SIM_DEBUG_LOG");
        unsetenv("YU_LOG");
        unsetenv("YURIS_DEBUG_MODE");
        unsetenv("RUST_LOG");
    }
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */

int main(int argc, char **argv)
{
    const char *force_kernel = NULL;
    const char *libdir_override = NULL;
    int probe_only = 0;
    int list_only = 0;

    if (argc > 0 && argv[0] && argv[0][0]) {
        const char *b = strrchr(argv[0], '/');
        g_prog = b ? b + 1 : argv[0];
    }
    setup_debug_env();

    int i = 1;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (strcmp(a, "--") == 0) { i++; break; }
        if (a[0] != '-' || strcmp(a, "-") == 0) break; /* first positional = path */
        if (strcmp(a, "-h") == 0 || strcmp(a, "--help") == 0) { usage(stdout); return 0; }
        else if (strcmp(a, "-l") == 0 || strcmp(a, "--list") == 0) { list_only = 1; }
        else if (strcmp(a, "-p") == 0 || strcmp(a, "--probe") == 0) { probe_only = 1; }
        else if (strcmp(a, "-k") == 0 || strcmp(a, "--kernel") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "%s: %s 需要参数\n", g_prog, a); return 2; }
            force_kernel = argv[++i];
        } else if (strncmp(a, "--kernel=", 9) == 0) {
            force_kernel = a + 9;
        } else if (strcmp(a, "-L") == 0 || strcmp(a, "--libdir") == 0) {
            if (i + 1 >= argc) { fprintf(stderr, "%s: %s 需要参数\n", g_prog, a); return 2; }
            libdir_override = argv[++i];
        } else if (strncmp(a, "--libdir=", 9) == 0) {
            libdir_override = a + 9;
        } else {
            fprintf(stderr, "%s: 未知选项 '%s'\n\n", g_prog, a);
            usage(stderr);
            return 2;
        }
    }

    if (list_only) { print_list(libdir_override); return 0; }

    if (force_kernel) {
        if (!find_kernel_desc(force_kernel)) {
            fprintf(stderr, "%s: 未知内核 '%s'（可选: lune | advhd | krkr | yuris | siglus | artemis）\n", g_prog, force_kernel);
            return 2;
        }
    }

    if (i >= argc) {
        fprintf(stderr, "%s: 缺少游戏路径\n\n", g_prog);
        usage(stderr);
        return 2;
    }

    const char *raw_path = argv[i];
    int extra_argc = argc - (i + 1);
    char **extra_argv = argv + (i + 1);

    if (!is_file(raw_path) && !is_dir(raw_path)) {
        fprintf(stderr, "%s: 路径不存在: %s\n", g_prog, raw_path);
        return 2;
    }

    char abs_path[PATH_MAX];
    if (!realpath(raw_path, abs_path)) {
        fprintf(stderr, "%s: 无法解析路径 %s: %s\n", g_prog, raw_path, strerror(errno));
        return 2;
    }

    const char *chosen_id = NULL;
    char target[PATH_MAX];
    snprintf(target, sizeof(target), "%s", abs_path);
    int score = 0;

    if (force_kernel) {
        chosen_id = find_kernel_desc(force_kernel)->id;
        score = -1; /* forced */
    } else {
        detect_result r = detect_path(abs_path);
        if (!r.id) {
            if (r.score < 0) {
                fprintf(stderr, "%s: 目录下检测到多个游戏，请直接指定其中一个目录（或文件）:\n", g_prog);
                for (int c = 0; c < g_cand_count; c++)
                    fprintf(stderr, "  [%s] %s\n", g_cand_id[c], g_cand_path[c]);
            } else {
                fprintf(stderr, "%s: 无法识别该路径属于哪种模拟器内核:\n  %s\n"
                                "可用 -k lune|advhd|krkr|yuris|siglus|artemis 强制指定。\n", g_prog, abs_path);
            }
            return 3;
        }
        chosen_id = r.id;
        score = r.score;
        snprintf(target, sizeof(target), "%s", r.target);
    }

    if (probe_only) {
        printf("engine=%s score=%d target=%s\n", chosen_id, score, target);
        return 0;
    }

    const kernel_desc *kd = find_kernel_desc(chosen_id);
    char libpath[PATH_MAX], tried[2048];
    if (!find_kernel_lib(kd, libdir_override, libpath, sizeof(libpath), tried, sizeof(tried))) {
        fprintf(stderr, "%s: 找不到内核动态库 %s，已查找:\n%s"
                        "可用 --libdir 或 VN_KERNEL_DIR 指定目录。\n",
                g_prog, kd->lib, tried);
        return 4;
    }

    void *handle = dlopen(libpath, RTLD_NOW | RTLD_LOCAL);
    if (!handle) {
        fprintf(stderr, "%s: 加载 %s 失败:\n  %s\n", g_prog, libpath, dlerror());
        return 4;
    }
    dlerror();
    vn_kernel_get_api_fn get_api = (vn_kernel_get_api_fn)dlsym(handle, "vn_kernel_get_api");
    const char *dlerr = dlerror();
    if (dlerr || !get_api) {
        fprintf(stderr, "%s: %s 未导出 vn_kernel_get_api: %s\n", g_prog, libpath, dlerr ? dlerr : "?");
        dlclose(handle);
        return 4;
    }
    const vn_kernel_api *api = get_api();
    if (!api || api->abi_version != VN_KERNEL_ABI_VERSION) {
        fprintf(stderr, "%s: 内核 ABI 不匹配 (%s: 需要 %u，得到 %u)\n", g_prog, libpath,
                VN_KERNEL_ABI_VERSION, api ? api->abi_version : 0);
        dlclose(handle);
        return 4;
    }
    if (strcmp(api->id, kd->id) != 0) {
        fprintf(stderr, "%s: 动态库 id 不匹配 (%s 声称是 '%s'，期望 '%s')\n",
                g_prog, libpath, api->id, kd->id);
        dlclose(handle);
        return 4;
    }

    if (g_vn_debug) {
        fprintf(stderr, "[vnrun] debug output enabled (VN_DEBUG=1)\n"
                        "[vnrun] kernel=%s (%s)\n[vnrun] lib=%s\n[vnrun] target=%s\n",
                api->id, api->name, libpath, target);
    }

    /* argv forwarded to the kernel: [id, target, extra args...] */
    int run_argc = 2 + extra_argc;
    char **run_argv = (char **)calloc((size_t)run_argc + 1, sizeof(char *));
    if (!run_argv) { fprintf(stderr, "%s: out of memory\n", g_prog); dlclose(handle); return 1; }
    run_argv[0] = (char *)api->id;
    run_argv[1] = target;
    for (int k = 0; k < extra_argc; k++) run_argv[2 + k] = extra_argv[k];

    int rc = api->run(run_argc, run_argv);
    if (getenv("VN_TRACE")) fprintf(stderr, "[vnrun] kernel returned %d\n", rc);
    free(run_argv);
    /* 不调用 dlclose：内核退出时已自行销毁 SDL/缓存等全局状态，卸载 .so 会再跑一遍
       静态析构（lune 实测在 dlclose 中段错误）；前端紧接着返回退出码结束进程即可。 */
    return rc;
}
