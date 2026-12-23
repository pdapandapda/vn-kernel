// linux_main.cpp — native Linux desktop host for the compat engine.
//
// Mirrors the macOS host (src/host/mac_main.mm): opens a GLFW window with an
// EGL/GLES2 context, boots the pack chain exactly like the Android host
// (packs -> system.ini -> Lua -> system/first.iet -> native .asb runner) and
// drives the per-frame loop at 60 Hz. Mouse/keyboard events feed the same
// normalized input model as the Android JNI host, so the button/lyevent flow
// behaves identically. Audio uses the ALSA backend (or the silent stub when
// libasound was unavailable at build time).
//
//   artemis-linux <game-dir|pack.pfs> [--os windows|android]
//     [--save-dir path] [--frames N | --exit-at-frame N]
//     [--tap x,y@frame]... [--snapshot out.png@frame]...
//
// The compositor is compiled with ARTC_HAS_GLES for this target; the GLSL ES
// shaders are passed through verbatim to Mesa's native GLES2 context.
#include "config/ini.h"
#include "core/engine_context.h"
#include "log/logger.h"
#include "pack/pack_manager.h"
#include "render/compositor.h"
#include "render/gles2_headers.h"
#include "script/asb_parser.h"
#include "script/dialog_request.h"
#include "script/iet_interpreter.h"
#include "script/lua_engine.h"
#include "util/snapshot_image.h"
#include <cstdio>
#include <cstring>
#include <sys/stat.h>

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#ifdef __SWITCH__
#include <switch.h>
// libnx 入口钩子：nxlink -s 日志重定向 + NRO romfs 挂载。
static int g_vn_romfs_ok = 0;
extern "C" void userAppInit(void)
{
    socketInitializeDefault();
    nxlinkStdio();
    hidInitializeTouchScreen();
    g_vn_romfs_ok = R_SUCCEEDED(romfsInit()) ? 1 : 0;
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
}
extern "C" void userAppExit(void)
{
    socketExit();
    if (g_vn_romfs_ok) { romfsExit(); g_vn_romfs_ok = 0; }
}
extern "C" void __appExit(void)
{
    if (g_vn_romfs_ok) { romfsExit(); g_vn_romfs_ok = 0; }
    fsdevUnmountAll();
    fsExit();
    timeExit();
    hidExit();
    appletExit();
    smExit();
    socketExit();
}

/* Return to the vnrun frontend after the game exits: hbmenu's loader chain-
   loads whatever envSetNextLoad() names once the current NRO ends. */
static int vn_file_is_regular(const char *p) {
    struct stat st;
    return p && p[0] && stat(p, &st) == 0 && S_ISREG(st.st_mode);
}
static void vn_switch_return_to_frontend(const char *self_path) {
    if (!envHasNextLoad()) return;
    char dir[640];
    dir[0] = 0;
    if (self_path && self_path[0]) {
        const char *slash = strrchr(self_path, '/');
        if (slash) {
            size_t n = (size_t)(slash - self_path);
            if (n >= sizeof(dir)) n = sizeof(dir) - 1;
            memcpy(dir, self_path, n);
            dir[n] = 0;
        }
    }
    int want_debug = 0;
    if (self_path) {
        const char *b = strrchr(self_path, '/');
        b = b ? b + 1 : self_path;
        if (strstr(b, "debug")) want_debug = 1;
    }
    static const char *const names[4] = {
        "vnrun.nro", "vnrun-debug.nro",
        "vnrun_switch.nro", "vnrun_switch-debug.nro"
    };
    /* debug kernels prefer the debug frontend, normal kernels prefer vnrun.nro */
    static const int order_norm[4] = { 0, 1, 2, 3 };
    static const int order_dbg[4] = { 1, 0, 3, 2 };
    const int *ord = want_debug ? order_dbg : order_norm;
    /* derive the parent directory cleanly (strip a trailing "/kernels");
       never pass a path containing ".." to envSetNextLoad */
    char parent[640];
    parent[0] = 0;
    if (dir[0]) {
        size_t dl = strlen(dir);
        const char *ks = "/kernels";
        size_t kl = strlen(ks);
        if (dl > kl && strcmp(dir + dl - kl, ks) == 0) {
            size_t n = dl - kl;
            if (n >= sizeof(parent)) n = sizeof(parent) - 1;
            memcpy(parent, dir, n); parent[n] = 0;
        } else {
            const char *s2 = strrchr(dir, '/');
            if (s2 && s2 != dir) {
                size_t n = (size_t)(s2 - dir);
                if (n >= sizeof(parent)) n = sizeof(parent) - 1;
                memcpy(parent, dir, n); parent[n] = 0;
            }
        }
    }
    const char *dirs[4] = { dir, parent, "sdmc:/switch/vnrun", "sdmc:/switch" };
    char cand[800];
    char front[800];
    front[0] = 0;
    for (int d = 0; d < 4 && !front[0]; ++d) {
        if (!dirs[d] || !dirs[d][0]) continue;
        for (int i = 0; i < 4 && !front[0]; ++i) {
            snprintf(cand, sizeof(cand), "%s/%s", dirs[d], names[ord[i]]);
            if (vn_file_is_regular(cand)) { snprintf(front, sizeof(front), "%s", cand); break; }
        }
    }
    if (!front[0]) {
        const char *fb = "sdmc:/switch/vnrun/vnrun.nro";
        if (vn_file_is_regular(fb)) snprintf(front, sizeof(front), "%s", fb);
    }
    if (!front[0]) return;
    char args[900];
    snprintf(args, sizeof(args), "\"%s\"", front);
    envSetNextLoad(front, args);
}
#endif

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <fcntl.h>
#include <filesystem>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace artc;

