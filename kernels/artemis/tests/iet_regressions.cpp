// iet_regressions.cpp — .iet line model + linear interpreter + path parity.
//
// Covers the two .iet execution paths: IetRunner (linear interpreter kept for
// synthetic fixtures/CLI script runs) and AsbRunner (the text parsed into the
// control-flow line model used by system/first.iet and scenario scripts). For a
// script without branching both must dispatch the exact same tag sequence.
// Fixtures are generated text only.

#include "config/ini.h"
#include "log/logger.h"
#include "pack/pack_manager.h"
#include "pack/sha1.h"
#include "script/asb_parser.h"
#include "script/iet_interpreter.h"
#include "script/lua_engine.h"
#include "script/preprocess.h"
#include "render/compositor.h"
#include "util/encoding.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int g_failures = 0;
void Check(bool ok, const std::string &what) {
    if (!ok) {
        ++g_failures;
        std::cerr << "FAIL: " << what << "\n";
    }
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

struct Trace {
    std::vector<std::string> lines;
    std::vector<std::string> steps() const {
        std::vector<std::string> out;
        for (const auto &l : lines) {
            const size_t p = l.find("tag[trace]: ");
            if (p == std::string::npos) continue;
            std::string t = l.substr(p + 12);
            const size_t e = t.find(' ');
            if (e != std::string::npos) t = t.substr(0, e);
            out.push_back(t);
        }
        return out;
    }
};

// A script with no control flow: both interpreters must produce this order.
const char *kLinearScript =
    "// synthetic boot script\n"
    "*top\n"
    "[lua]\nlocal x = 1 + 1\n[/lua]\n"
    "[ietOne a=\"1\" b=2]\n"
    "some scenario text line\n"
    "[ietTwo]\n"
    "[stop]\n";

const char *kCommentScript =
    "[&autoinsert target=blankline command=\"[ietUnexpectedBlank]\"]\n"
    "/* synthetic examples must never execute\n"
    "[ietCommentedOut]\n"
    "[&linetag allow=1]\n"
    "[lua]\nerror('commented Lua ran')\n[/lua]\n"
    "\n*/ [ietAfterComment]\n"
    "[ietBeforeInline] /* [ietHiddenInline] */\n"
    "/* [ietHiddenPrefix] */ [ietAfterInline]\n"
    "[ietQuoted value=\"/* literal */\"]\n"
    "[lua]\nassert('/* literal */' == '/' .. '* literal *' .. '/')\n[/lua]\n"
    "[ietAfterLua]\n"
    "[stop]\n";

const char *kMenuQueueScript =
    "[lua]\n"
    "if not _qinit then\n"
    "  _qinit = true\n"
    "  seen = ''\n"
    "  e:setTagFilter(function(e, tag, p)\n"
    "    seen = seen .. tag .. ';'\n"
    "    return 1\n"
    "  end)\n"
    "  function open_menu(e) e:tag{'jump', file='menu.iet', label='top'} end\n"
    "  e:tag{'setonpush', key='65', handler='calllua', ['function']='open_menu'}\n"
    "  e:enqueueTag{'pendingtag'}\n"
    "  e:tag{'@'}\n"
    "end\n"
    "[/lua]\n"
    "[stop]\n";

const char *kMenuQueueMenu =
    "[menuTag]\n"
    "[return]\n";

const char *kTextScript =
    "[lua]\n"
    "text_seen = ''\n"
    "e:setTagFilter(function(e, tag, p)\n"
    "  if tag == 'print' then text_seen = text_seen .. 'print:' .. tostring(p.data) .. '|' end\n"
    "  if tag == '行末' then text_seen = text_seen .. 'lineend|' end\n"
    "  return 1\n"
    "end)\n"
    "[/lua]\n"
    "正文[行末]\n"
    "[stop]\n";

const char *kCallLuaVarScript =
    "[lua]\n"
    "calllua_hits = 0\n"
    "function calllua_target(e) calllua_hits = calllua_hits + 1 end\n"
    "e:tag{'var', name='t.callfn', data='calllua_target'}\n"
    "[/lua]\n"
    "[calllua function=\"$t.callfn\"]\n"
    "[lua]\nassert(calllua_hits == 1)\n[/lua]\n"
    "[stop]\n";

const char *kMacroPriorityScript =
    "[lua]\n"
    "macro_hits = 0\n"
    "tags = tags or {}\n"
    "function tags.autosave(e, p)\n"
    "  if p.allow then return 0 end\n"
    "  return 1\n"
    "end\n"
    "e:setTagFilter(tags)\n"
    "[/lua]\n"
    "[autosave allow=\"1\"]\n"
    "[タイトル]\n"
    "[stop]\n"
    "*autosave\n"
    "[var name=\"t.macro_hit\" data=\"autosave\"]\n"
    "[return]\n"
    "*タイトル\n"
    "[var name=\"t.macro_hit\" data=\"タイトル\"]\n"
    "[return]\n";

const char *kPositionalScript =
    "[lua]\n"
    "e:tag{'var', name='t.filtered', data='resolved-value'}\n"
    "e:setTagFilter(function(e, tag, p)\n"
    "  if tag == 'ietPositional' then\n"
    "    assert(p['0'] == '0' and p['1'] == '37' and p['2'] == 'part one')\n"
    "    assert(p.file == 'demo' and p['3'] == '-2')\n"
    "    assert(p['4'] == '' and p['5'] == 'a=b,c')\n"
    "    assert(p.resolved == 'resolved-value')\n"
    "    e:tag{'ietParamsVerified'}\n"
    "  end\n"
    "  return 0\n"
    "end)\n[/lua]\n"
    "[ietPositional 0 37 \"part one\" file=\"demo\" -2 \"\" \"a=b,c\" resolved=\"$t.filtered\"]\n"
    "[stop]\n";

std::vector<std::string> OnlyIetSteps(const std::vector<std::string> &steps) {
    std::vector<std::string> out;
    for (const auto &s : steps)
        if (s.rfind("iet", 0) == 0) out.push_back(s);
    return out;
}

} // namespace

