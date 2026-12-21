#include "core/engine_context.h"
#include "render/compositor.h"
#include "script/lua_engine.h"
#include "pack/pack_manager.h"
#include "pack/sha1.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <vector>
namespace fs = std::filesystem;
namespace {
int failures = 0;
int gc_completed = 0;
int RecordGc(lua_State *) { ++gc_completed; return 0; }
void Check(bool ok, const char *what) {
    if (!ok) { ++failures; std::cerr << "FAIL: " << what << "\n"; }
}
void Put32(std::vector<uint8_t> &out, uint32_t v) {
    out.push_back(v & 0xFF);
    out.push_back((v >> 8) & 0xFF);
    out.push_back((v >> 16) & 0xFF);
    out.push_back((v >> 24) & 0xFF);
}

struct FileSpec { std::string name; std::string data; };
std::vector<uint8_t> BuildPack(const std::vector<FileSpec> &files) {
    std::vector<uint8_t> records;
    for (const auto &f : files) {
        Put32(records, (uint32_t)f.name.size());
        records.insert(records.end(), f.name.begin(), f.name.end());
        Put32(records, 0);
        Put32(records, 0);
        Put32(records, (uint32_t)f.data.size());
    }
    const uint32_t index_size = (uint32_t)records.size() + 4;
    const uint32_t data_start = 7 + index_size;
    std::vector<uint8_t> data;
    size_t record_pos = 0;
    for (const auto &f : files) {
        const uint32_t off = data_start + (uint32_t)data.size();
        const size_t field = record_pos + 4 + f.name.size() + 4;
        records[field + 0] = off & 0xFF;
        records[field + 1] = (off >> 8) & 0xFF;
        records[field + 2] = (off >> 16) & 0xFF;
        records[field + 3] = (off >> 24) & 0xFF;
        data.insert(data.end(), f.data.begin(), f.data.end());
        record_pos += 4 + f.name.size() + 12;
    }
    std::vector<uint8_t> hashed;
    Put32(hashed, (uint32_t)files.size());
    hashed.insert(hashed.end(), records.begin(), records.end());
    std::vector<uint8_t> key(20);
    artc::Sha1(hashed.data(), hashed.size(), key.data());
    size_t offset = 0;
    for (const auto &f : files) {
        for (size_t i = 0; i < f.data.size(); ++i)
            data[offset + i] ^= key[i % key.size()];
        offset += f.data.size();
    }
    std::vector<uint8_t> out;
    out.push_back('p'); out.push_back('f'); out.push_back('8');
    Put32(out, index_size);
    Put32(out, (uint32_t)files.size());
    out.insert(out.end(), records.begin(), records.end());
    out.insert(out.end(), data.begin(), data.end());
    return out;
}

}
int main() {
    const auto root = fs::temp_directory_path() / ("artc_context_" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto a = root / "a", b = root / "b", saves = root / "private-saves";
    for (const auto &dir : {a, b, saves}) fs::create_directories(dir);
    auto write = [](const fs::path &dir, std::vector<FileSpec> files) {
        const auto bytes = BuildPack(files);
        std::ofstream out(dir / "root.pfs", std::ios::binary);
        out.write(reinterpret_cast<const char *>(bytes.data()), bytes.size());
    };
    write(a, {{"system.ini", "[ANDROID]\nWIDTH=640\nHEIGHT=480\n"},
              {"system/first.iet", "[lua]\ncontext_marker=17\n[/lua]\n"}});
    write(b, {{"system/first.iet", "[lua]\ncontext_marker=23\n[/lua]\n"}});
    artc::EngineContext ctx;
    Check(!ctx.Start(false), "start before open is rejected");
    Check(!ctx.BootFramework(), "boot before start is rejected");
    Check(!ctx.Open((root / "missing.pfs").string(), "android"), "failed pack open");
    Check(!ctx.Opened(), "failed open leaves no pack");
    Check(ctx.Open(a.string(), "android"), "open default layout");
    Check(ctx.saveDir() == a.string(), "default saves next to pack");
    Check(ctx.stageW() == 640 && ctx.stageH() == 480, "read initial stage");
    // Android frame-loop regression: a surface change before the first
    // Start() releases stale compositor GL state. The compositor must exist
    // as soon as the pack chain is open and releasing it before Start() must
    // be a safe no-op (it owns no GL objects yet).
    Check(ctx.Opened() && !ctx.Started(), "open keeps the session unstarted");
    ctx.compositor().ReleaseGl();
    ctx.compositor().ReleaseGl();
    Check(ctx.Start(false) && ctx.BootFramework(), "boot initial session");
    Check(ctx.lua().SaveDir() == a.string(), "Lua receives default save directory");
    auto *audio = &ctx.audio();
    ctx.ResetSession();
    Check(ctx.Opened() && !ctx.Started(), "reset keeps packs and drops session");
    Check(ctx.Start(false) && ctx.BootFramework(), "boot reset session");
    Check(&ctx.audio() == audio, "audio remains owned by context across reset");
    artc::EngineContext::SetCurrent(&ctx);
    ctx.Shutdown();
    ctx.Shutdown();
    Check(!ctx.Opened() && !ctx.Started(), "shutdown is idempotent");
    Check(artc::EngineContext::Current() == nullptr, "shutdown removes registry entry");
    Check(ctx.Open(b.string(), "ohos", {}, saves.string()), "reopen another game");
    Check(ctx.stageW() == 1280 && ctx.stageH() == 720, "new game does not inherit old ini");
    Check(ctx.Start(false) && ctx.BootFramework(), "boot with explicit save directory");
    Check(ctx.lua().SaveDir() == saves.string(), "Lua receives explicit save directory");
    Check(ctx.lua().SaveSystemData(), "write system data in selected directory");
    Check(fs::exists(saves / "system.dat"), "system data written outside game directory");
    Check(!fs::exists(b / "system.dat"), "explicit save path leaves game directory untouched");
    ctx.Shutdown();
    // An unguarded framework callback may abort that function, but must not
    // corrupt the VM stack or prevent later boot instructions from running.
    // This verifies the existing protected boundary; it does not invent a
    // catalog schema or claim incomplete game initialization is repaired.
    const auto faulty = root / "faulty-catalog";
    fs::create_directories(faulty);
    write(faulty, {{"system/first.iet", R"([lua]
        function boot_sysvo(e,p)
            assert(e:file('absent.csv'), 'synthetic missing system-voice catalog')
        end
    [/lua]
    [calllua function=boot_sysvo]
    [lua]
        after_sysvo_error=29
        assert(user_func_sysvo==nil and type(conf)=='table')
    [/lua]
    )"}});
    Check(ctx.Open(faulty.string(), "android") && ctx.Start(false), "initialize catalog error boot");
    Check(ctx.BootFramework(), "protected callback failure does not abort the boot interpreter");
    Check(ctx.lua().DoString("assert(after_sysvo_error==29)", "boot callback boundary"),
          "boot instructions after a callback failure still execute");
    ctx.Shutdown();
    // Boot scripts use real control flow: only the taken branch runs, and a
    // Lua-originated call during boot returns to the following boot line.
    const auto flow = root / "boot-control-flow";
    fs::create_directories(flow);
    write(flow, {{"system/first.iet", R"(
    [lua]
        boot_branch = boot_branch or 'none'
        boot_called = boot_called or 0
        function boot_pick(e, p) boot_branch = p.branch end
        function boot_init(e) e:tag{'call', file='system/flow.iet'} end
    [/lua]
    [calllua function=boot_init]
    [if estimate="$g.pick == 1"]
        [calllua function=boot_pick branch=one]
    [elseif estimate="$g.pick == 2"]
        [calllua function=boot_pick branch=two]
    [else]
        [calllua function=boot_pick branch=other]
    [/if]
    [stop]
    )"},
                 {"system/flow.iet", "[lua]\n        boot_called = (boot_called or 0) + 1\n    [/lua]\n    [return]\n"}});
    Check(ctx.Open(flow.string(), "android") && ctx.Start(false), "initialize control-flow boot");
    Check(ctx.lua().DoString("e:tag{'var', name='g.pick', data='2'}", "boot branch var"),
          "seed boot branch variable");
    Check(ctx.BootFramework(), "boot executes conditional script control flow");
    Check(ctx.lua().DoString(
              "assert(boot_branch == 'two' and boot_called == 1)", "boot branch result"),
          "boot runs only the taken branch and returns from a Lua-issued call");
    ctx.Shutdown();
    // Hosts restore the live window fullscreen state before boot scripts
    // query system="fullscreen": a reset back to the title must not report
    // windowed while the host window is still fullscreen, and a windowed boot
    // with a saved fullscreen preference still requests the toggle.
    const auto fullscreen_boot = root / "boot-fullscreen";
    fs::create_directories(fullscreen_boot);
    write(fullscreen_boot, {{"system/first.iet", R"(
    [var name="t.tmp" system="fullscreen"]
    [if estimate="$t.tmp == 0"]
        [exec command="fullscreen"]
    [/if]
    [stop]
    )"}});
    int fullscreen_requests = 0;
    auto install_window_probe = [&]() {
        ctx.lua().SetWindowHandler([&](const std::string &command) {
            if (command == "fullscreen") ++fullscreen_requests;
        });
    };
    Check(ctx.Open(fullscreen_boot.string(), "android") && ctx.Start(false),
          "initialize fullscreen boot");
    ctx.lua().SetFullscreen(true);
    install_window_probe();
    Check(ctx.BootFramework(), "boot with host fullscreen");
    Check(fullscreen_requests == 0,
          "boot sync keeps an already-fullscreen host window fullscreen");
    ctx.Shutdown();
    Check(ctx.Open(fullscreen_boot.string(), "android") && ctx.Start(false),
          "reinitialize fullscreen boot");
    ctx.lua().SetFullscreen(false);
    install_window_probe();
    Check(ctx.BootFramework(), "boot with host windowed");
    Check(fullscreen_requests == 1,
          "windowed boot applies the saved fullscreen preference");
    ctx.Shutdown();
    // ResetSession retires the runner before lua_close executes __gc.
    // Finalizers may query the bridge but must not invoke retired flow hooks.
    const auto finalizer = root / "retired-runner-finalizer";
    fs::create_directories(finalizer);
    write(finalizer, {{"system/first.iet", "*top\n[stop]\n"},
                      {"story.iet", "*story\n[clickwait]\n[stop]\n"},
                      {"settings.iet", "*settings\n[stop]\n"}});
    const bool ready = ctx.Open(finalizer.string(), "android") &&
                       ctx.Start(false) && ctx.BootFramework();
    Check(ready, "boot synthetic finalizer session");
    if (ready) {
        int retired_hook_calls = 0;
        ctx.lua().SetJumpHandler([&](const std::string &, const std::string &) { ++retired_hook_calls; });
        ctx.lua().SetCallHandler([&](const std::string &, const std::string &) { ++retired_hook_calls; });
        ctx.lua().SetStopHandler([&](const std::string &) { ++retired_hook_calls; });
        lua_pushcfunction(ctx.lua().state(), RecordGc);
        lua_setglobal(ctx.lua().state(), "record_gc");
        Check(ctx.lua().DoString(R"(
            assert(#e:getScriptStack() > 0)
            session_gc=newproxy(true)
            getmetatable(session_gc).__gc=function()
                e:getScriptWaitReason()
                assert(#e:getScriptStack() == 0)
                e:tag{'jump',file='story.iet',label='story'}
                e:tag{'call',file='settings.iet',label='settings'}
                e:tag{'stop'}
                record_gc()
            end
        )", "session finalizer"), "retain finalizer until reset");
        ctx.ResetSession();
        Check(gc_completed == 1 && retired_hook_calls == 0 && !ctx.Started(),
              "Lua finalizer cannot invoke a retired runner's hooks");
        Check(ctx.Start(false) && ctx.BootFramework(), "session reboots after finalizer teardown");
    }
    ctx.Shutdown();
    fs::remove_all(root);
    return failures ? 1 : 0;
}