namespace {

namespace fs = std::filesystem;

constexpr int kKeyTap = 1;

// Dev-only scripted taps: `artemis-linux <game> --tap x,y@frame ...` injects a
// stage-space click at the given 60 fps frame, mirroring `artc drive --tap`.
struct ScriptedTap {
    float x = 0, y = 0;
    long long frame = 0;
};
std::vector<ScriptedTap> g_scripted_taps;
long long g_frame_index = 0;
// Dev-only frame snapshot: --snapshot <out.png>@<frame> writes the composited
// stage at that frame (full resolution ground truth for local repro).
struct ScriptedSnapshot {
    std::string path;
    long long frame = 0;
};
std::vector<ScriptedSnapshot> g_snapshot_list;
std::vector<ScriptedSnapshot> g_snapshot_requests;
long long g_exit_at_frame = 0;  // zero retains the interactive host contract

bool ParseFrame(const std::string &text, long long &frame) {
    const auto result = std::from_chars(text.data(), text.data() + text.size(), frame);
    return result.ec == std::errc() && result.ptr == text.data() + text.size() && frame > 0;
}

bool ParseCoordinate(const std::string &text, float &value) {
    char *end = nullptr;
    errno = 0;
    value = std::strtof(text.c_str(), &end);
    return !text.empty() && text.find_first_of(" \t\r\n\f\v") == std::string::npos &&
           end == text.c_str() + text.size() && errno != ERANGE &&
           std::isfinite(value) &&
           static_cast<double>(value) >= std::numeric_limits<int>::min() &&
           static_cast<double>(value) <= std::numeric_limits<int>::max();
}

// Snapshot files are diagnostic artifacts, not saves. Never truncate an older
// capture (including when another process wins a race after argument parsing).
bool WriteSnapshot(const std::string &path, const std::vector<uint8_t> &png) {
    const int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) return false;
    size_t offset = 0;
    while (offset < png.size()) {
        const ssize_t n = ::write(fd, png.data() + offset, png.size() - offset);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { const int saved = errno; ::close(fd); errno = saved; return false; }
        offset += static_cast<size_t>(n);
    }
    return ::close(fd) == 0;
}

// ---- native [dialog] host box -------------------------------------------
// Prefer a desktop dialog tool (zenity, then kdialog) when a display is
// present; fall back to a terminal prompt on stdin for headless/scripted use.
struct ToolRun {
    int status = 127;  // 127 = not found / could not exec
    std::string out;
};

ToolRun RunDialogTool(const char *exe, const std::vector<std::string> &args) {
    ToolRun result;
    int fds[2];
    if (::pipe(fds) != 0) return result;
    const pid_t pid = ::fork();
    if (pid < 0) {
        ::close(fds[0]);
        ::close(fds[1]);
        return result;
    }
    if (pid == 0) {
        ::close(fds[0]);
        ::dup2(fds[1], STDOUT_FILENO);
        ::close(fds[1]);
        const int devnull = ::open("/dev/null", O_WRONLY);
        if (devnull >= 0) { ::dup2(devnull, STDERR_FILENO); ::close(devnull); }
        std::vector<char *> argv;
        argv.push_back(const_cast<char *>(exe));
        for (const auto &a : args) argv.push_back(const_cast<char *>(a.c_str()));
        argv.push_back(nullptr);
        ::execvp(exe, argv.data());
        ::_exit(127);
    }
    ::close(fds[1]);
    char buf[512];
    for (;;) {
        const ssize_t n = ::read(fds[0], buf, sizeof(buf));
        if (n > 0) result.out.append(buf, static_cast<size_t>(n));
        else if (n < 0 && errno == EINTR) continue;
        else break;
    }
    ::close(fds[0]);
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    if (WIFEXITED(status)) result.status = WEXITSTATUS(status);
    else result.status = 1;
    return result;
}

bool HasDisplay() {
    const char *display = std::getenv("DISPLAY");
    const char *wayland = std::getenv("WAYLAND_DISPLAY");
    return (display && *display) || (wayland && *wayland);
}