int main() {
    const fs::path dir = fs::temp_directory_path() /
                         ("artc_iet_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::remove_all(dir);
    fs::create_directories(dir);
    const std::string pack_path = (dir / "root.pfs").string();
    {
        std::string sjis_iet, sjis_inc;
        Check(artc::Utf8ToShiftJis(
                  "[lua]\n"
                  "e:include('sjis_inc.lua')\n"
                  "assert(sjis_inc_value == '日本語インクルード')\n"
                  "assert(sjis_inc_fn() == '関数')\n"
                  "sjis_iet_value = '日本語シーン'\n"
                  "e:tag{'var', name='t.sjis_iet', data=sjis_iet_value}\n"
                  "[/lua]\n"
                  "[stop]\n",
                  sjis_iet), "encode sjis iet fixture");
        Check(artc::Utf8ToShiftJis(
                  "sjis_inc_value = '日本語インクルード'\n"
                  "function sjis_inc_fn() return '関数' end\n",
                  sjis_inc), "encode sjis lua include fixture");
        std::vector<uint8_t> bytes = BuildPack({
            {"system.ini", "[ANDROID]\nWIDTH=1280\nHEIGHT=720\n"},
            {"sjis.iet", sjis_iet},
            {"sjis_inc.lua", sjis_inc},
            {"system/first.iet", kLinearScript},
            {"linear.iet", kLinearScript},
            {"comments.iet", kCommentScript},
            {"positional.iet", kPositionalScript},
            {"callluavar.iet", kCallLuaVarScript},
            {"text.iet", kTextScript},
            {"macropriority.iet", kMacroPriorityScript},
            {"main.iet", kMenuQueueScript},
            {"menu.iet", kMenuQueueMenu},
        });
        std::ofstream out(pack_path, std::ios::binary | std::ios::trunc);
        out.write(reinterpret_cast<const char *>(bytes.data()), (std::streamsize)bytes.size());
    }

    artc::PackManager packs;
    Check(packs.OpenChain(pack_path, {}), "open synthetic pack");
    artc::Ini ini;
    std::vector<uint8_t> ini_bytes;
    if (packs.Read("system.ini", ini_bytes))
        ini.Parse(std::string(ini_bytes.begin(), ini_bytes.end()));

    // ---- 1) .iet line model -------------------------------------------------
    {
        artc::AsbScript indented;
        Check(artc::ParseIetScript(
                  "  [lua]\n    indented_value = 1\n  [/lua]\n  [ietIndented]\n",
                  &indented) && indented.lines.size() == 2 &&
                  indented.lines[0].command == "\x02LUA" &&
                  indented.lines[1].command == "ietIndented",
              "indented .iet control lines stay tags");
    }
    {
        artc::AsbScript script;
        Check(artc::ParseIetScript(artc::PreprocessScript(kLinearScript), &script),
              "parse synthetic .iet");
        bool has_top = false, has_lua = false, has_one = false, has_two = false;
        bool attrs_ok = false, text_ok = false;
        for (const auto &ln : script.lines) {
            if (ln.is_label && ln.command == "top") has_top = true;
            if (ln.command == "\x02LUA") has_lua = true;
            if (ln.command == "ietOne") {
                has_one = true;
                std::string a, b;
                for (const auto &kv : ln.attrs) {
                    if (kv.first == "a") a = kv.second;
                    if (kv.first == "b") b = kv.second;
                }
                attrs_ok = a == "1" && b == "2";
            }
            if (ln.command == "ietTwo") has_two = true;
            if (ln.command == "\x01TEXT") {
                for (const auto &kv : ln.attrs)
                    if (kv.first == "text" && kv.second == "some scenario text line")
                        text_ok = true;
            }
        }
        Check(has_top, "label recorded");
        Check(has_lua, "[lua] chunk becomes a LUA command line");
        Check(has_one && has_two, "bracket tags parsed");
        Check(attrs_ok, "quoted and bare attributes decoded");
        Check(text_ok, "plain text lines preserved");
        bool found_label = false;
        for (const auto &kv : script.labels)
            if (kv.first == "top") found_label = true;
        Check(found_label, "label index built");
    }

    // Multi-line bracket tags and spaced `key = "value"` attributes: real
    // msg.iet resources lay [font ...] out across physical lines.
    {
        artc::AsbScript typed;
        Check(artc::ParseIetScript(
                  "[font\n  face = \"font.ttf\"\n  left   = \"230\"\n  size=26\n]\n",
                  &typed) && typed.lines.size() == 1 &&
                  typed.lines[0].command == "font" &&
                  typed.lines[0].attrs.size() == 3,
              "multi-line bracket tag with spaced attributes");
        std::string face, left, size;
        if (typed.lines.size() == 1)
            for (const auto &kv : typed.lines[0].attrs) {
                if (kv.first == "face") face = kv.second;
                if (kv.first == "left") left = kv.second;
                if (kv.first == "size") size = kv.second;
            }
        Check(face == "font.ttf" && left == "230" && size == "26",
              "multi-line tag attributes decoded");
    }
    // Real system/ui.iet contains the legacy typo `name="t.menu data="0"`
    // (missing closing quote after t.menu). It must still parse as the var tag
    // with t.menu=0 rather than becoming a raw scenario TEXT line.
    {
        artc::AsbScript malformed;
        Check(artc::ParseIetScript("[var name=\"t.menu data=\"0\"]\n", &malformed) &&
                  malformed.lines.size() == 1 &&
                  malformed.lines[0].command == "var",
              "malformed quoted attributes stay a bracket tag");
        std::string name, data;
        if (malformed.lines.size() == 1)
            for (const auto &kv : malformed.lines[0].attrs) {
                if (kv.first == "name") name = kv.second;
                if (kv.first == "data") data = kv.second;
            }
        Check(name == "t.menu" && data == "0",
              "malformed quoted attributes recover name and data");
    }
    // Trailing inline tags appended by &autoinsert ([行末]) split from the text.
    {
        artc::AsbScript split;
        Check(artc::ParseIetScript("正文[行末]\n", &split) &&
                  split.lines.size() == 2 &&
                  split.lines[0].command == "\x01TEXT" &&
                  split.lines[0].attrs.size() == 1 &&
                  split.lines[0].attrs[0].second == "正文" &&
                  split.lines[1].command == "行末",
              "trailing inline lineend tag splits from scenario text");
    }

    // ---- 1b) CP932 trail bytes never split bracket syntax ------------------
    // CP932 double-byte characters can carry ASCII punctuation as their trail
    // byte (ー = 0x81 0x5B '['; ゾ = 0x83 0x5D ']'). Brackets inside these
    // pairs are ordinary text, not tag delimiters.
    {
        std::string raw;
        Check(artc::Utf8ToShiftJis(
                  "[name セイントフェアリー fem_fai_00003]\n"
                  "[終端 time=\"1000\"]\n",
                  raw), "encode CP932 bracket fixture");
        std::string term, name;
        Check(artc::Utf8ToShiftJis("終端", term) && artc::Utf8ToShiftJis("セイントフェアリー", name),
              "encode CP932 reference tokens");
        artc::AsbScript parsed;
        Check(artc::ParseIetScript(artc::PreprocessScript(raw), &parsed) &&
                  parsed.lines.size() == 2,
              "CP932 tag lines stay tags");
        if (parsed.lines.size() == 2) {
            Check(parsed.lines[0].command == "name" && parsed.lines[0].attrs.size() == 2 &&
                      parsed.lines[0].attrs[0].second == name &&
                      parsed.lines[1].command == term && parsed.lines[1].command != "\x01TEXT",
                  "CP932 trail '[' inside tag name and attrs does not become text");
        }
    }
    {
        // A scenario text line ending in a CP932 character whose trail byte is
        // ']' must still get the auto-inserted lineend tag.
        std::string raw, lineend;
        Check(artc::Utf8ToShiftJis(
                  "[&autoinsert target=\"lineend\" command=\"[行末]\"]\nゾ\n", raw),
              "encode CP932 autoinsert fixture");
        Check(artc::Utf8ToShiftJis("行末", lineend), "encode CP932 lineend token");
        const std::string out = artc::PreprocessScript(raw);
        Check(out.size() >= lineend.size() + 3 &&
                  out.compare(out.size() - lineend.size() - 2, lineend.size(), lineend) == 0,
              "line ending with CP932 trail ']' still appends lineend");
    }

    // ---- 2) linear path (IetRunner) ----------------------------------------
    std::vector<std::string> linear_steps;
    {
        Trace trace;
        artc::SetLogSink([&trace](int, const std::string &m) { trace.lines.push_back(m); });
        artc::LuaEngine lua;
        Check(lua.Init(&packs, ini, "android", 1280, 720), "lua init (linear)");
        artc::IetRunner iet(&packs, &lua);
        Check(iet.Run("system/first.iet"), "linear run");
        Check(iet.Stopped(), "linear run honours [stop]");
        artc::SetLogSink(nullptr);
        linear_steps = OnlyIetSteps(trace.steps());
        const std::vector<std::string> want{"ietOne", "ietTwo"};
        Check(linear_steps == want, "linear path dispatches tags in order");
    }

    // ---- 3) control-flow path (AsbRunner) on the same script ---------------
    {
        Trace trace;
        artc::SetLogSink([&trace](int, const std::string &m) { trace.lines.push_back(m); });
        artc::LuaEngine lua;
        Check(lua.Init(&packs, ini, "android", 1280, 720), "lua init (asb path)");
        artc::AsbRunner runner;
        runner.SetPackSource(&packs);
        Check(runner.Jump("linear.iet", "top"), "jump to the linear script");
        for (int i = 0; i < 200 && runner.Loaded() && !runner.Halted(); ++i)
            runner.ExecuteLine(lua);
        artc::SetLogSink(nullptr);
        const auto asb_steps = OnlyIetSteps(trace.steps());
        Check(asb_steps == linear_steps,
              "both .iet paths dispatch the same tag sequence");
    }

    // ---- 4) comments precede directives/segments, preserving source lines --
    {
        const std::string input = kCommentScript;
        const std::string output = artc::PreprocessScript(input);
        Check(std::count(input.begin(), input.end(), '\n') ==
                  std::count(output.begin(), output.end(), '\n'),
              "block comments preserve physical source line numbers");
        Check(artc::PreprocessScript("before/* inline */ after\n/* one */[ietKept]/* two */") ==
                  "before after\n[ietKept]",
              "inline comments preserve surrounding text and tags");
        Check(artc::PreprocessScript("[ietOne]/* [ietHidden] */[ietTwo]") ==
                  "[ietOne][ietTwo]",
              "comments between bracket groups are removed before segmentation");
        Check(artc::PreprocessScript("// /* ignored\n; /* ignored\n*label\n[ietKept]") ==
                  "// /* ignored\n; /* ignored\n*label\n[ietKept]",
              "line comments cannot open a block comment");
        Check(artc::PreprocessScript("[ietKept]\n/* unfinished\n[ietHidden]") ==
                  "[ietKept]\n\n",
              "unterminated comments stay inactive through end of file");
        Check(artc::PreprocessScript("[ietNextFile]") == "[ietNextFile]",
              "comment state is local to each script");
        Check(artc::PreprocessScript("/* [&linetag allow=1] */\nplain text") ==
                  "\nplain text", "commented directives cannot change preprocessing");
        const std::string quoted = "[ietQuoted value=\"/* literal */\"]";
        Check(artc::PreprocessScript(quoted) == quoted,
              "block delimiters in quoted attributes are literal");
        const std::string lua = "[lua]\nlocal s = '/* literal */'\n[/lua]";
        Check(artc::PreprocessScript(lua) == lua,
              "Lua blocks pass through byte for byte");
    }

    // ---- 5) both execution paths ignore tags and Lua inside comments ------
    for (bool linear : {true, false}) {
        Trace trace;
        artc::SetLogSink([&trace](int, const std::string &m) { trace.lines.push_back(m); });
        artc::LuaEngine lua;
        Check(lua.Init(&packs, ini, "android", 1280, 720), "lua init (comments)");
        if (linear) {
            artc::IetRunner iet(&packs, &lua);
            Check(iet.Run("comments.iet"), "linear comment fixture");
        } else {
            artc::AsbRunner runner;
            runner.SetPackSource(&packs);
            runner.SetLuaEngine(&lua);
            Check(runner.Jump("comments.iet", ""), "load comment fixture");
            for (int i = 0; i < 200 && runner.Loaded() && !runner.Halted(); ++i)
                runner.ExecuteLine(lua);
        }
        artc::SetLogSink(nullptr);
        Check(OnlyIetSteps(trace.steps()) == std::vector<std::string>{
                  "ietAfterComment", "ietBeforeInline", "ietAfterInline",
                  "ietQuoted", "ietAfterLua"},
              linear ? "linear path ignores commented tags" : "asb path ignores commented tags");
        for (const auto &line : trace.lines) {
            Check(line.find("commented Lua ran") == std::string::npos,
                  "commented Lua is not evaluated, including at load time");
            Check(line.find("assertion failed") == std::string::npos,
                  "Lua string content is unchanged");
        }
    }

    // ---- 6) unnamed tag parameters reach Lua as zero-based string keys ----
    for (bool linear : {true, false}) {
        Trace trace;
        artc::SetLogSink([&trace](int, const std::string &m) { trace.lines.push_back(m); });
        artc::LuaEngine lua;
        Check(lua.Init(&packs, ini, "android", 1280, 720), "lua init (positional)");
        if (linear) {
            artc::IetRunner iet(&packs, &lua);
            Check(iet.Run("positional.iet"), "linear positional fixture");
        } else {
            artc::AsbRunner runner;
            runner.SetPackSource(&packs);
            Check(runner.Jump("positional.iet", ""), "load positional fixture");
            for (int i = 0; i < 200 && runner.Loaded() && !runner.Halted(); ++i)
                runner.ExecuteLine(lua);
        }
        artc::SetLogSink(nullptr);
        Check(OnlyIetSteps(trace.steps()) ==
                  std::vector<std::string>{"ietParamsVerified", "ietPositional"},
              linear ? "linear path preserves positional parameters" :
                       "asb path preserves positional parameters");
    }

    // ---- 6b) calllua function names resolve $variables on both paths -------
    for (bool linear : {true, false}) {
        artc::LuaEngine lua;
        Check(lua.Init(&packs, ini, "android", 1280, 720), "lua init (dynamic calllua)");
        if (linear) {
            artc::IetRunner iet(&packs, &lua);
            Check(iet.Run("callluavar.iet"), "linear dynamic calllua fixture");
        } else {
            artc::AsbRunner runner;
            runner.SetPackSource(&packs);
            runner.SetLuaEngine(&lua);
            Check(runner.Jump("callluavar.iet", ""), "load dynamic calllua fixture");
            for (int i = 0; i < 200 && runner.Loaded() && !runner.Halted(); ++i)
                runner.ExecuteLine(lua);
        }
        Check(lua.DoString("assert(calllua_hits == 1)", "dynamic calllua"),
              linear ? "linear calllua resolves function=\"$variable\""
                     : "asb calllua resolves function=\"$variable\"");
    }

    // ---- 7) raw scenario text dispatches as print with trailing tags --------
    {
        Trace trace;
        artc::SetLogSink([&trace](int, const std::string &m) { trace.lines.push_back(m); });
        artc::LuaEngine lua;
        Check(lua.Init(&packs, ini, "android", 1280, 720), "lua init (scenario text)");
        artc::AsbRunner runner;
        runner.SetPackSource(&packs);
        runner.SetLuaEngine(&lua);
        Check(runner.Jump("text.iet", ""), "load scenario text fixture");
        for (int i = 0; i < 50 && runner.Loaded() && !runner.Halted(); ++i)
            runner.ExecuteLine(lua);
        artc::SetLogSink(nullptr);
        Check(lua.DoString("assert(text_seen == 'print:正文|lineend|')",
                           "scenario text dispatch"),
              "raw text line becomes print data without the lineend tag");
    }

    // ---- 7a) CP932/Shift_JIS sources run raw with no system.ini CHARSET ----
    // akunoonnakanbu ships CP932 .iet and .lua files with no CHARSET key.
    // Script sources must stay byte-exact (decoding them to UTF-8 breaks
    // Lua literals when a CP932 trail byte is 0x5C); e:include and script
    // literals run as written. Display text is converted later at print.
    for (bool linear : {true, false}) {
        artc::LuaEngine lua;
        Check(lua.Init(&packs, ini, "android", 1280, 720), "lua init (sjis raw)");
        if (linear) {
            artc::IetRunner iet(&packs, &lua);
            Check(iet.Run("sjis.iet"), "linear CP932 script fixture");
        } else {
            artc::AsbRunner runner;
            runner.SetPackSource(&packs);
            runner.SetLuaEngine(&lua);
            Check(runner.Jump("sjis.iet", ""), "load CP932 script fixture");
            for (int i = 0; i < 60 && runner.Loaded() && !runner.Halted(); ++i)
                runner.ExecuteLine(lua);
            Check(runner.Halted(), "CP932 fixture reaches [stop]");
        }
        // Script-level values stay CP932 bytes (byte-consistent with Lua
        // string comparisons); only display text is normalized at print.
        Check(lua.DoString("assert(e:var('t.sjis_iet') == sjis_iet_value)",
                           "sjis iet string"),
              linear ? "linear path keeps CP932 sources untouched and runnable"
                     : "asb path keeps CP932 sources untouched and runnable");
    }

    // ---- 7b) framework tag handlers win over same-named macros ------------
    {
        artc::LuaEngine lua;
        Check(lua.Init(&packs, ini, "android", 1280, 720), "lua init (macro priority)");
        artc::AsbRunner runner;
        runner.SetPackSource(&packs);
        runner.SetLuaEngine(&lua);
        Check(runner.Jump("macropriority.iet", ""), "load macro priority fixture");
        for (int i = 0; i < 60 && runner.Loaded() && !runner.Halted(); ++i)
            runner.ExecuteLine(lua);
        Check(runner.Halted(), "macro priority fixture reaches [stop]");
        Check(lua.DoString("assert(e:var('t.macro_hit') == 'タイトル')",
                           "macro priority hit"),
              "framework tags.autosave wins over the same-named macro label");
    }

    // ---- 8) event jump freezes caller click-wait queue --------------------
    {
        artc::Compositor comp;
        artc::LuaEngine lua;
        Check(lua.Init(&packs, ini, "android", 1280, 720, &comp), "lua init (menu queue)");
        artc::AsbRunner runner;
        runner.SetPackSource(&packs);
        runner.SetLuaEngine(&lua);
        lua.SetScriptRunner(&runner);
        lua.SetJumpHandler([&](const std::string &file, const std::string &label) {
            runner.Jump(file, label);
        });
        lua.SetCallHandler([&](const std::string &file, const std::string &label) {
            runner.Call(file, label);
        });
        Check(runner.Jump("main.iet", ""), "load main menu-queue fixture");
        Check(lua.IsWaiting(), "scenario click wait starts");
        Check(lua.HasQueuedTag() && lua.QueuedTagName() == "pendingtag",
              "scenario pending tag queued");
        lua.PushKeyDown(65);
        lua.RunEnterFrame();
        lua.PushKeyUp(65);
        Check(runner.CurrentFile() == "menu.iet", "event jump enters menu script");
        Check(!lua.IsWaiting(), "caller wait suspended while menu runs");
        Check(!lua.HasQueuedTag(),
              "caller pending tag frozen while menu script runs");
        for (int i = 0; i < 6 && runner.Loaded() && !runner.Halted(); ++i)
            runner.ExecuteLine(lua);
        Check(runner.CurrentFile() == "main.iet", "menu return restores caller");
        Check(lua.IsWaiting(), "menu return restores caller click wait");
        Check(lua.HasQueuedTag() && lua.QueuedTagName() == "pendingtag",
              "menu return restores caller pending tag");
        Check(lua.DoString("assert(seen == 'menuTag;', 'seen='..tostring(seen))", "menu queue seen"),
              "caller pending tag did not run during menu");
    }

    fs::remove_all(dir);
    if (g_failures) {
        std::cerr << g_failures << " iet regression failure(s)\n";
        return 1;
    }
    std::cout << "iet regressions passed\n";
    return 0;
}
