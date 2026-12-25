// vnrun for Nintendo Switch (launcher NRO).
// Unified frontend for lune / advhd / krkr / yuris / siglus / artemis.
// UI follows environ/sdl3/switch_launcher.cpp. Engine detection is ported
// from frontend/vnrun.c. Selected kernel is chain-loaded as its own .nro
// through libnx envSetNextLoad(), passing the target path as argv[1].
#define SDL_MAIN_HANDLED
#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>
#include <switch.h>

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <string>
#include <strings.h>
#include <sys/stat.h>
#include <vector>

namespace {

struct KernelDesc {
    const char *id;
    const char *name;
    const char *name_zh;
    const char *description;
};

static const KernelDesc kKernels[] = {
    {"lune", "RUNE", "RUNE", "RUNE .pac script engine [lune-emu]"},
    {"advhd", "AdvHD", "AdvHD", "AdvHD .arc/.ws2 script engine [advhd-emu]"},
    {"krkr", "KiriKiri", "吉里吉里", "KiriKiri .xp3 script engine [krkrsdl3]"},
    {"yuris", "YU-RIS", "YU-RIS", "YU-RIS .ypf script engine [yuris-kernel]"},
    {"siglus", "Siglus", "Siglus", "SiglusEngine / RealLive / AVG32 / UK2"},
    {"artemis", "Artemis", "Artemis", "Artemis Engine .pfs runtime"},
};
static constexpr int kKernelCount = int(sizeof(kKernels) / sizeof(kKernels[0]));

static const KernelDesc *FindKernel(const std::string &id)
{
    for (int i = 0; i < kKernelCount; ++i)
        if (id == kKernels[i].id) return &kKernels[i];
    return nullptr;
}

static bool IsFile(const std::string &p)
{
    struct stat st {};
    return !p.empty() && stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

static bool IsDir(const std::string &p)
{
    struct stat st {};
    return !p.empty() && stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

static bool JExists(const std::string &dir, const char *name)
{
    return IsFile(dir + "/" + name);
}

static std::string NormalizeDir(const std::string &path)
{
    if (path.empty() || path == "sdmc:" || path == "sdmc:/") return "sdmc:/";
    std::string res = path;
    while (res.size() > 6 && res.back() == '/') res.pop_back();
    return res;
}

static std::string ParentDir(const std::string &path)
{
    std::string n = NormalizeDir(path);
    if (n == "sdmc:/") return "sdmc:/";
    size_t pos = n.find_last_of('/');
    if (pos == std::string::npos || pos <= 5) return "sdmc:/";
    return n.substr(0, pos);
}

static bool HasSuffixCI(const char *name, const char *suffix)
{
    size_t nl = strlen(name), sl = strlen(suffix);
    if (nl <= sl) return false;
    return strcasecmp(name + nl - sl, suffix) == 0;
}

static bool DirHasSuffix(const std::string &dir, const char *suffix)
{
    DIR *d = opendir(dir.c_str());
    if (!d) return false;
    bool found = false;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (!HasSuffixCI(de->d_name, suffix)) continue;
        if (IsFile(dir + "/" + de->d_name)) { found = true; break; }
    }
    closedir(d);
    return found;
}

struct DetectResult {
    const char *id = nullptr; // NULL = nothing recognised
    int score = 0;
    std::string target;
};

static void ScoreDir(const std::string &dir, int scores[kKernelCount])
{
    for (int i = 0; i < kKernelCount; ++i) scores[i] = 0;

    // 0 = lune (RUNE .pac)
    if (JExists(dir, "srp.pac"))
        scores[0] = (JExists(dir, "Agrd.pac") || JExists(dir, "Bgrd.pac")) ? 95 : 85;
    else if (JExists(dir, "Agrd.pac") || JExists(dir, "Bgrd.pac"))
        scores[0] = 70;
    else if (JExists(dir, "mus.pac") && JExists(dir, "se.pac"))
        scores[0] = 55;

    // 1 = advhd (WillPlus .arc / .ws2)
    if (JExists(dir, "ArcFileName.lua") || JExists(dir, "AdvHD.arc"))
        scores[1] = 95;
    else if (DirHasSuffix(dir, ".arc"))
        scores[1] = 80;
    else if (DirHasSuffix(dir, ".ws2"))
        scores[1] = 60;

    // 2 = krkr (KiriKiri .xp3)
    if (JExists(dir, "data.xp3")) scores[2] = 95;
    else if (DirHasSuffix(dir, ".xp3")) scores[2] = 80;

    // 3 = yuris (YU-RIS .ypf)
    if (JExists(dir, "data.ypf")) scores[3] = 95;
    else if (DirHasSuffix(dir, ".ypf")) scores[3] = 85;
    else if (IsDir(dir + "/pac") && DirHasSuffix(dir + "/pac", ".ypf")) scores[3] = 85;
    if (scores[3] > 0 && JExists(dir, "yscfg.dat")) scores[3] += 5;

    // 4 = siglus (Scene.pck / Gameexe)
    if (JExists(dir, "Scene.pck"))
        scores[4] = JExists(dir, "Gameexe.dat") ? 98 : 95;
    else if (JExists(dir, "Gameexe.dat") || JExists(dir, "Gameexe.ini"))
        scores[4] = 80;

    // 5 = artemis (root.pfs / *.pfs)
    if (JExists(dir, "root.pfs")) scores[5] = 95;
    else if (DirHasSuffix(dir, ".pfs")) scores[5] = 85;
}

static DetectResult DetectDir(const std::string &dir)
{
    static const char *subdirs[] = {"", "GameData", "game", "Game", "data"};
    DetectResult best;
    for (size_t s = 0; s < sizeof(subdirs) / sizeof(subdirs[0]); ++s) {
        std::string cand = dir;
        if (subdirs[s][0] != '\0') {
            cand = dir + "/" + subdirs[s];
            if (!IsDir(cand)) continue;
        }
        int scores[kKernelCount];
        ScoreDir(cand, scores);
        for (int i = 0; i < kKernelCount; ++i) {
            if (scores[i] > best.score) {
                best.id = kKernels[i].id;
                best.score = scores[i];
                best.target = cand;
            }
        }
    }
    return best;
}

static DetectResult DetectFile(const std::string &path)
{
    DetectResult r;
    const char *base = strrchr(path.c_str(), '/');
    base = base ? base + 1 : path.c_str();
    size_t len = strlen(base);
    if (HasSuffixCI(base, ".xp3")) {
        r.id = "krkr";
        r.score = strcasecmp(base, "data.xp3") == 0 ? 100 : 90;
        r.target = path;
    } else if (HasSuffixCI(base, ".pac")) {
        r.id = "lune";
        if (strcasecmp(base, "srp.pac") == 0) r.score = 95;
        else if (strcasecmp(base, "agrd.pac") == 0 || strcasecmp(base, "bgrd.pac") == 0) r.score = 80;
        else r.score = 65;
        r.target = path;
    } else if (HasSuffixCI(base, ".arc") || HasSuffixCI(base, ".ws2") || HasSuffixCI(base, ".pna")) {
        r.id = "advhd";
        r.score = 80;
        r.target = path;
    } else if (HasSuffixCI(base, ".ypf")) {
        r.id = "yuris";
        r.score = strcasecmp(base, "data.ypf") == 0 ? 100 : 90;
        r.target = path;
    } else if (HasSuffixCI(base, ".pck")) {
        r.id = "siglus";
        r.score = strcasecmp(base, "Scene.pck") == 0 ? 100 : 85;
        r.target = path;
    } else if (HasSuffixCI(base, ".pfs")) {
        r.id = "artemis";
        r.score = strcasecmp(base, "root.pfs") == 0 ? 100 : 90;
        r.target = path;
    }
    return r;
}

static DetectResult DetectPath(const std::string &path)
{
    if (IsFile(path)) return DetectFile(path);
    if (IsDir(path)) return DetectDir(NormalizeDir(path));
    return DetectResult{};
}

static bool IsLaunchableFile(const char *name)
{
    size_t len = strlen(name);
    static const char *exts[] = {".xp3", ".pac", ".arc", ".ws2", ".pna", ".ypf", ".pck", ".pfs"};
    for (const char *e : exts) {
        size_t sl = strlen(e);
        if (len > sl && strcasecmp(name + len - sl, e) == 0) return true;
    }
    return strcasecmp(name, "startup.tjs") == 0;
}

// ---------------------------------------------------------------------------
// kernel NRO lookup / logging / chainload / config
// ---------------------------------------------------------------------------

static std::string g_self_dir; // directory of vnrun.nro (from argv[0]), may be empty
static bool g_vnrun_debug;    // launched as vnrun-debug.nro: chainload kernel debug NRO

static bool NameHasDebugTag(const char *a0)
{
    if (!a0) return false;
    const char *b = a0;
    for (const char *p = a0; *p; ++p)
        if (*p == '/' || *p == '\\') b = p + 1;
    for (const char *p = b; *p; ++p) {
        const char *q = p, *d = "debug";
        while (*q && *d) {
            char c = *q;
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            if (c != *d) break;
            ++q; ++d;
        }
        if (!*d) return true;
    }
    return false;
}

static void LogLine(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    FILE *f = fopen("sdmc:/vnrun_switch.log", "ab");
    if (f) { vfprintf(f, fmt, ap); fputc('\n', f); fclose(f); }
    va_end(ap);
}

static std::string FindKernelNro(const KernelDesc *k)
{
    std::vector<std::string> cand;
    std::string id = k->id;
    if (g_vnrun_debug) {
        /* prefer <id>-debug.nro next to the normal kernel NRO */
        if (!g_self_dir.empty()) {
            cand.push_back(g_self_dir + "/kernels/" + id + "-debug.nro");
            cand.push_back(g_self_dir + "/" + id + "-debug.nro");
        }
        cand.push_back("sdmc:/switch/vnrun/kernels/" + id + "-debug.nro");
        cand.push_back("sdmc:/switch/vnrun/" + id + "-debug.nro");
        cand.push_back("sdmc:/switch/" + id + "-debug.nro");
    }
    if (!g_self_dir.empty()) {
        cand.push_back(g_self_dir + "/kernels/" + id + ".nro");
        cand.push_back(g_self_dir + "/" + id + ".nro");
    }
    cand.push_back("sdmc:/switch/vnrun/kernels/" + id + ".nro");
    cand.push_back("sdmc:/switch/vnrun/" + id + ".nro");
    cand.push_back("sdmc:/switch/" + id + ".nro");
    cand.push_back("sdmc:/switch/" + id + "_switch.nro");
    if (id == "krkr") {
        cand.push_back("sdmc:/switch/krkrsdl3.nro");
        cand.push_back("sdmc:/switch/krkrsdl3/krkrsdl3.nro");
    } else if (id == "siglus") {
        cand.push_back("sdmc:/switch/siglus_rs/siglus_switch.nro");
    }
    for (const auto &c : cand)
        if (IsFile(c)) return c;
    return "";
}

struct VnrunConfig {
    std::string last_target;
    // 传给 krkr 内核的后缀指令：-fps=0/1（左上角 FPS 叠加层，默认关）
    bool krkr_fps = false;
    // -render=<auto|vulkan|opengl|software>，auto 时不传参
    std::string krkr_renderer = "auto";
    // siglus 在 Switch 上的渲染方式：deko3d（默认）/ vulkan（NVK）
    std::string siglus_renderer = "deko3d";
    // yuris 在 Switch 上的合成后端：wgpu（NVK Vulkan GPU 合成，默认）/ soft（CPU）
    std::string yuris_renderer = "wgpu";
};
static VnrunConfig g_vnrun_cfg;

static std::string NormalizeSiglusRenderer(const std::string &value)
{
    if (value == "vulkan" || value == "vk") return "vulkan";
    return "deko3d";
}

static std::string NormalizeYurisRenderer(const std::string &value)
{
    if (value == "wgpu" || value == "vulkan" || value == "vk") return "wgpu";
    return "soft";
}

static VnrunConfig LoadVnrunConfig()
{
    VnrunConfig cfg;
    FILE *f = fopen("sdmc:/switch/vnrun/vnrun.ini", "rb");
    if (!f) f = fopen("sdmc:/vnrun.ini", "rb");
    if (!f) return cfg;
    char line[1024];
    while (fgets(line, sizeof(line), f)) {
        char *nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (strncmp(line, "last_target=", 12) == 0) {
            cfg.last_target = line + 12;
        } else if (strncmp(line, "krkr_fps=", 9) == 0) {
            const char *v = line + 9;
            cfg.krkr_fps = !(strcmp(v, "0") == 0 || strcasecmp(v, "off") == 0 ||
                             strcasecmp(v, "false") == 0 || strcasecmp(v, "no") == 0);
        } else if (strncmp(line, "krkr_renderer=", 14) == 0) {
            std::string v = line + 14;
            if (v == "auto" || v == "vulkan" || v == "opengl" || v == "software")
                cfg.krkr_renderer = v;
        } else if (strncmp(line, "siglus_renderer=", 16) == 0) {
            cfg.siglus_renderer = NormalizeSiglusRenderer(line + 16);
        } else if (strncmp(line, "yuris_renderer=", 15) == 0) {
            cfg.yuris_renderer = NormalizeYurisRenderer(line + 15);
        }
    }
    fclose(f);
    return cfg;
}

static void SaveVnrunConfig(const VnrunConfig &cfg)
{
    mkdir("sdmc:/switch", 0777);
    mkdir("sdmc:/switch/vnrun", 0777);
    FILE *f = fopen("sdmc:/switch/vnrun/vnrun.ini", "wb");
    if (!f) return;
    fprintf(f, "[vnrun]\nlast_target=%s\nkrkr_fps=%d\nkrkr_renderer=%s\nsiglus_renderer=%s\nyuris_renderer=%s\n",
            cfg.last_target.c_str(), cfg.krkr_fps ? 1 : 0, cfg.krkr_renderer.c_str(),
            cfg.siglus_renderer.c_str(), NormalizeYurisRenderer(cfg.yuris_renderer).c_str());
    fclose(f);
}

// Some kernels (krkr/lune) take a .xp3/.pac file as argv[1]; when the
// detected target is a directory resolve their entry archive here so each
// kernel NRO can stay a thin standalone binary.
static std::string ResolveEntryFile(const std::string &id, const std::string &target)
{
    if (!IsDir(target)) return target;
    if (id == "advhd" && IsFile(target)) return ParentDir(target);
    if (id == "krkr") {
        if (IsFile(target + "/data.xp3")) return target + "/data.xp3";
        if (IsFile(target + "/GameData/data.xp3")) return target + "/GameData/data.xp3";
        DIR *d = opendir(target.c_str());
        if (d) {
            std::vector<std::string> found;
            struct dirent *de;
            while ((de = readdir(d)) != NULL) {
                std::string full = target + "/" + de->d_name;
                if (HasSuffixCI(de->d_name, ".xp3") && IsFile(full)) found.push_back(full);
            }
            closedir(d);
            if (!found.empty()) { std::sort(found.begin(), found.end()); return found.front(); }
        }
    } else if (id == "lune") {
        static const char *names[] = {"srp.pac", "GameData/srp.pac", "game/srp.pac",
                                      "Agrd.pac", "GameData/Agrd.pac"};
        for (const char *n : names)
            if (IsFile(target + "/" + n)) return target + "/" + n;
        DIR *d = opendir(target.c_str());
        if (d) {
            struct dirent *de;
            while ((de = readdir(d)) != NULL) {
                std::string full = target + "/" + de->d_name;
                if (HasSuffixCI(de->d_name, ".pac") && IsFile(full)) { closedir(d); return full; }
            }
            closedir(d);
        }
    }
    return target;
}

static bool ChainloadKernel(const std::string &id, const std::string &target_in, std::string &err)
{
    const KernelDesc *kd = FindKernel(id);
    if (!kd) { err = "unknown kernel: " + id; return false; }
    const std::string target = ResolveEntryFile(id, target_in);
    std::string nro = FindKernelNro(kd);
    if (nro.empty()) {
        err = std::string("NRO not found for ") + kd->name +
              " (expected sdmc:/switch/vnrun/kernels/" + id + ".nro)";
        LogLine("[vnrun] missing kernel nro id=%s", id.c_str());
        return false;
    }
    if (!envHasNextLoad()) {
        err = "envSetNextLoad is not supported by the current loader";
        return false;
    }
    // krkr 支持的命令行后缀选项：FPS 叠加层开关与渲染后端。
    // 由 vnrun 设置页写入 vnrun.ini，每次启动显式传 -fps=0/1，覆盖内核自身 ini。
    std::string extra_args;
    if (id == "krkr") {
        extra_args += g_vnrun_cfg.krkr_fps ? " -fps=1" : " -fps=0";
        if (!g_vnrun_cfg.krkr_renderer.empty() && g_vnrun_cfg.krkr_renderer != "auto")
            extra_args += " -render=" + g_vnrun_cfg.krkr_renderer;
    } else if (id == "siglus") {
        extra_args += " -render=" + NormalizeSiglusRenderer(g_vnrun_cfg.siglus_renderer);
    } else if (id == "yuris") {
        if (NormalizeYurisRenderer(g_vnrun_cfg.yuris_renderer) == "wgpu")
            extra_args += " --backend=wgpu --gpu-backend=vulkan";
        else
            extra_args += " --backend=soft";
    }
    char argv[1600];
    std::snprintf(argv, sizeof(argv), "\"%s\" \"%s\"%s", nro.c_str(), target.c_str(),
                  extra_args.c_str());
    Result rc = envSetNextLoad(nro.c_str(), argv);
    LogLine("[vnrun] chainload kernel=%s nro=%s target=%s args=%s rc=0x%x", id.c_str(),
            nro.c_str(), target.c_str(), extra_args.c_str(), (unsigned)rc);
    if (R_FAILED(rc)) {
        char b[96];
        std::snprintf(b, sizeof(b), "envSetNextLoad failed: 0x%x", (unsigned)rc);
        err = b;
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------
// UI
// ---------------------------------------------------------------------------

enum class EntryType { ParentDir, Directory, LaunchFile };

struct BrowserEntry {
    EntryType type;
    std::string name;
    std::string full_path;
    std::string engine; // detected kernel id, empty if none
    std::string tag;
};

enum class LauncherPage { Browse, Settings, KernelSettings };
struct TouchTap { bool tapped = false; float x = 0.0f; float y = 0.0f; };
static TouchTap g_tap;

// krkr 内核可选渲染后端（与内置选择器一致；auto 表示不传 -render 参数）
struct RendererOption {
    const char *key;
    const char *label;
    const char *desc;
};
static const RendererOption kRendererOptions[] = {
    {"auto", "自动（推荐）", "跟随默认：Switch 上优先 vulkan，不可用时自动回退"},
    {"vulkan", "vulkan", "NVK 原生 Vulkan：最快，日常用这个"},
    {"opengl", "opengl", "EGL / GLES：兼容性更好，但明显更卡"},
    {"software", "software", "CPU 软渲染：最慢，仅作应急"},
};
static constexpr int kRendererOptionCount =
    int(sizeof(kRendererOptions) / sizeof(kRendererOptions[0]));

static int RendererOptIndexOf(const std::string &value)
{
    for (int i = 0; i < kRendererOptionCount; ++i)
        if (value == kRendererOptions[i].key) return i;
    return 0;
}

// siglus 内核可选渲染后端（Switch）
static const RendererOption kSiglusRendererOptions[] = {
    {"deko3d", "deko3d（默认）", "deko3d 原生渲染：现有默认路径，兼容性最好"},
    {"vulkan", "vulkan（NVK）", "Vulkan / NVK：通过 VK_NN_vi_surface 呈现"},
};
static constexpr int kSiglusRendererOptionCount =
    int(sizeof(kSiglusRendererOptions) / sizeof(kSiglusRendererOptions[0]));

static int SiglusRendererOptIndexOf(const std::string &value)
{
    for (int i = 0; i < kSiglusRendererOptionCount; ++i)
        if (value == kSiglusRendererOptions[i].key) return i;
    return 0;
}

// yuris 内核可选合成后端（Switch）：wgpu = NVK Vulkan GPU 合成，soft = CPU 软合成
static const RendererOption kYurisRendererOptions[] = {
    {"wgpu", "wgpu（Vulkan/NVK，推荐）", "GPU 合成：NVK Vulkan 后端（GPU 文本合成 + 每帧读回 SDL 上屏），约 25~35fps"},
    {"soft", "soft（CPU）", "CPU 软合成：约 4~5fps，仅作对照/应急"},
};
static constexpr int kYurisRendererOptionCount =
    int(sizeof(kYurisRendererOptions) / sizeof(kYurisRendererOptions[0]));

static int YurisRendererOptIndexOf(const std::string &value)
{
    for (int i = 0; i < kYurisRendererOptionCount; ++i)
        if (NormalizeYurisRenderer(value) == kYurisRendererOptions[i].key) return i;
    return 0;
}

static float g_ui_scale = 1.0f;
static constexpr float kGearCx = 1280.0f - 56.0f;
static constexpr float kGearCy = 43.0f;
static constexpr float kGearHitR = 30.0f;

static std::vector<BrowserEntry> ListDirectory(const std::string &current_dir)
{
    std::string norm = NormalizeDir(current_dir);
    std::vector<BrowserEntry> entries;
    if (norm != "sdmc:/") {
        entries.push_back({EntryType::ParentDir, ".. (parent)", ParentDir(norm), "", "B 返回"});
    }
    DIR *d = opendir(norm.c_str());
    if (!d) return entries;
    std::string base = (norm == "sdmc:/") ? "sdmc:/" : (norm + "/");
    std::vector<BrowserEntry> dirs, files;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.') continue;
        std::string full = base + de->d_name;
        if (IsDir(full)) {
            DetectResult dr = DetectDir(NormalizeDir(full));
            std::string eng = dr.id ? dr.id : "";
            std::string tag = "A 打开";
            if (dr.id) {
                const KernelDesc *kd = FindKernel(eng);
                tag = std::string("[") + (kd ? kd->name_zh : eng.c_str()) + "]  Y/点此运行";
            }
            dirs.push_back({EntryType::Directory, std::string(de->d_name) + "/", full, eng, tag});
        } else if (IsFile(full) && IsLaunchableFile(de->d_name)) {
            DetectResult dr = DetectFile(full);
            std::string eng = dr.id ? dr.id : "";
            const KernelDesc *kd = eng.empty() ? nullptr : FindKernel(eng);
            std::string tag = kd ? std::string("[") + kd->name_zh + "]  A 启动" : "A 启动";
            files.push_back({EntryType::LaunchFile, de->d_name, full, eng, tag});
        }
    }
    closedir(d);
    auto by_name = [](const BrowserEntry &a, const BrowserEntry &b) {
        return strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
    };
    std::sort(dirs.begin(), dirs.end(), by_name);
    std::sort(files.begin(), files.end(), by_name);
    entries.insert(entries.end(), dirs.begin(), dirs.end());
    entries.insert(entries.end(), files.begin(), files.end());
    return entries;
}

static void DrawText(SDL_Renderer *r, TTF_Font *font, const std::string &text,
                     float x, float y, SDL_Color color)
{
    if (!font || text.empty()) return;
    SDL_Surface *surf = TTF_RenderText_Blended(font, text.c_str(), text.size(), color);
    if (!surf) return;
    SDL_Texture *tex = SDL_CreateTextureFromSurface(r, surf);
    if (tex) {
        const float inv = (g_ui_scale > 0.0f) ? (1.0f / g_ui_scale) : 1.0f;
        SDL_FRect dst{x, y, float(surf->w) * inv, float(surf->h) * inv};
        SDL_RenderTexture(r, tex, nullptr, &dst);
        SDL_DestroyTexture(tex);
    }
    SDL_DestroySurface(surf);
}

static int RunFrontend(int argc, char **argv)
{
    if (argc > 0 && argv && argv[0] && argv[0][0]) {
        std::string a0 = argv[0];
        size_t slash = a0.find_last_of('/');
        if (slash != std::string::npos) g_self_dir = a0.substr(0, slash);
        g_vnrun_debug = NameHasDebugTag(argv[0]);
    }
    /* Forward the debug switch to the chain-loaded kernel NRO as well; a
       kernel NRO whose own filename has the -debug suffix always logs. */
    setenv("VN_DEBUG", g_vnrun_debug ? "1" : "0", 1);
    LogLine("[vnrun] start self_dir=%s argc=%d debug=%d", g_self_dir.c_str(), argc,
            g_vnrun_debug ? 1 : 0);

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        LogLine("[vnrun] SDL_Init failed: %s", SDL_GetError());
        return 1;
    }
    if (!TTF_Init()) {
        LogLine("[vnrun] TTF_Init failed: %s", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    int native_w = 1280, native_h = 720;
    if (appletGetOperationMode() != AppletOperationMode_Handheld) {
        native_w = 1920;
        native_h = 1080;
    }
    SDL_Window *win = SDL_CreateWindow("vnrun", native_w, native_h,
                                       SDL_WINDOW_FULLSCREEN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_OPENGL);
    if (!win) {
        LogLine("[vnrun] SDL_CreateWindow failed: %s", SDL_GetError());
        TTF_Quit(); SDL_Quit();
        return 1;
    }
    SDL_GL_LoadLibrary(nullptr);
    SDL_Renderer *renderer = nullptr;
    static const char *kDrivers[] = {nullptr, "opengles2", "opengl", "gpu", "software"};
    for (const char *name : kDrivers) {
        renderer = SDL_CreateRenderer(win, name);
        LogLine("[vnrun] SDL_CreateRenderer(%s) -> %s", name ? name : "auto",
                renderer ? "OK" : SDL_GetError());
        if (renderer) break;
    }
    if (!renderer) {
        SDL_DestroyWindow(win); TTF_Quit(); SDL_Quit();
        return 1;
    }
    SDL_SetRenderVSync(renderer, 1);

    float applied_scale = 0.0f;
    int applied_w = 0, applied_h = 0;
    auto apply_output_scale = [&]() {
        int ow = 0, oh = 0;
        SDL_GetRenderOutputSize(renderer, &ow, &oh);
        if (ow <= 0 || oh <= 0) return;
        if (ow == applied_w && oh == applied_h) return;
        applied_w = ow; applied_h = oh;
        applied_scale = float(ow) / 1280.0f;
        const float sy = float(oh) / 720.0f;
        SDL_SetRenderViewport(renderer, nullptr);
        SDL_SetRenderScale(renderer, applied_scale, sy);
        LogLine("[vnrun] output=%dx%d scale=%.2fx%.2f", ow, oh, applied_scale, sy);
    };
    apply_output_scale();
    g_ui_scale = (applied_scale > 0.0f) ? applied_scale : 1.0f;

    const char *font_candidates[] = {
        "romfs:/DroidSansFallback.ttf",
        "sdmc:/switch/vnrun/DroidSansFallback.ttf",
        "sdmc:/switch/krkrsdl3/DroidSansFallback.ttf",
        "sdmc:/DroidSansFallback.ttf",
    };
    TTF_Font *font_title = nullptr, *font_item = nullptr, *font_sub = nullptr;
    for (const char *fp : font_candidates) {
        if (IsFile(fp)) {
            const float s = g_ui_scale;
            font_title = TTF_OpenFont(fp, 28.0f * s);
            font_item = TTF_OpenFont(fp, 23.0f * s);
            font_sub = TTF_OpenFont(fp, 18.0f * s);
            if (font_item) break;
        }
    }
    LogLine("[vnrun] fonts title=%p item=%p sub=%p", (void *)font_title, (void *)font_item, (void *)font_sub);

    PadState pad;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);

    std::string current_dir = IsDir("sdmc:/kirikiri") ? "sdmc:/kirikiri" : "sdmc:/";
    g_vnrun_cfg = LoadVnrunConfig();
    std::string last_target = g_vnrun_cfg.last_target;
    std::string wanted_path;
    if (!last_target.empty()) {
        if (IsDir(last_target)) wanted_path = NormalizeDir(last_target);
        else wanted_path = ParentDir(last_target);
        if (IsDir(wanted_path)) current_dir = wanted_path;
    }
    std::vector<BrowserEntry> items = ListDirectory(current_dir);
    int selected = 0, scroll_offset = 0;
    const int visible_rows = 8;
    if (!wanted_path.empty()) {
        for (size_t i = 0; i < items.size(); ++i) {
            if (NormalizeDir(items[i].full_path) == wanted_path) { selected = int(i); break; }
        }
        if (selected >= visible_rows) scroll_offset = selected - visible_rows + 1;
    }

    Uint64 last_repeat = 0;
    bool prev_up = false, prev_down = false;
    Uint64 cooldown = SDL_GetTicks() + 250;
    bool running = true, chainloading = false;
    LauncherPage page = LauncherPage::Browse;
    std::string status_err;
    int settings_sel = 0;          // 设置页：当前高亮的内核条目
    int kernel_settings_sel = 0;   // 内核设置页：0=渲染后端 1=FPS 开关
    std::string kernel_settings_id;
    int renderer_idx = RendererOptIndexOf(g_vnrun_cfg.krkr_renderer);
    int siglus_renderer_idx = SiglusRendererOptIndexOf(g_vnrun_cfg.siglus_renderer);
    int yuris_renderer_idx = YurisRendererOptIndexOf(g_vnrun_cfg.yuris_renderer);

    auto change_dir = [&](const std::string &next) {
        current_dir = NormalizeDir(next);
        items = ListDirectory(current_dir);
        selected = 0; scroll_offset = 0; status_err.clear();
    };
    auto try_launch = [&](const BrowserEntry &e) {
        if (e.engine.empty()) { status_err = "无法识别该路径属于哪个引擎"; return; }
        DetectResult dr = DetectPath(e.full_path);
        if (!dr.id) { status_err = "无法识别该路径属于哪个引擎"; return; }
        std::string err;
        if (ChainloadKernel(dr.id, dr.target, err)) {
            /* Remember where the user was browsing rather than the launched
               folder itself: pressing Y on a folder should return to its
               parent listing, not enter the launched folder. */
            g_vnrun_cfg.last_target = (e.type == EntryType::Directory ? current_dir : e.full_path);
            SaveVnrunConfig(g_vnrun_cfg);
            chainloading = true;
            running = false;
        } else {
            status_err = err;
            LogLine("[vnrun] launch failed: %s", status_err.c_str());
        }
    };

    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (ev.type == SDL_EVENT_QUIT) running = false;
            else if (ev.type == SDL_EVENT_WINDOW_RESIZED ||
                     ev.type == SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED) {
                applied_w = applied_h = 0;
                apply_output_scale();
            } else if (ev.type == SDL_EVENT_FINGER_DOWN) {
                g_tap.tapped = true;
                g_tap.x = ev.tfinger.x;
                g_tap.y = ev.tfinger.y;
            }
        }
        padUpdate(&pad);
        u64 kDown = padGetButtonsDown(&pad);
        u64 kHeld = padGetButtons(&pad);
        Uint64 now = SDL_GetTicks();
        bool can_act = (now >= cooldown);
        apply_output_scale();

        SDL_SetRenderDrawColor(renderer, 20, 24, 34, 255);
        SDL_RenderClear(renderer);
        SDL_SetRenderDrawColor(renderer, 30, 36, 52, 255);
        SDL_FRect header{0, 0, 1280, 86};
        SDL_RenderFillRect(renderer, &header);

        // ---- 内核设置页：krkr 的渲染后端 + FPS 开关，改完立刻写 vnrun.ini ----
        if (page == LauncherPage::KernelSettings) {
            const KernelDesc *kd = FindKernel(kernel_settings_id);
            const bool is_krkr = (kernel_settings_id == "krkr");
            const bool is_siglus = (kernel_settings_id == "siglus");
            const bool is_yuris = (kernel_settings_id == "yuris");
            if (can_act && (kDown & HidNpadButton_Plus)) { running = false; break; }
            if (can_act && (kDown & HidNpadButton_B)) {
                cooldown = now + 180;
                page = LauncherPage::Settings;
                continue;
            }
            if (is_krkr || is_siglus || is_yuris) {
                if (is_krkr && can_act && (kDown & (HidNpadButton_AnyUp | HidNpadButton_AnyDown))) {
                    cooldown = now + 150;
                    kernel_settings_sel = (kernel_settings_sel == 0) ? 1 : 0;
                    continue;
                }
                auto cycle_renderer = [&](int delta) {
                    renderer_idx = (renderer_idx + delta + kRendererOptionCount) % kRendererOptionCount;
                    g_vnrun_cfg.krkr_renderer = kRendererOptions[renderer_idx].key;
                    SaveVnrunConfig(g_vnrun_cfg);
                    LogLine("[vnrun] krkr renderer -> %s", g_vnrun_cfg.krkr_renderer.c_str());
                };
                auto cycle_siglus_renderer = [&](int delta) {
                    siglus_renderer_idx = (siglus_renderer_idx + delta + kSiglusRendererOptionCount) %
                                          kSiglusRendererOptionCount;
                    g_vnrun_cfg.siglus_renderer = kSiglusRendererOptions[siglus_renderer_idx].key;
                    SaveVnrunConfig(g_vnrun_cfg);
                    LogLine("[vnrun] siglus renderer -> %s", g_vnrun_cfg.siglus_renderer.c_str());
                };
                auto cycle_yuris_renderer = [&](int delta) {
                    yuris_renderer_idx = (yuris_renderer_idx + delta + kYurisRendererOptionCount) %
                                         kYurisRendererOptionCount;
                    g_vnrun_cfg.yuris_renderer = kYurisRendererOptions[yuris_renderer_idx].key;
                    SaveVnrunConfig(g_vnrun_cfg);
                    LogLine("[vnrun] yuris renderer -> %s", g_vnrun_cfg.yuris_renderer.c_str());
                };
                auto toggle_fps = [&]() {
                    g_vnrun_cfg.krkr_fps = !g_vnrun_cfg.krkr_fps;
                    SaveVnrunConfig(g_vnrun_cfg);
                    LogLine("[vnrun] krkr fps -> %d", (int)g_vnrun_cfg.krkr_fps);
                };
                if (can_act) {
                    if (kDown & (HidNpadButton_Right | HidNpadButton_A)) {
                        if (is_yuris) cycle_yuris_renderer(1);
                        else if (is_siglus) cycle_siglus_renderer(1);
                        else if (kernel_settings_sel == 0) cycle_renderer(1);
                        else toggle_fps();
                        cooldown = now + 180;
                        continue;
                    }
                    if (kDown & HidNpadButton_Left) {
                        if (is_yuris) cycle_yuris_renderer(-1);
                        else if (is_siglus) cycle_siglus_renderer(-1);
                        else if (kernel_settings_sel == 0) cycle_renderer(-1);
                        else toggle_fps();
                        cooldown = now + 180;
                        continue;
                    }
                }
                if (g_tap.tapped) {
                    g_tap.tapped = false;
                    float px = g_tap.x * 1280.0f, py = g_tap.y * 720.0f;
                    if (px >= 50.0f && px <= 1230.0f) {
                        if (py >= 140.0f && py <= 218.0f) {
                            kernel_settings_sel = 0;
                            if (is_yuris) cycle_yuris_renderer(1);
                            else if (is_siglus) cycle_siglus_renderer(1);
                            else cycle_renderer(1);
                            cooldown = now + 180;
                            continue;
                        }
                        if (is_krkr && py >= 232.0f && py <= 310.0f) {
                            kernel_settings_sel = 1;
                            toggle_fps();
                            cooldown = now + 180;
                            continue;
                        }
                    }
                }
            }

            DrawText(renderer, font_title,
                     std::string("设置 / ") + (kd ? std::string(kd->name_zh) + " (" + kd->id + ")" : kernel_settings_id),
                     50.0f, 22.0f, SDL_Color{240, 244, 255, 255});
            if (is_krkr) {
                DrawText(renderer, font_sub, "修改即时保存到 sdmc:/switch/vnrun/vnrun.ini，启动时作为后缀指令传给 krkr",
                         50.0f, 56.0f, SDL_Color{150, 162, 185, 255});
                const float row_y[2] = {140.0f, 232.0f};
                const float row_h = 78.0f;
                SDL_FRect card0{50.0f, row_y[0], 1180.0f, row_h};
                SDL_SetRenderDrawColor(renderer, kernel_settings_sel == 0 ? 58 : 40,
                                       kernel_settings_sel == 0 ? 115 : 48,
                                       kernel_settings_sel == 0 ? 215 : 66, 255);
                SDL_RenderFillRect(renderer, &card0);
                DrawText(renderer, font_item, "后端渲染模式", 74.0f, row_y[0] + 24.0f,
                         SDL_Color{255, 255, 255, 255});
                DrawText(renderer, font_item, kRendererOptions[renderer_idx].label, 760.0f,
                         row_y[0] + 24.0f, SDL_Color{255, 255, 255, 255});

                SDL_FRect card1{50.0f, row_y[1], 1180.0f, row_h};
                SDL_SetRenderDrawColor(renderer, kernel_settings_sel == 1 ? 58 : 40,
                                       kernel_settings_sel == 1 ? 115 : 48,
                                       kernel_settings_sel == 1 ? 215 : 66, 255);
                SDL_RenderFillRect(renderer, &card1);
                DrawText(renderer, font_item, "左上角显示 FPS", 74.0f, row_y[1] + 24.0f,
                         SDL_Color{255, 255, 255, 255});
                DrawText(renderer, font_item, g_vnrun_cfg.krkr_fps ? "开" : "关", 760.0f,
                         row_y[1] + 24.0f,
                         g_vnrun_cfg.krkr_fps ? SDL_Color{140, 235, 170, 255}
                                               : SDL_Color{230, 160, 150, 255});
                std::string desc;
                if (kernel_settings_sel == 0)
                    desc = std::string("说明: ") + kRendererOptions[renderer_idx].desc +
                           "    （右 / A: 下一个，左: 上一个，点条目切换）";
                else
                    desc = "说明: 默认关闭；开启后启动 krkr 附加 -fps=1（游戏内 Y 键仍可临时切换）";
                DrawText(renderer, font_sub, desc, 50.0f, 342.0f, SDL_Color{185, 198, 224, 255});
                DrawText(renderer, font_sub,
                         "核内实际参数: -fps=" + std::string(g_vnrun_cfg.krkr_fps ? "1" : "0") +
                             " -render=" + g_vnrun_cfg.krkr_renderer,
                         50.0f, 384.0f, SDL_Color{150, 162, 185, 255});
            } else if (is_siglus) {
                DrawText(renderer, font_sub, "修改即时保存到 sdmc:/switch/vnrun/vnrun.ini，启动时以 -render=... 传给 siglus",
                         50.0f, 56.0f, SDL_Color{150, 162, 185, 255});
                const float row_y = 140.0f;
                const float row_h = 78.0f;
                SDL_FRect card0{50.0f, row_y, 1180.0f, row_h};
                SDL_SetRenderDrawColor(renderer, 58, 115, 215, 255);
                SDL_RenderFillRect(renderer, &card0);
                DrawText(renderer, font_item, "渲染模式", 74.0f, row_y + 24.0f,
                         SDL_Color{255, 255, 255, 255});
                DrawText(renderer, font_item, kSiglusRendererOptions[siglus_renderer_idx].label, 760.0f,
                         row_y + 24.0f, SDL_Color{255, 255, 255, 255});
                DrawText(renderer, font_sub,
                         std::string("说明: ") + kSiglusRendererOptions[siglus_renderer_idx].desc +
                             "    （左 / 右 / A: 切换，点条目切换）",
                         50.0f, 260.0f, SDL_Color{185, 198, 224, 255});
                DrawText(renderer, font_sub,
                         "核内实际参数: -render=" + NormalizeSiglusRenderer(g_vnrun_cfg.siglus_renderer),
                         50.0f, 302.0f, SDL_Color{150, 162, 185, 255});
            } else if (is_yuris) {
                DrawText(renderer, font_sub, "修改即时保存到 sdmc:/switch/vnrun/vnrun.ini，启动时作为后缀指令传给 yuris",
                         50.0f, 56.0f, SDL_Color{150, 162, 185, 255});
                const float row_y = 140.0f;
                const float row_h = 78.0f;
                SDL_FRect card0{50.0f, row_y, 1180.0f, row_h};
                SDL_SetRenderDrawColor(renderer, 58, 115, 215, 255);
                SDL_RenderFillRect(renderer, &card0);
                DrawText(renderer, font_item, "合成后端", 74.0f, row_y + 24.0f,
                         SDL_Color{255, 255, 255, 255});
                DrawText(renderer, font_item, kYurisRendererOptions[yuris_renderer_idx].label, 760.0f,
                         row_y + 24.0f, SDL_Color{255, 255, 255, 255});
                DrawText(renderer, font_sub,
                         std::string("说明: ") + kYurisRendererOptions[yuris_renderer_idx].desc +
                             "    （左 / 右 / A: 切换，点条目切换）",
                         50.0f, 260.0f, SDL_Color{185, 198, 224, 255});
                DrawText(renderer, font_sub,
                         "核内实际参数: " +
                             (NormalizeYurisRenderer(g_vnrun_cfg.yuris_renderer) == "wgpu"
                                  ? std::string("--backend=wgpu --gpu-backend=vulkan")
                                  : std::string("--backend=soft")),
                         50.0f, 302.0f, SDL_Color{150, 162, 185, 255});
            } else {
                DrawText(renderer, font_sub, "该内核目前没有可调节的设置项。", 74.0f, 150.0f,
                         SDL_Color{185, 198, 224, 255});
                std::string nro = kd ? FindKernelNro(kd) : "";
                DrawText(renderer, font_sub, nro.empty() ? "未找到内核 NRO" : ("内核 NRO: " + nro),
                         74.0f, 196.0f,
                         nro.empty() ? SDL_Color{255, 170, 150, 255} : SDL_Color{150, 235, 180, 255});
            }
            SDL_SetRenderDrawColor(renderer, 26, 31, 44, 255);
            SDL_FRect kfooter{0, 650, 1280, 70};
            SDL_RenderFillRect(renderer, &kfooter);
            DrawText(renderer, font_sub,
                     (is_krkr || is_siglus || is_yuris)
                         ? "上 / 下: 选择  左 / 右 / A: 切换（点条目也可）  B: 返回设置   +: 退出"
                         : "B: 返回设置    +: 退出",
                     50.0f, 668.0f, SDL_Color{185, 198, 224, 255});
            SDL_RenderPresent(renderer);
            SDL_Delay(16);
            continue;
        }

        // ---- 设置页：内核状态列表，进入条目后配置该内核（krkr: FPS 开关 / 渲染后端）----
        if (page == LauncherPage::Settings) {
            if (can_act && (kDown & HidNpadButton_Plus)) { running = false; break; }
            if (can_act && (kDown & HidNpadButton_B)) {
                cooldown = now + 180;
                page = LauncherPage::Browse;
                continue;
            }
            if (can_act && (kDown & HidNpadButton_AnyUp)) {
                cooldown = now + 150;
                settings_sel = (settings_sel + kKernelCount - 1) % kKernelCount;
                continue;
            }
            if (can_act && (kDown & HidNpadButton_AnyDown)) {
                cooldown = now + 150;
                settings_sel = (settings_sel + 1) % kKernelCount;
                continue;
            }
            bool open_sel = can_act && ((kDown & HidNpadButton_A) || (kDown & HidNpadButton_Y));
            if (g_tap.tapped) {
                g_tap.tapped = false;
                float px = g_tap.x * 1280.0f, py = g_tap.y * 720.0f;
                if (px >= 50.0f && px <= 1230.0f && py >= 110.0f) {
                    int row = int((py - 110.0f) / 78.0f);
                    if (row >= 0 && row < kKernelCount) {
                        settings_sel = row;
                        open_sel = true;
                    }
                }
                cooldown = now + 180;
            }
            if (open_sel) {
                cooldown = now + 180;
                kernel_settings_id = kKernels[settings_sel].id;
                kernel_settings_sel = 0;
                if (kernel_settings_id == "krkr")
                    renderer_idx = RendererOptIndexOf(g_vnrun_cfg.krkr_renderer);
                if (kernel_settings_id == "siglus")
                    siglus_renderer_idx = SiglusRendererOptIndexOf(g_vnrun_cfg.siglus_renderer);
                if (kernel_settings_id == "yuris")
                    yuris_renderer_idx = YurisRendererOptIndexOf(g_vnrun_cfg.yuris_renderer);
                page = LauncherPage::KernelSettings;
                continue;
            }
            DrawText(renderer, font_title, "设置 / 内核状态", 50.0f, 22.0f, SDL_Color{240, 244, 255, 255});
            DrawText(renderer, font_sub, "选择内核条目进入设置（krkr: FPS 开关 / 后端渲染模式；siglus: 渲染模式；yuris: 合成后端）",
                     50.0f, 56.0f, SDL_Color{150, 162, 185, 255});
            const float row_y0 = 110.0f, row_h = 78.0f;
            for (int i = 0; i < kKernelCount; ++i) {
                const KernelDesc *k = &kKernels[i];
                float y = row_y0 + i * row_h;
                bool sel = (i == settings_sel);
                SDL_FRect card{50.0f, y, 1180.0f, row_h - 8.0f};
                std::string nro = FindKernelNro(k);
                bool ok = !nro.empty();
                SDL_SetRenderDrawColor(renderer,
                                       sel ? 58 : (ok ? 36 : 56),
                                       sel ? 115 : (ok ? 82 : 38),
                                       sel ? 215 : (ok ? 104 : 50), 255);
                SDL_RenderFillRect(renderer, &card);
                DrawText(renderer, font_item, std::string(k->name_zh) + " (" + k->id + ")", 74.0f, y + 8.0f,
                         SDL_Color{255, 255, 255, 255});
                DrawText(renderer, font_sub, ok ? nro : "未找到 NRO", 74.0f, y + 38.0f,
                         ok ? SDL_Color{150, 235, 180, 255} : SDL_Color{255, 170, 150, 255});
                if (std::string(k->id) == "krkr") {
                    DrawText(renderer, font_sub,
                             "渲染: " + std::string(kRendererOptions[renderer_idx].label) +
                                 "   FPS: " + (g_vnrun_cfg.krkr_fps ? "开" : "关"),
                             760.0f, y + 20.0f, SDL_Color{200, 220, 255, 255});
                } else if (std::string(k->id) == "siglus") {
                    DrawText(renderer, font_sub,
                             "渲染: " + std::string(kSiglusRendererOptions[siglus_renderer_idx].label),
                             760.0f, y + 20.0f, SDL_Color{200, 220, 255, 255});
                } else if (std::string(k->id) == "yuris") {
                    DrawText(renderer, font_sub,
                             "合成: " + std::string(kYurisRendererOptions[yuris_renderer_idx].label),
                             760.0f, y + 20.0f, SDL_Color{200, 220, 255, 255});
                }
            }
            SDL_SetRenderDrawColor(renderer, 26, 31, 44, 255);
            SDL_FRect footer{0, 650, 1280, 70};
            SDL_RenderFillRect(renderer, &footer);
            DrawText(renderer, font_sub,
                     "上 / 下: 选择条目   A / 点击: 进入设置   B: 返回列表   +: 退出",
                     50.0f, 668.0f, SDL_Color{185, 198, 224, 255});
            SDL_RenderPresent(renderer);
            SDL_Delay(16);
            continue;
        }

        // gear button (touch)
        if (g_tap.tapped) {
            float px = g_tap.x * 1280.0f, py = g_tap.y * 720.0f;
            float gx = px - kGearCx, gy = py - kGearCy;
            if (gx * gx + gy * gy <= kGearHitR * kGearHitR) {
                g_tap.tapped = false;
                cooldown = now + 180;
                page = LauncherPage::Settings;
                continue;
            }
        }
        if (can_act && (kDown & HidNpadButton_Plus)) { running = false; break; }
        if (can_act && (kDown & HidNpadButton_B)) {
            cooldown = now + 180;
            if (current_dir != "sdmc:/") { change_dir(ParentDir(current_dir)); continue; }
            running = false; break;
        }
        if (can_act && (kDown & HidNpadButton_X)) {
            cooldown = now + 180;
            change_dir(current_dir);
            continue;
        }
        if (can_act && (kDown & HidNpadButton_Minus)) {
            cooldown = now + 180;
            page = LauncherPage::Settings;
            continue;
        }

        if (!items.empty()) {
            int total = int(items.size());
            HidAnalogStickState st = padGetStickPos(&pad, 0);
            float sy = float(st.y) / 32767.0f;
            if (sy < -1.0f) sy = -1.0f;
            if (sy > 1.0f) sy = 1.0f;
            bool stick_up = sy > 0.5f, stick_down = sy < -0.5f;
            bool move_up = (kDown & HidNpadButton_AnyUp) != 0 || (stick_up && !prev_up);
            bool move_down = (kDown & HidNpadButton_AnyDown) != 0 || (stick_down && !prev_down);
            prev_up = stick_up; prev_down = stick_down;
            if (move_up || move_down) last_repeat = now + 320;
            else if (now >= last_repeat) {
                if ((kHeld & HidNpadButton_AnyUp) || stick_up) { move_up = true; last_repeat = now + 150; }
                else if ((kHeld & HidNpadButton_AnyDown) || stick_down) { move_down = true; last_repeat = now + 150; }
            }
            if (move_up) selected = (selected - 1 + total) % total;
            else if (move_down) selected = (selected + 1) % total;
            else if (kDown & HidNpadButton_L) selected = std::max(0, selected - visible_rows);
            else if (kDown & HidNpadButton_R) selected = std::min(total - 1, selected + visible_rows);
            if (selected < scroll_offset) scroll_offset = selected;
            if (selected >= scroll_offset + visible_rows) scroll_offset = selected - visible_rows + 1;

            BrowserEntry &cur = items[selected];
            if (g_tap.tapped) {
                g_tap.tapped = false;
                float px = g_tap.x * 1280.0f, py = g_tap.y * 720.0f;
                const float list_x = 50.0f, list_w = 1180.0f, list_y0 = 104.0f, row_h = 64.0f;
                if (px >= list_x && px <= list_x + list_w && py >= list_y0) {
                    int row = int((py - list_y0) / row_h);
                    int idx = scroll_offset + row;
                    if (row >= 0 && row < visible_rows && idx < total) {
                        selected = idx;
                        BrowserEntry &t = items[idx];
                        if (t.type == EntryType::ParentDir) { change_dir(t.full_path); continue; }
                        if (t.type == EntryType::Directory) {
                            if (px >= list_x + list_w - 250.0f && !t.engine.empty()) { try_launch(t); continue; }
                            change_dir(t.full_path); continue;
                        }
                        try_launch(t); continue;
                    }
                }
            }
            if (can_act && (kDown & HidNpadButton_A)) {
                cooldown = now + 180;
                if (cur.type == EntryType::Directory || cur.type == EntryType::ParentDir) {
                    change_dir(cur.full_path); continue;
                }
                try_launch(cur); continue;
            }
            if (can_act && (kDown & HidNpadButton_Y)) {
                cooldown = now + 180;
                if (cur.type == EntryType::Directory && !cur.engine.empty()) { try_launch(cur); continue; }
                if (current_dir != "sdmc:/") {
                    BrowserEntry dir_entry{EntryType::Directory, current_dir + "/", current_dir, "", ""};
                    DetectResult dr = DetectDir(current_dir);
                    if (dr.id) { dir_entry.engine = dr.id; try_launch(dir_entry); continue; }
                }
            }
        }

        DrawText(renderer, font_title, "vnrun  " + current_dir, 50.0f, 24.0f,
                 SDL_Color{240, 244, 255, 255});
        SDL_FRect gear{1280.0f - 100.0f, 14.0f, 72.0f, 56.0f};
        SDL_SetRenderDrawColor(renderer, 58, 115, 215, 255);
        SDL_RenderFillRect(renderer, &gear);
        DrawText(renderer, font_sub, "设置", gear.x + 16.0f, gear.y + 14.0f,
                 SDL_Color{255, 255, 255, 255});

        if (items.empty()) {
            DrawText(renderer, font_item, "（当前目录为空，按 B 返回）", 80.0f, 220.0f,
                     SDL_Color{255, 190, 120, 255});
        } else {
            int total = int(items.size());
            int end = std::min(total, scroll_offset + visible_rows);
            for (int i = scroll_offset; i < end; ++i) {
                int row = i - scroll_offset;
                float y = 104.0f + row * 64.0f;
                bool sel = (i == selected);
                const BrowserEntry &item = items[i];
                SDL_FRect card{50.0f, y, 1180.0f, 56.0f};
                SDL_SetRenderDrawColor(renderer, sel ? 58 : 34, sel ? 115 : 40, sel ? 215 : 56, 255);
                SDL_RenderFillRect(renderer, &card);
                if (item.type == EntryType::Directory && !item.engine.empty()) {
                    SDL_FRect run_btn{50.0f + 1180.0f - 250.0f, y + 6.0f, 240.0f, 44.0f};
                    SDL_SetRenderDrawColor(renderer, sel ? 38 : 44, sel ? 160 : 120, 96, 255);
                    SDL_RenderFillRect(renderer, &run_btn);
                    DrawText(renderer, font_sub, "Y / 点此运行", run_btn.x + 62.0f, y + 15.0f,
                             SDL_Color{255, 255, 255, 255});
                }
                SDL_Color name_col{230, 235, 245, 255};
                if (item.type == EntryType::Directory)
                    name_col = sel ? SDL_Color{255, 255, 255, 255} : SDL_Color{150, 210, 255, 255};
                else if (item.type == EntryType::LaunchFile)
                    name_col = sel ? SDL_Color{255, 255, 255, 255} : SDL_Color{170, 245, 190, 255};
                DrawText(renderer, font_item, item.name, 74.0f, y + 12.0f, name_col);
                if (!(item.type == EntryType::Directory && !item.engine.empty()))
                    DrawText(renderer, font_sub, item.tag, 900.0f, y + 16.0f,
                             sel ? SDL_Color{235, 242, 255, 255} : SDL_Color{150, 162, 185, 255});
            }
        }
        if (!status_err.empty()) {
            DrawText(renderer, font_sub, status_err, 50.0f, 616.0f, SDL_Color{255, 160, 140, 255});
        }
        SDL_SetRenderDrawColor(renderer, 26, 31, 44, 255);
        SDL_FRect footer{0, 650, 1280, 70};
        SDL_RenderFillRect(renderer, &footer);
        DrawText(renderer, font_sub,
                 "A: 打开目录/启动文件   Y: 直接运行高亮目录   B: 返回上级(根目录退出)   X: 刷新",
                 50.0f, 664.0f, SDL_Color{185, 198, 224, 255});
        DrawText(renderer, font_sub,
                 "摇杆 / D-pad: 选择   L/R: 翻页   -: 设置(或点右上角)   +: 退出",
                 50.0f, 692.0f, SDL_Color{140, 155, 182, 255});
        SDL_RenderPresent(renderer);
        SDL_Delay(16);
    }

    if (font_title) TTF_CloseFont(font_title);
    if (font_item) TTF_CloseFont(font_item);
    if (font_sub) TTF_CloseFont(font_sub);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(win);
    TTF_Quit();
    SDL_Quit();
    LogLine("[vnrun] exit chainloading=%d", (int)chainloading);
    return 0;
}

} // namespace

int main(int argc, char **argv)
{
    // Mount the NRO's RomFS (contains DroidSansFallback.ttf) before any font
    // lookup; otherwise every font candidate on romfs:/ fails and no text draws.
    Result romfs_rc = romfsMountSelf("romfs");
    LogLine("[vnrun] romfsMountSelf: 0x%08x", romfs_rc);
    int rc = RunFrontend(argc, argv);
    if (R_SUCCEEDED(romfs_rc)) romfsExit();
    return rc;
}