bool ShowHostDialog(DialogRequest &req) {
    const std::string title = req.title.empty() ? "artemis-compat" : req.title;
    auto runGtk = [&](const std::vector<std::string> &args) {
        return RunDialogTool("zenity", args);
    };
    auto runKde = [&](const std::vector<std::string> &args) {
        return RunDialogTool("kdialog", args);
    };
    ToolRun r;
    if (HasDisplay()) {
        if (req.has_input) {
            r = runGtk({"--entry", "--title", title, "--text", req.message});
            if (r.status == 127)
                r = runKde({"--title", title, "--inputbox", req.message, ""});
        } else if (req.has_result) {
            r = runGtk({"--question", "--title", title, "--text", req.message});
            if (r.status == 127)
                r = runKde({"--title", title, "--yesno", req.message});
        } else {
            r = runGtk({"--info", "--title", title, "--text", req.message});
            if (r.status == 127)
                r = runKde({"--title", title, "--msgbox", req.message});
        }
        if (r.status != 127) {
            if (req.has_input) {
                if (r.status == 0) {
                    std::string text = r.out;
                    while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
                        text.pop_back();
                    if (req.textfieldsize > 0 && text.size() > static_cast<size_t>(req.textfieldsize))
                        text.resize(req.textfieldsize);
                    req.text = text;
                    req.accepted = true;
                } else {
                    req.accepted = false;
                }
                return req.accepted;
            }
            if (req.has_result) {
                req.accepted = r.status == 0;
                return req.accepted;
            }
            // Message-only boxes are dismissed/OK, both progress the script.
            req.accepted = true;
            return true;
        }
    }
    // Terminal fallback. Without a tty, message-only dialogs still accept and
    // input/confirm dialogs cancel, matching the framework's modal failure
    // semantics without blocking a headless launch.
    if (req.message.empty())
        std::fprintf(stderr, "[%s] %s\n", title.c_str(), req.title.c_str());
    else
        std::fprintf(stderr, "[%s] %s\n", title.c_str(), req.message.c_str());
    if (!req.has_input && !req.has_result) {
        req.accepted = true;
        return true;
    }
    if (!::isatty(STDIN_FILENO)) {
        Log(kLogWarn, "linux host: no display/tty for [dialog]; treated as cancelled");
        req.accepted = false;
        return false;
    }
    std::fprintf(stderr, "%s", req.has_input ? "Enter text: " : "Confirm (y/N): ");
    std::fflush(stderr);
    char line[1024] = {};
    if (!std::fgets(line, sizeof(line), stdin)) {
        req.accepted = false;
        return false;
    }
    std::string value(line);
    while (!value.empty() && (value.back() == '\n' || value.back() == '\r'))
        value.pop_back();
    if (req.has_input) {
        if (req.textfieldsize > 0 && value.size() > static_cast<size_t>(req.textfieldsize))
            value.resize(req.textfieldsize);
        req.text = value;
        req.accepted = true;
        return true;
    }
    req.accepted = !value.empty() && (value[0] == 'y' || value[0] == 'Y');
    return req.accepted;
}

GLFWwindow *g_window = nullptr;
int g_windowed_x = 0, g_windowed_y = 0;
int g_windowed_w = 1280, g_windowed_h = 720;
bool g_have_windowed_rect = false;

struct Engine {
    struct RawInput {
        bool is_key = false;
        bool is_move = false;
        int key = 0;
        bool down = false;
        float x = 0, y = 0; // window coordinates (top-left origin)
    };

    std::unique_ptr<artc::EngineContext> ctx;
    int stage_w = 1280, stage_h = 720;
    bool booted = false;
    uint64_t drawn_rev = ~0ull;   // redraw gate: last presented layer revision
    bool exit_requested = false;
    bool presented_this_tick = false;
    int exit_code = 0;
    std::vector<std::string> pending_snapshots;
    std::set<std::string> completed_snapshots;
    long long completed_frame = 0;
    bool acceptance_reported = false;

    void FinishAcceptance(const char *host_name) {
        if (!g_exit_at_frame || acceptance_reported) return;
        acceptance_reported = true;
        size_t unfinished = 0;
        for (const auto &request : g_snapshot_requests) {
            if (completed_snapshots.count(request.path)) continue;
            ++unfinished;
            Log(kLogError, std::string(host_name) + ": unfinished snapshot " + request.path +
                           " @" + std::to_string(request.frame));
        }
        if (completed_frame < g_exit_at_frame || unfinished) exit_code = 1;
        Log(exit_code ? kLogError : kLogInfo,
            std::string(host_name) + ": acceptance completed_frame=" +
            std::to_string(completed_frame) + " target_frame=" +
            std::to_string(g_exit_at_frame) + " unfinished_snapshots=" +
            std::to_string(unfinished) + " exit_code=" + std::to_string(exit_code));
    }

    // window metrics: screen coordinates for input mapping, backing pixels for glViewport
    float pt_w = 1280, pt_h = 720;
    float fb_w = 1280, fb_h = 720;

    std::mutex mutex;
    std::deque<RawInput> events;

    bool Open(const std::string &game_path, const std::string &os,
              const std::string &save_dir) {
        ctx = std::make_unique<artc::EngineContext>();
        if (!ctx->Open(game_path, os, {}, save_dir)) {
            ctx.reset();
            return false;
        }
        stage_w = ctx->stageW();
        stage_h = ctx->stageH();
        artc::Log(kLogInfo, "linux host: stage=" + std::to_string(stage_w) + "x" +
                                std::to_string(stage_h));
        return true;
    }

    bool Boot() {
        if (!ctx || !ctx->Start()) return false;
        // Start() creates a fresh LuaEngine; restore the host window's live
        // fullscreen state before the boot script queries system="fullscreen".
        // Otherwise a [reset] back to the title (which re-runs first.iet)
        // reports windowed while the GLFW window is still fullscreen and the
        // boot script's [exec command=fullscreen] toggles it off.
        ctx->lua().SetFullscreen(g_window && glfwGetWindowMonitor(g_window) != nullptr);
        ctx->lua().SetDialogHandler([](artc::DialogRequest &req) -> bool {
            return ShowHostDialog(req);
        });
        ctx->lua().SetWindowHandler([this](const std::string &command) {
            ApplyWindowCommand(command);
        });
        if (!ctx->BootFramework()) return false;
        booted = true;
        return true;
    }

    void ApplyWindowCommand(const std::string &command) {
        if (!g_window) return;
        if (command == "minimize") {
            glfwIconifyWindow(g_window);
            Log(kLogInfo, "linux host: minimize requested");
            return;
        }
        if (command != "fullscreen") return;
        const bool fullscreen = glfwGetWindowMonitor(g_window) != nullptr;
        if (!fullscreen) {
            int x = 0, y = 0, w = stage_w, h = stage_h;
#if GLFW_VERSION_MAJOR > 3 || (GLFW_VERSION_MAJOR == 3 && GLFW_VERSION_MINOR >= 4)
            const bool wayland = glfwGetPlatform() == GLFW_PLATFORM_WAYLAND;
#else
            const bool wayland = std::getenv("WAYLAND_DISPLAY") != nullptr &&
                                 std::getenv("DISPLAY") == nullptr;
#endif
            // Wayland has no global window coordinates; restoring to (0,0)
            // lets the compositor place the windowed frame.
            if (!wayland) glfwGetWindowPos(g_window, &x, &y);
            glfwGetWindowSize(g_window, &w, &h);
            GLFWmonitor *monitor = glfwGetPrimaryMonitor();
            const GLFWvidmode *mode = monitor ? glfwGetVideoMode(monitor) : nullptr;
            if (!monitor || !mode) {
                Log(kLogWarn, "linux host: fullscreen unavailable (no primary monitor)");
                return;
            }
            g_windowed_x = x; g_windowed_y = y;
            g_windowed_w = w > 0 ? w : stage_w;
            g_windowed_h = h > 0 ? h : stage_h;
            g_have_windowed_rect = true;
            glfwSetWindowMonitor(g_window, monitor, 0, 0, mode->width, mode->height,
                                 mode->refreshRate);
            Log(kLogInfo, "linux host: fullscreen on (" + std::to_string(mode->width) +
                              "x" + std::to_string(mode->height) + ")");
        } else {
            const int x = g_have_windowed_rect ? g_windowed_x : 0;
            const int y = g_have_windowed_rect ? g_windowed_y : 0;
            const int w = g_have_windowed_rect ? g_windowed_w : stage_w;
            const int h = g_have_windowed_rect ? g_windowed_h : stage_h;
            glfwSetWindowMonitor(g_window, nullptr, x, y, w, h, 0);
            Log(kLogInfo, "linux host: fullscreen off");
        }
        if (ctx && ctx->Started())
            ctx->lua().SetFullscreen(glfwGetWindowMonitor(g_window) != nullptr);
    }

    void Enqueue(const RawInput &ev) {
        std::lock_guard<std::mutex> lk(mutex);
        events.push_back(ev);
        if (events.size() > 512) events.pop_front();
    }

    void Pointer(float x, float y, bool move, bool down) {
        RawInput ev;
        ev.x = x;
        ev.y = y;
        ev.is_move = move;
        ev.down = down;
        ev.key = kKeyTap;
        Enqueue(ev);
    }

    void Key(int key, bool down) {
        RawInput ev;
        ev.is_key = true;
        ev.key = key;
        ev.down = down;
        Enqueue(ev);
    }

    void MapPoint(float px, float py, float *sx, float *sy) const {
        const float s = std::min(pt_w / stage_w, pt_h / stage_h);
        const float vw = stage_w * s, vh = stage_h * s;
        const float vx = (pt_w - vw) * 0.5f, vy = (pt_h - vh) * 0.5f;
        *sx = (px - vx) / vw * stage_w;
        *sy = (py - vy) / vh * stage_h;
    }

    void DrainInput() {
        std::deque<RawInput> batch;
        {
            std::lock_guard<std::mutex> lk(mutex);
            batch.swap(events);
        }
        if (!ctx || !ctx->Started()) return;
        artc::LuaEngine *lua = &ctx->lua();
        int touch = 0;
        bool tapped = false;
        float tap_x = 0, tap_y = 0;
        for (const auto &ev : batch) {
            if (ev.is_key) {
                if (ev.down) lua->PushKeyDown(ev.key);
                else lua->PushKeyUp(ev.key);
                continue;
            }
            float sx = 0, sy = 0;
            MapPoint(ev.x, ev.y, &sx, &sy);
            if (ev.is_move) {
                lua->SetMousePoint(sx, sy);
                lua->DragMove(sx, sy);
                continue;
            }
            lua->SetMousePoint(sx, sy);
            if (ev.down) {
                lua->PushKeyDown(kKeyTap);
                touch = 1;
                lua->BeginDrag(sx, sy);
            } else {
                lua->PushKeyUp(kKeyTap);
                touch = 0;
                const bool dragging = lua->DragMoved();
                lua->EndDrag();
                if (!dragging) { tapped = true; tap_x = sx; tap_y = sy; }
            }
            lua->SetTouchCount(touch);
        }
        if (tapped && lua) lua->ClickAt(tap_x, tap_y);
    }

    void DrainQueued() {
        if (!ctx || !ctx->Started()) return;
        artc::LuaEngine &lua = ctx->lua();
        artc::AsbRunner &runner = ctx->runner();
        while (!lua.IsWaiting() && lua.HasQueuedTag()) {
            std::string name;
            std::vector<std::pair<std::string, std::string>> attrs;
            if (!lua.PopQueuedTag(&name, &attrs)) break;
            if (name == "jump" || name == "call") {
                std::string file, label;
                for (const auto &kv : attrs) {
                    if (kv.first == "file") file = kv.second;
                    else if (kv.first == "label") label = kv.second;
                }
                if (name == "call") runner.Call(file, label);
                else runner.Jump(file, label);
            } else {
                lua.DispatchTag(name, attrs, false);
            }
        }
    }

    void Step() {
        if (!ctx || !ctx->Started()) return;
        artc::LuaEngine &lua = ctx->lua();
        artc::AsbRunner &runner = ctx->runner();
        if (runner.Loaded() && !runner.Halted() && !lua.IsWaiting()) {
            for (int i = 0; i < 4 && runner.Loaded() && !runner.Halted(); ++i) {
                runner.ExecuteLine(lua);
                DrainQueued();
                if (lua.IsWaiting()) break;
            }
        } else if (!lua.IsWaiting() && lua.HasQueuedTag()) {
            DrainQueued();
        }
    }

    void Present() {
        if (fb_w < 1 || fb_h < 1) return;
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDisable(GL_SCISSOR_TEST);
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_CULL_FACE);
        glViewport(0, 0, (GLsizei)fb_w, (GLsizei)fb_h);
        glClearColor(0.f, 0.f, 0.f, 1.f);
        glClear(GL_COLOR_BUFFER_BIT);
        const float s = std::min(fb_w / stage_w, fb_h / stage_h);
        const int vw = (int)(stage_w * s), vh = (int)(stage_h * s);
        const int vx = ((int)fb_w - vw) / 2, vy = ((int)fb_h - vh) / 2;
        glViewport(vx, vy, vw, vh);
        ctx->compositor().Draw();
        presented_this_tick = true;
    }

    void Tick(float backing_w, float backing_h, float points_w, float points_h) {
        presented_this_tick = false;
        if (backing_w != fb_w || backing_h != fb_h) drawn_rev = ~0ull; // resize repaint
        fb_w = backing_w;
        fb_h = backing_h;
        pt_w = points_w;
        pt_h = points_h;

        if (ctx && ctx->Started() && ctx->lua().ConsumeResetRequest()) {
            artc::Log(kLogInfo, "linux host: reset requested; re-running boot chain");
            ctx->ResetSession();
            booted = false;
            drawn_rev = ~0ull;
        }
        if (ctx && ctx->Started() && ctx->lua().ConsumeExitRequest()) {
            artc::Log(kLogInfo, "linux host: exit requested");
            exit_requested = true;
            return;
        }
        if (!booted && !Boot()) {
            exit_code = 1;
            exit_requested = true;
            return;
        }
        DrainInput();
        if (ctx && ctx->Started()) {
            ctx->lua().SetFullscreen(g_window && glfwGetWindowMonitor(g_window) != nullptr);
            ++g_frame_index;
            // Dev-only scripted taps (--tap x,y@frame): stage pixels, one-shot.
            for (auto it = g_scripted_taps.begin(); it != g_scripted_taps.end();) {
                if (it->frame == g_frame_index) {
                    Log(kLogInfo, "linux host: scripted tap " +
                                      std::to_string(int(it->x)) + "," +
                                      std::to_string(int(it->y)) + " @" +
                                      std::to_string(g_frame_index));
                    ctx->lua().SetMousePoint(1, 1);
                    ctx->lua().SetMousePoint(it->x, it->y);
                    ctx->lua().PushKeyDown(kKeyTap);
                    ctx->lua().BeginDrag(it->x, it->y);
                    ctx->lua().PushKeyUp(kKeyTap);
                    ctx->lua().EndDrag();
                    ctx->lua().SetTouchCount(0);
                    ctx->lua().ClickAt(it->x, it->y);
                    it = g_scripted_taps.erase(it);
                } else {
                    ++it;
                }
            }
            // Dev-only full-resolution frame snapshots (--snapshot out.png@frame).
            for (auto it = g_snapshot_list.begin(); it != g_snapshot_list.end();) {
                if (it->frame == g_frame_index) {
                    pending_snapshots.push_back(it->path);
                    it = g_snapshot_list.erase(it);
                } else {
                    ++it;
                }
            }
        }
        if (ctx && ctx->Started()) {
            ctx->lua().RunEnterFrame();
            DrainQueued();
        }
        Step();
        if (ctx && ctx->Started()) {
            ctx->compositor().Update(ctx->lua().NowMs());
            // Redraw gate (T2-2): a fully static scene skips clear+draw.
            const double now = ctx->lua().NowMs();
            const bool animating =
                ctx->compositor().PendingAnimationMs(now) > 0 ||
                ctx->compositor().TransitionActive() ||
                ctx->compositor().PendingTextMs(now) > 0;
            if (fb_w >= 1 && fb_h >= 1 &&
                (drawn_rev != ctx->compositor().Revision() || animating)) {
                Present();
                drawn_rev = ctx->compositor().Revision();
            }
            if (!pending_snapshots.empty()) {
                SnapshotImage image;
                std::vector<uint8_t> png;
                if (!ctx->compositor().Snapshot(image) ||
                    !image.EncodePng(image.width, image.height, png)) {
                    Log(kLogError, "linux host: snapshot capture/encode failed");
                    exit_code = 1;
                    exit_requested = true;
                } else {
                    for (const auto &path : pending_snapshots) {
                        if (!WriteSnapshot(path, png)) {
                            Log(kLogError, "linux host: snapshot write failed: " + path +
                                           ": " + std::strerror(errno));
                            exit_code = 1;
                            exit_requested = true;
                        } else {
                            completed_snapshots.insert(path);
                            Log(kLogInfo, "linux host: snapshot -> " + path);
                        }
                    }
                }
                pending_snapshots.clear();
            }
            ctx->lua().EndFrame();
            completed_frame = g_frame_index;
            if (g_exit_at_frame && g_frame_index >= g_exit_at_frame)
                exit_requested = true;  // capture and EndFrame happen before exit
        }
    }
};

Engine *g_engine = nullptr;
bool g_left_down = false;

void GlfwError(int code, const char *description) {
    std::fprintf(stderr, "[Artemis] [ERROR] glfw error %d: %s\n", code,
                 description ? description : "(unknown)");
}

int KeyCodeForGlfw(int key) {
    // Windows VK-style ids used by the Artemis keyconfig tables (keyconfig_no_table).
    switch (key) {
        case GLFW_KEY_BACKSPACE: return 8;
        case GLFW_KEY_ENTER:
        case GLFW_KEY_KP_ENTER: return 13;
        case GLFW_KEY_LEFT_SHIFT:
        case GLFW_KEY_RIGHT_SHIFT: return 16;
        case GLFW_KEY_LEFT_CONTROL:
        case GLFW_KEY_RIGHT_CONTROL: return 17;
        case GLFW_KEY_LEFT_ALT:
        case GLFW_KEY_RIGHT_ALT: return 18;
        case GLFW_KEY_ESCAPE: return 27;
        case GLFW_KEY_SPACE: return 32;
        case GLFW_KEY_PAGE_UP: return 33;
        case GLFW_KEY_PAGE_DOWN: return 34;
        case GLFW_KEY_LEFT: return 37;
        case GLFW_KEY_UP: return 38;
        case GLFW_KEY_RIGHT: return 39;
        case GLFW_KEY_DOWN: return 40;
        case GLFW_KEY_INSERT: return 45;
        case GLFW_KEY_DELETE: return 46;
        case GLFW_KEY_A: return 65;
        case GLFW_KEY_C: return 67;
        case GLFW_KEY_L: return 76;
        case GLFW_KEY_S: return 83;
        case GLFW_KEY_V: return 86;
        case GLFW_KEY_X: return 88;
        case GLFW_KEY_Z: return 90;
        case GLFW_KEY_F1: return 112;
        case GLFW_KEY_F2: return 113;
        case GLFW_KEY_F3: return 114;
        case GLFW_KEY_F4: return 115;
        case GLFW_KEY_F5: return 116;
        case GLFW_KEY_F6: return 117;
        case GLFW_KEY_F7: return 118;
        case GLFW_KEY_F8: return 119;
        case GLFW_KEY_KP_0: return 96;
        case GLFW_KEY_KP_1: return 97;
        case GLFW_KEY_KP_2: return 98;
        case GLFW_KEY_KP_3: return 99;
        case GLFW_KEY_KP_4: return 100;
        case GLFW_KEY_KP_5: return 101;
        case GLFW_KEY_KP_6: return 102;
        case GLFW_KEY_KP_7: return 103;
        case GLFW_KEY_KP_8: return 104;
        case GLFW_KEY_KP_9: return 105;
        case GLFW_KEY_KP_MULTIPLY: return 106;
        case GLFW_KEY_KP_ADD: return 107;
        case GLFW_KEY_KP_SUBTRACT: return 109;
        case GLFW_KEY_KP_DECIMAL: return 110;
        case GLFW_KEY_KP_DIVIDE: return 111;
        default: return 0;
    }
}

void OnCursorPos(GLFWwindow *, double x, double y) {
    if (g_engine) g_engine->Pointer((float)x, (float)y, true, g_left_down);
}

void OnMouseButton(GLFWwindow *window, int button, int action, int) {
    if (!g_engine) return;
    double x = 0, y = 0;
    glfwGetCursorPos(window, &x, &y);
    const bool down = action == GLFW_PRESS;
    if (button == GLFW_MOUSE_BUTTON_LEFT) {
        g_left_down = down;
        g_engine->Pointer((float)x, (float)y, false, down);
    } else if (button == GLFW_MOUSE_BUTTON_RIGHT) {
        // Right button = the framework's back/return key (id 2, MWOFF/RCLICK).
        g_engine->Key(2, down);
    } else if (button == GLFW_MOUSE_BUTTON_MIDDLE) {
        g_engine->Key(4, down);
    }
}

void OnKey(GLFWwindow *, int key, int, int action, int) {
    if (!g_engine) return;
    if (action != GLFW_PRESS && action != GLFW_RELEASE) return;
    const int code = KeyCodeForGlfw(key);
    if (code > 0) g_engine->Key(code, action == GLFW_PRESS);
}

} // namespace

static bool argv0_has_debug_tag(const char *a0) {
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

int main(int argc, char **argv) {
#ifdef __SWITCH__
    /* NRO 文件名带 debug 后缀（artemis-debug.nro）开启全部诊断日志，
       普通 artemis.nro 仅输出警告/错误。 */
    {
        int dbg = argv0_has_debug_tag(argc > 0 ? argv[0] : nullptr) ? 1 : 0;
        const char *ev = std::getenv("VN_DEBUG");
        if (ev && *ev && std::atoi(ev)) dbg = 1;
        setenv("VN_DEBUG", dbg ? "1" : "0", 1);
    }
#endif
    if (argc < 2 || std::strcmp(argv[1], "--help") == 0) {
        std::fprintf(stderr,
                     "usage: artemis-linux <game-dir|pack.pfs> [--os windows|android]\n"
                     "  [--save-dir path] [--frames N | --exit-at-frame N]\n"
                     "  [--tap x,y@frame]... [--snapshot out.png@frame]...\n"
                     "Frames are positive, 1-based; exit follows snapshots at frame N.\n"
                     "Bounded runs fail if they exit before N or leave requested snapshots unfinished.\n"
                     "Tap coordinates must be finite and within signed int range.\n"
                     "Snapshots must be new files; use a unique private output directory.\n"
                     "Environment: ARTC_ALSA_DEVICE (default \"default\"), ARTC_GLFW_PLATFORM\n"
                     "  (auto, x11, wayland).\n");
        return argc < 2 ? 2 : 0;
    }
    std::string game_path = argv[1];
    std::string os = "windows";
    std::string save_dir;
    auto bad = [](const std::string &message) {
        std::fprintf(stderr, "artemis-linux: %s\n", message.c_str());
        return 2;
    };
    if (game_path.rfind("--", 0) == 0) return bad("expected game path, got option: " + game_path);
    for (int i = 2; i < argc; ++i) {
        const std::string option = argv[i];
        if (option != "--os" && option != "--save-dir" && option != "--tap" &&
            option != "--snapshot" && option != "--frames" && option != "--exit-at-frame")
            return bad("unknown option: " + option);
        if (i + 1 >= argc || !*argv[i + 1] || std::strncmp(argv[i + 1], "--", 2) == 0)
            return bad("missing value for " + option);
        const std::string value = argv[++i];
        if (option == "--os") {
            if (value != "windows" && value != "android") return bad("invalid --os: " + value);
            os = value;
        } else if (option == "--save-dir") {
            if (!save_dir.empty()) return bad("--save-dir may only be specified once");
            save_dir = value;
        } else if (option == "--frames" || option == "--exit-at-frame") {
            if (g_exit_at_frame || !ParseFrame(value, g_exit_at_frame))
                return bad("specify one positive integer frame limit");
        } else if (option == "--tap") {
            float x = 0, y = 0;
            long long frame = 0;
            const auto comma = value.find(','), at = value.rfind('@');
            if (comma == std::string::npos || at == std::string::npos || comma >= at ||
                !ParseCoordinate(value.substr(0, comma), x) ||
                !ParseCoordinate(value.substr(comma + 1, at - comma - 1), y) ||
                !ParseFrame(value.substr(at + 1), frame)) return bad("invalid --tap: " + value);
            g_scripted_taps.push_back({x, y, frame});
        } else if (option == "--snapshot") {
            long long frame = 0;
            const auto at = value.rfind('@');
            if (at == std::string::npos || at == 0 || !ParseFrame(value.substr(at + 1), frame))
                return bad("invalid --snapshot: " + value);
            const std::string path = value.substr(0, at);
            std::error_code ec;
            const auto absolute = fs::absolute(path, ec).lexically_normal();
            if (ec) return bad("invalid snapshot path: " + path);
            const auto status = fs::symlink_status(absolute, ec);
            if (fs::exists(status) || (ec && ec != std::errc::no_such_file_or_directory))
                return bad("snapshot path exists or is inaccessible: " + path);
            for (const auto &snapshot : g_snapshot_list)
                if (snapshot.path == absolute.string()) return bad("duplicate snapshot path: " + path);
            g_snapshot_list.push_back({absolute.string(), frame});
            g_snapshot_requests.push_back(g_snapshot_list.back());
        }
    }
    for (const auto &tap : g_scripted_taps)
        if (g_exit_at_frame && tap.frame > g_exit_at_frame) return bad("tap is after exit frame");
    for (const auto &snapshot : g_snapshot_list)
        if (g_exit_at_frame && snapshot.frame > g_exit_at_frame) return bad("snapshot is after exit frame");

    auto engine = std::make_unique<Engine>();
    if (!engine->Open(game_path, os, save_dir)) {
        engine->exit_code = 1;
        engine->FinishAcceptance("linux host");
        return 1;
    }
    g_engine = engine.get();

    glfwSetErrorCallback(GlfwError);
    const char *platform = std::getenv("ARTC_GLFW_PLATFORM");
    const bool forceX11 = platform && std::strcmp(platform, "x11") == 0;
    const bool forceWayland = platform && std::strcmp(platform, "wayland") == 0;
#if GLFW_VERSION_MAJOR > 3 || (GLFW_VERSION_MAJOR == 3 && GLFW_VERSION_MINOR >= 4)
    constexpr bool kHasPlatformHint = true;
#else
    constexpr bool kHasPlatformHint = false;
#endif
    auto tryWindow = [&](int platform_hint) -> GLFWwindow * {
#if GLFW_VERSION_MAJOR > 3 || (GLFW_VERSION_MAJOR == 3 && GLFW_VERSION_MINOR >= 4)
        glfwInitHint(GLFW_PLATFORM, platform_hint);
#else
        (void)platform_hint;
#endif
        if (!glfwInit()) return nullptr;
        glfwDefaultWindowHints();
        glfwWindowHint(GLFW_CLIENT_API, GLFW_OPENGL_ES_API);
        glfwWindowHint(GLFW_CONTEXT_CREATION_API, GLFW_EGL_CONTEXT_API);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 2);
        glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
        glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);
        GLFWwindow *win = glfwCreateWindow(engine->stage_w, engine->stage_h,
                                           "artemis-compat", nullptr, nullptr);
        if (!win) {
            glfwTerminate();
            return nullptr;
        }
        glfwMakeContextCurrent(win);
        glfwSwapInterval(1);
        glfwSetCursorPosCallback(win, OnCursorPos);
        glfwSetMouseButtonCallback(win, OnMouseButton);
        glfwSetKeyCallback(win, OnKey);
        return win;
    };
    GLFWwindow *window = nullptr;
    if (forceX11 && kHasPlatformHint) {
#if GLFW_VERSION_MAJOR > 3 || (GLFW_VERSION_MAJOR == 3 && GLFW_VERSION_MINOR >= 4)
        window = tryWindow(GLFW_PLATFORM_X11);
#endif
    } else if (forceWayland && kHasPlatformHint) {
#if GLFW_VERSION_MAJOR > 3 || (GLFW_VERSION_MAJOR == 3 && GLFW_VERSION_MINOR >= 4)
        window = tryWindow(GLFW_PLATFORM_WAYLAND);
#endif
    } else {
#if GLFW_VERSION_MAJOR > 3 || (GLFW_VERSION_MAJOR == 3 && GLFW_VERSION_MINOR >= 4)
        window = tryWindow(GLFW_ANY_PLATFORM);
        if (!window) window = tryWindow(GLFW_PLATFORM_X11);
#else
        window = tryWindow(0);
#endif
    }
    if (!window) {
        std::fprintf(stderr, "artemis-linux: cannot create a GLFW/EGL window "
                             "(display=%s, wayland=%s)\n",
                     std::getenv("DISPLAY") ? std::getenv("DISPLAY") : "(unset)",
                     std::getenv("WAYLAND_DISPLAY") ? std::getenv("WAYLAND_DISPLAY") : "(unset)");
        glfwTerminate();
        engine->exit_code = 1;
        engine->FinishAcceptance("linux host");
        g_engine = nullptr;
        return 1;
    }

    g_window = window;
    const long long max_frames = g_exit_at_frame;
    auto deadline = std::chrono::steady_clock::now();
    constexpr auto kFrameInterval = std::chrono::microseconds(16667);
    long long loops = 0;
    while (!glfwWindowShouldClose(window) && !engine->exit_requested) {
        if (max_frames > 0 && loops >= max_frames + 2) break;  // safety bound
        glfwPollEvents();
        int win_w = 0, win_h = 0, fb_w = 0, fb_h = 0;
        glfwGetWindowSize(window, &win_w, &win_h);
        glfwGetFramebufferSize(window, &fb_w, &fb_h);
        const bool iconified = glfwGetWindowAttrib(window, GLFW_ICONIFIED) != 0;
        if (!iconified)
            engine->Tick((float)fb_w, (float)fb_h, (float)win_w, (float)win_h);
        if (engine->presented_this_tick && fb_w > 0 && fb_h > 0)
            glfwSwapBuffers(window);
        ++loops;
        // Fixed 60 Hz pacing: swap interval supplies display pacing when a frame
        // is presented; the absolute deadline keeps skipped/snapshot frames on
        // wall-clock time (needed for frame-indexed taps and animations).
        deadline += kFrameInterval;
        const auto now = std::chrono::steady_clock::now();
        if (now < deadline) std::this_thread::sleep_until(deadline);
        else if (now - deadline > std::chrono::milliseconds(500)) deadline = now;
    }

    if (g_window) g_window = nullptr;
    glfwMakeContextCurrent(window);
    // Quitting via the window close button never reaches the script's [exit]
    // tag, so flush the same system data here (quit-dialog settings, config).
    if (engine->ctx && engine->booted && engine->ctx->Started())
        engine->ctx->lua().PersistSystemState();
    engine->FinishAcceptance("linux host");
    const int exit_code = engine->exit_code;
#ifdef __SWITCH__
    /* Point the loader at vnrun, then run the full GL / SDL / audio teardown
       before returning from main. */
    vn_switch_return_to_frontend(argc > 0 ? argv[0] : nullptr);
#endif
    g_engine = nullptr;
    engine.reset();  // shutdown compositor GL while the context is current
    glfwDestroyWindow(window);
    glfwTerminate();
    return exit_code;
}
