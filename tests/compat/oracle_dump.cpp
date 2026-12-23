// Headless SciTE++ differential oracle snapshot generator.
// Emits normalized key=value *.golden files matching tests/compat/oracle/oracle_probe.lua
// strictly through the pure-C ABI (editor_api.h).
//
// Usage:
//   scite_oracle_dump <scite_src_props_dir> <repo_root> <out_dir>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <unistd.h>
#include <utility>
#include <vector>

#include "editor_api.h"

namespace fs = std::filesystem;

namespace {

// Standard Scintilla message IDs (from scintilla/include/Scintilla.h).
constexpr uint32_t kSciGetLength = 2006;
constexpr uint32_t kSciGetCurrentPos = 2008;
constexpr uint32_t kSciGetStyleAt = 2010;
constexpr uint32_t kSciGotoPos = 2025;
constexpr uint32_t kSciMarkerAdd = 2043;
constexpr uint32_t kSciMarkerGet = 2046;
constexpr uint32_t kSciGetLineEndPosition = 2136;
constexpr uint32_t kSciGetSelectionStart = 2143;
constexpr uint32_t kSciGetSelectionEnd = 2145;
constexpr uint32_t kSciGetLineCount = 2154;
constexpr uint32_t kSciSetSel = 2160;
constexpr uint32_t kSciPositionFromLine = 2167;
constexpr uint32_t kSciSetText = 2181;
constexpr uint32_t kSciGetText = 2182;
constexpr uint32_t kSciGetFoldLevel = 2223;
constexpr uint32_t kSciGetFoldExpanded = 2230;
constexpr uint32_t kSciToggleFold = 2231;
constexpr uint32_t kSciColourise = 4003;
constexpr uint32_t kSciGetLexerLanguage = 4012;

constexpr intptr_t kBookmarkMask = (1 << 1);
constexpr intptr_t kFoldLevelBase = 0x400;
constexpr intptr_t kFoldLevelHeaderFlag = 0x2000;
constexpr intptr_t kFoldLevelNumberMask = 0x0FFF;

using KVList = std::vector<std::pair<std::string, std::string>>;

void die(const std::string &msg) {
  std::cerr << "FAIL [scite_oracle_dump]: " << msg << "\n";
  std::exit(1);
}

void must_ok(SciteStatus st, const char *what) {
  if (st != SCITE_OK) {
    die(std::string(what) + " failed with status " +
        std::to_string(static_cast<int>(st)));
  }
}

struct ScopedTempDir {
  fs::path root;
  explicit ScopedTempDir(const std::string &prefix) {
    static uint64_t counter = 0;
    root = fs::temp_directory_path() /
           (prefix + "-" + std::to_string(static_cast<long>(::getpid())) +
            "-" + std::to_string(++counter));
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root, ec);
  }
  ~ScopedTempDir() {
    std::error_code ec;
    fs::remove_all(root, ec);
  }
};

void write_file(const fs::path &path, const std::string &content) {
  fs::create_directories(path.parent_path());
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) {
    die("failed to write file: " + path.string());
  }
  out << content;
}

std::string read_file(const fs::path &path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

void write_golden(const fs::path &out_dir, const std::string &rel,
                  const std::string &header, const KVList &kv) {
  std::ostringstream out;
  out << "# " << header << "\n";
  for (const auto &[k, v] : kv) {
    out << k << "=" << v << "\n";
  }
  write_file(out_dir / rel, out.str());
}

SciteHostConfig make_config(const char *default_home, const char *user_home) {
  SciteHostConfig cfg{};
  cfg.abi_version = SCITE_HOST_ABI_VERSION;
  cfg.struct_size = sizeof(SciteHostConfig);
  cfg.default_home_utf8 = default_home;
  cfg.user_home_utf8 = user_home;
  return cfg;
}

std::string get_prop(SciteHost *host, const char *key) {
  size_t needed = 0;
  if (scite_host_get_property(host, key, nullptr, 0, &needed) != SCITE_OK ||
      needed == 0) {
    return {};
  }
  std::string buf(needed, '\0');
  if (scite_host_get_property(host, key, buf.data(), buf.size(), &needed) !=
      SCITE_OK) {
    return {};
  }
  if (!buf.empty() && buf.back() == '\0') {
    buf.pop_back();
  }
  return buf;
}

intptr_t send_msg(SciteHost *host, ScitePane pane, uint32_t msg,
                  uintptr_t wp = 0, intptr_t lp = 0) {
  intptr_t res = 0;
  must_ok(scite_host_send_message(host, pane, msg, wp, lp, &res),
          "scite_host_send_message");
  return res;
}

std::string get_pane_text(SciteHost *host, ScitePane pane) {
  const intptr_t len = send_msg(host, pane, kSciGetLength);
  if (len <= 0) {
    return {};
  }
  std::string buf(static_cast<size_t>(len) + 1, '\0');
  send_msg(host, pane, kSciGetText, static_cast<uintptr_t>(buf.size()),
           reinterpret_cast<intptr_t>(buf.data()));
  buf.resize(static_cast<size_t>(len));
  return buf;
}

std::string get_lexer_language(SciteHost *host) {
  const intptr_t len = send_msg(host, SCITE_PANE_EDITOR, kSciGetLexerLanguage);
  if (len <= 0) {
    return {};
  }
  std::string buf(static_cast<size_t>(len) + 1, '\0');
  const intptr_t got =
      send_msg(host, SCITE_PANE_EDITOR, kSciGetLexerLanguage, 0,
               reinterpret_cast<intptr_t>(buf.data()));
  buf.resize(got > 0 ? static_cast<size_t>(got) : 0);
  return buf;
}

bool has_word(const std::string &haystack, const std::string &needle) {
  std::istringstream iss(haystack);
  std::string tok;
  while (iss >> tok) {
    if (tok == needle) {
      return true;
    }
  }
  return false;
}

void dump_properties(const char *scite_props_dir, const fs::path &out_dir,
                     const fs::path &tmp_root) {
  const fs::path user_home = tmp_root / "home_props";
  write_file(user_home / "SciTEUser.properties",
             "oracle.base=from-user\n"
             "oracle.override=user-value\n"
             "oracle.expanded=hello-$(oracle.base)\n"
             "oracle.user_only=yes-user\n");

  const std::string u = user_home.string();
  SciteHostConfig cfg = make_config(scite_props_dir, u.c_str());
  SciteHost *host = nullptr;
  must_ok(scite_host_create(&cfg, &host), "scite_host_create(properties)");

  const std::string excludes = get_prop(host, "imports.exclude");
  const std::string js_pats = get_prop(host, "file.patterns.js");

  KVList kv = {
      {"buffers", get_prop(host, "buffers")},
      {"tabsize", get_prop(host, "tabsize")},
      {"indent.size", get_prop(host, "indent.size")},
      {"use.tabs", get_prop(host, "use.tabs")},
      {"fold", get_prop(host, "fold")},
      {"indent.automatic", get_prop(host, "indent.automatic")},
      {"file.size.large", get_prop(host, "file.size.large")},
      {"file.size.no.styles", get_prop(host, "file.size.no.styles")},
      {"file.patterns.js.has_ts",
       js_pats.find("*.ts") != std::string::npos ? "1" : "0"},
      {"lexer.*.ts", get_prop(host, "lexer.*.ts")},
      {"imports.exclude.has_rust", has_word(excludes, "rust") ? "1" : "0"},
      {"oracle.base", get_prop(host, "oracle.base")},
      {"oracle.override", get_prop(host, "oracle.override")},
      {"oracle.expanded", get_prop(host, "oracle.expanded")},
      {"oracle.user_only", get_prop(host, "oracle.user_only")},
      // Platform-default divergence probes (allowlisted EXC-004 / EXC-005).
      {"background.open.size", get_prop(host, "background.open.size")},
      {"background.save.size", get_prop(host, "background.save.size")},
      {"session.bookmarks", get_prop(host, "session.bookmarks")},
      {"session.folds", get_prop(host, "session.folds")},
      {"properties.local.enable", get_prop(host, "properties.local.enable")},
  };

  write_golden(out_dir, "properties.golden",
               "SciTE++ Compatibility Suite normalized properties golden", kv);
  scite_host_destroy(host);
}

struct Probe {
  const char *role;
  const char *needle;
};

struct LanguageSpec {
  const char *id;
  const char *filename;
  const char *exc_tag;
  bool requires_user_override;
  std::vector<Probe> probes;
};

const std::vector<LanguageSpec> &language_matrix() {
  static const std::vector<LanguageSpec> kMatrix = {
      {"c",
       "sample.c",
       "",
       false,
       {{"comment_block", "/* block note */"},
        {"comment_line", "// line note"},
        {"keyword", "int "},
        {"string", "\"hello\""},
        {"number", "42"}}},
      {"cpp",
       "sample.cpp",
       "",
       false,
       {{"comment", "// note"},
        {"keyword", "int "},
        {"string", "\"hi\""},
        {"number", "42"}}},
      {"python",
       "sample.py",
       "",
       false,
       {{"comment", "# note"},
        {"keyword", "def "},
        {"number", "42"},
        {"string", "\"hi\""}}},
      {"javascript",
       "sample.js",
       "",
       false,
       {{"comment", "// note"},
        {"keyword", "function "},
        {"string", "\"hi\""},
        {"number", "42"}}},
      {"typescript",
       "sample.ts",
       "",
       false,
       {{"comment", "// note"},
        {"keyword", "function "},
        {"string", "\"hi\""},
        {"number", "42"}}},
      {"rust",
       "sample.rs",
       "EXC-004",
       true,
       {{"comment", "// note"},
        {"keyword", "fn "},
        {"number", "42"},
        {"string", "\"hi\""}}},
      {"go",
       "sample.go",
       "",
       false,
       {{"comment", "// note"},
        {"keyword", "func "},
        {"string", "\"hi\""},
        {"number", "42"}}},
      {"java",
       "sample.java",
       "",
       false,
       {{"comment", "// note"},
        {"keyword", "public "},
        {"string", "\"hi\""},
        {"number", "42"}}},
      {"csharp",
       "sample.cs",
       "",
       false,
       {{"comment", "// note"},
        {"keyword", "public "},
        {"string", "\"hi\""},
        {"number", "42"}}},
      {"html",
       "sample.html",
       "",
       false,
       {{"comment", "<!-- note -->"},
        {"tag", "html"},
        {"attribute", "class"},
        {"string", "\"lead\""},
        {"number", "42"}}},
      {"css",
       "sample.css",
       "",
       false,
       {{"comment", "/* note */"},
        {"tag", "body"},
        {"property", "content"},
        {"string", "\"hi\""},
        {"value", "42px"}}},
      {"json",
       "sample.json",
       "",
       false,
       {{"property", "\"name\""},
        {"string", "\"scite\""},
        {"number", "42"},
        {"keyword", "true"}}},
      {"yaml",
       "sample.yaml",
       "",
       false,
       {{"comment", "# note"},
        {"identifier", "service"},
        {"text", "\"scite\""},
        {"number", "42"},
        {"keyword", "true"}}},
      {"markdown",
       "sample.md",
       "",
       false,
       {{"heading", "# Title"},
        {"strong", "**bold**"},
        {"code", "`code`"},
        {"ulist", "- item one"}}},
      {"sql",
       "sample.sql",
       "",
       false,
       {{"comment", "-- note"},
        {"keyword", "SELECT"},
        {"string", "'hi'"},
        {"number", "42"}}},
      {"bash",
       "sample.sh",
       "",
       false,
       {{"comment", "# note"},
        {"keyword", "if "},
        {"string", "\"hi\""},
        {"number", "42"}}},
      {"plain",
       "sample.txt",
       "",
       false,
       {{"text", "plain line one"},
        {"number_literal", "42"},
        {"string_literal", "\"hi\""}}},
  };
  return kMatrix;
}

void dump_languages(const char *scite_props_dir, const fs::path &fixtures_dir,
                    const fs::path &out_dir, const fs::path &tmp_root) {
  const fs::path default_home = tmp_root / "home_langs";
  const fs::path rust_home = tmp_root / "home_rust";
  fs::create_directories(default_home);
  write_file(rust_home / "SciTEUser.properties", "imports.exclude=\n");

  const std::string def_s = default_home.string();
  const std::string rust_s = rust_home.string();

  for (const auto &spec : language_matrix()) {
    const fs::path fixture_path = fixtures_dir / spec.filename;
    const std::string src = read_file(fixture_path);
    if (src.empty()) {
      die("missing fixture: " + fixture_path.string());
    }
    const char *usr = spec.requires_user_override ? rust_s.c_str() : def_s.c_str();
    SciteHostConfig cfg = make_config(scite_props_dir, usr);
    SciteHost *host = nullptr;
    must_ok(scite_host_create(&cfg, &host), "scite_host_create(lang)");
    must_ok(scite_host_open_path(host, fixture_path.string().c_str()),
            "scite_host_open_path(lang)");

    send_msg(host, SCITE_PANE_EDITOR, kSciColourise, 0, -1);
    KVList kv = {
        {"id", spec.id},
        {"file", spec.filename},
        {"lexer", get_lexer_language(host)},
        {"exception", spec.exc_tag},
    };
    for (const auto &probe : spec.probes) {
      const size_t pos = src.find(probe.needle);
      const intptr_t style =
          pos == std::string::npos
              ? -1
              : send_msg(host, SCITE_PANE_EDITOR, kSciGetStyleAt, pos, 0);
      kv.emplace_back(std::string("probe.") + probe.role, std::to_string(style));
    }

    const intptr_t line_count = send_msg(host, SCITE_PANE_EDITOR, kSciGetLineCount);
    const intptr_t doc_len = send_msg(host, SCITE_PANE_EDITOR, kSciGetLength);
    for (intptr_t line = 0; line < line_count; ++line) {
      const intptr_t line_start = send_msg(
          host, SCITE_PANE_EDITOR, kSciPositionFromLine,
          static_cast<uintptr_t>(line), 0);
      const intptr_t line_end = send_msg(
          host, SCITE_PANE_EDITOR, kSciGetLineEndPosition,
          static_cast<uintptr_t>(line), 0);
      if (line == line_count - 1 && line_start == doc_len) {
        continue;
      }
      const intptr_t raw_level = send_msg(
          host, SCITE_PANE_EDITOR, kSciGetFoldLevel,
          static_cast<uintptr_t>(line), 0);
      const intptr_t depth =
          (raw_level & kFoldLevelNumberMask) - kFoldLevelBase;
      const bool is_header = (raw_level & kFoldLevelHeaderFlag) != 0;
      kv.emplace_back("fold." + std::to_string(line),
                      std::to_string(depth) + ":" + (is_header ? "H" : "-"));

      std::ostringstream runs;
      intptr_t cur = line_start;
      bool first = true;
      while (cur < line_end) {
        const intptr_t st = send_msg(host, SCITE_PANE_EDITOR, kSciGetStyleAt,
                                     static_cast<uintptr_t>(cur), 0);
        intptr_t fin = cur + 1;
        while (fin < line_end &&
               send_msg(host, SCITE_PANE_EDITOR, kSciGetStyleAt,
                        static_cast<uintptr_t>(fin), 0) == st) {
          ++fin;
        }
        if (!first) {
          runs << ",";
        }
        first = false;
        runs << (cur - line_start) << "-" << (fin - line_start) << ":" << st;
        cur = fin;
      }
      kv.emplace_back("runs." + std::to_string(line), runs.str());
    }

    write_golden(out_dir, std::string("languages/") + spec.id + ".golden",
                 std::string("SciTE++ Compatibility Suite normalized language golden (") +
                     spec.id + ")",
                 kv);
    scite_host_destroy(host);
  }
}

std::string run_find_span(SciteHost *host, const SciteFindParams &params,
                          intptr_t start_pos) {
  send_msg(host, SCITE_PANE_EDITOR, kSciSetSel,
           static_cast<uintptr_t>(start_pos), start_pos);
  bool found = false;
  must_ok(scite_host_find_text(host, &params, &found), "scite_host_find_text");
  if (!found) {
    return "none";
  }
  const intptr_t s = send_msg(host, SCITE_PANE_EDITOR, kSciGetSelectionStart);
  const intptr_t e = send_msg(host, SCITE_PANE_EDITOR, kSciGetSelectionEnd);
  return std::to_string(s) + "-" + std::to_string(e);
}

void dump_find_replace(const char *scite_props_dir, const fs::path &out_dir,
                       const fs::path &tmp_root) {
  const fs::path user_home = tmp_root / "find_replace_home";
  fs::create_directories(user_home);
  SciteHostConfig cfg = make_config(scite_props_dir, user_home.c_str());
  SciteHost *host = nullptr;
  must_ok(scite_host_create(&cfg, &host), "scite_host_create(find_replace)");

  const std::string doc =
      "Alpha scatter cat caterpillar alpha\nitem123 a\tb end\n";
  send_msg(host, SCITE_PANE_EDITOR, kSciSetText, 0,
           reinterpret_cast<intptr_t>(doc.c_str()));

  SciteFindParams p{};
  KVList kv;

  p = {};
  p.find_text = "alpha";
  kv.emplace_back("find.ci", run_find_span(host, p, 0));

  p.match_case = true;
  kv.emplace_back("find.cs", run_find_span(host, p, 0));

  p = {};
  p.find_text = "cat";
  p.whole_word = true;
  kv.emplace_back("find.whole_word", run_find_span(host, p, 0));

  p = {};
  p.find_text = "cat";
  p.word_start = true;
  kv.emplace_back("find.word_start_1", run_find_span(host, p, 0));
  kv.emplace_back("find.word_start_2", run_find_span(host, p, 18));

  p = {};
  p.find_text = "item[0-9]+";
  p.reg_exp = true;
  kv.emplace_back("find.regex", run_find_span(host, p, 0));

  p = {};
  p.find_text = "a\\tb";
  p.transform_backslash = true;
  kv.emplace_back("find.tab_escape", run_find_span(host, p, 0));

  p = {};
  p.find_text = "definitely-absent-token";
  kv.emplace_back("find.absent", run_find_span(host, p, 0));

  // Whole-word replace-all
  const std::string ww_doc = "cat scatter CAT cat";
  send_msg(host, SCITE_PANE_EDITOR, kSciSetText, 0,
           reinterpret_cast<intptr_t>(ww_doc.c_str()));
  send_msg(host, SCITE_PANE_EDITOR, kSciSetSel, 0, 0);
  int32_t count = 0;
  p = {};
  p.find_text = "cat";
  p.replace_text = "dog";
  p.whole_word = true;
  p.wrap_around = true;
  p.replace_all = true;
  must_ok(scite_host_replace_text(host, &p, &count), "replace whole_word");
  kv.emplace_back("replace.whole_word.count", std::to_string(count));
  kv.emplace_back("replace.whole_word.text",
                  get_pane_text(host, SCITE_PANE_EDITOR));

  // Regex replace-all with capture groups
  const std::string re_doc = "a=1 b=22 c=333";
  send_msg(host, SCITE_PANE_EDITOR, kSciSetText, 0,
           reinterpret_cast<intptr_t>(re_doc.c_str()));
  send_msg(host, SCITE_PANE_EDITOR, kSciSetSel, 0, 0);
  p = {};
  p.find_text = "\\([a-z]+\\)=\\([0-9]+\\)";
  p.replace_text = "\\2:\\1";
  p.reg_exp = true;
  p.wrap_around = true;
  p.replace_all = true;
  must_ok(scite_host_replace_text(host, &p, &count), "replace regex");
  kv.emplace_back("replace.regex.count", std::to_string(count));
  kv.emplace_back("replace.regex.text", get_pane_text(host, SCITE_PANE_EDITOR));

  // In-selection replace-all
  const std::string sel_doc = "foo [foo foo] foo";
  send_msg(host, SCITE_PANE_EDITOR, kSciSetText, 0,
           reinterpret_cast<intptr_t>(sel_doc.c_str()));
  send_msg(host, SCITE_PANE_EDITOR, kSciSetSel,
           static_cast<uintptr_t>(sel_doc.find('[')),
           static_cast<intptr_t>(sel_doc.find(']') + 1));
  p = {};
  p.find_text = "foo";
  p.replace_text = "BAR";
  p.replace_all = true;
  p.in_selection = true;
  must_ok(scite_host_replace_text(host, &p, &count), "replace in_selection");
  kv.emplace_back("replace.in_selection.count", std::to_string(count));
  kv.emplace_back("replace.in_selection.text",
                  get_pane_text(host, SCITE_PANE_EDITOR));

  write_golden(out_dir, "find_replace.golden",
               "SciTE++ Compatibility Suite normalized find/replace golden", kv);
  scite_host_destroy(host);
}

void dump_lua(const char *scite_props_dir, const fs::path &out_dir,
              const fs::path &tmp_root) {
  const fs::path user_home = tmp_root / "home_lua";
  const fs::path doc = tmp_root / "lua_sample.txt";
  const fs::path startup = user_home / "oracle_lua.lua";
  write_file(doc, "hello alpha world\n");

  // Matches tests/compat/oracle/oracle_probe.lua (mode=lua).
  write_file(startup, R"lua(
local STARTUP_LUA_VERSION = _VERSION
local STARTUP_BUFFER_IS_NIL = (buffer == nil)
local STARTUP_EDITOR_OK = pcall(function() return editor.Length end)
props["oracle.lua.startup"] = "ran"
local STARTUP_PROPS_SET_OK = (props["oracle.lua.startup"] == "ran")
props["oracle.lua.temp"] = "ephemeral"
props["oracle.lua.temp"] = nil

local LUA_EVENTS = {}
function OnOpen(fn)
  LUA_EVENTS[#LUA_EVENTS + 1] = "OnOpen:" .. fn:match("([^/]+)$")
end

function RunLuaOracle()
  local orig_len = editor.Length
  editor:append("LUA_ADDED\n")
  local fstart, fend = editor:findtext("LUA_ADDED", 0, 0, editor.Length)
  local cname = scite.ConstantName(2006)
  local sent_len = scite.SendEditor(2006)
  local match_count = 0
  for m in editor:match("alpha") do
    m:replace("OMEGA")
    match_count = match_count + 1
  end
  trace("lua.version=" .. (STARTUP_LUA_VERSION:match("^(Lua %d+%.%d+)") or STARTUP_LUA_VERSION) .. "\n")
  trace("startup.buffer_is_nil=" .. (STARTUP_BUFFER_IS_NIL and "1" or "0") .. "\n")
  trace("startup.editor_accessible=" .. (STARTUP_EDITOR_OK and "1" or "0") .. "\n")
  trace("startup.props_set_ok=" .. (STARTUP_PROPS_SET_OK and "1" or "0") .. "\n")
  trace("startup.temp_key_cleared=" .. ((props["oracle.lua.temp"] == "" or props["oracle.lua.temp"] == nil) and "1" or "0") .. "\n")
  trace("hook.on_open=" .. table.concat(LUA_EVENTS, ",") .. "\n")
  trace("editor.orig_len=" .. orig_len .. "\n")
  trace("editor.find_added=" .. ((fstart and fend) and (fstart .. "-" .. fend) or "none") .. "\n")
  trace("scite.const_name_2006=" .. cname .. "\n")
  trace("scite.send_get_length=" .. sent_len .. "\n")
  trace("editor.match_replace_count=" .. match_count .. "\n")
  trace("editor.final_text=" .. editor:textrange(0, editor.Length):gsub("\r?\n", "\\n") .. "\n")
end
)lua");

  write_file(user_home / "SciTEUser.properties",
             "ext.lua.startup.script=" + startup.string() + "\n" +
                 "command.name.0.*=RunLuaOracle\n"
                 "command.0.*=RunLuaOracle\n"
                 "command.subsystem.0.*=3\n"
                 "command.mode.0.*=savebefore:no\n");

  const std::string u = user_home.string();
  SciteHostConfig cfg = make_config(scite_props_dir, u.c_str());
  SciteHost *host = nullptr;
  must_ok(scite_host_create(&cfg, &host), "scite_host_create(lua)");
  must_ok(scite_host_open_path(host, doc.string().c_str()),
          "scite_host_open_path(lua)");
  must_ok(scite_host_run_tool_index(host, 0), "scite_host_run_tool_index(lua)");

  const std::string output = get_pane_text(host, SCITE_PANE_OUTPUT);
  KVList kv;
  std::istringstream in(output);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    const size_t eq = line.find('=');
    if (eq != std::string::npos) {
      kv.emplace_back(line.substr(0, eq), line.substr(eq + 1));
    }
  }
  write_golden(out_dir, "lua.golden",
               "SciTE++ Compatibility Suite normalized lua golden", kv);
  scite_host_destroy(host);
}

void replace_all_substr(std::string &s, const std::string &from,
                        const std::string &to) {
  size_t pos = 0;
  while ((pos = s.find(from, pos)) != std::string::npos) {
    s.replace(pos, from.size(), to);
    pos += to.size();
  }
}

void dump_session(const char *scite_props_dir, const fs::path &out_dir,
                  const fs::path &tmp_root) {
  const fs::path user_home = tmp_root / "home_session";
  const fs::path work_dir = tmp_root / "session_work";
  write_file(user_home / "SciTEUser.properties",
             "buffers=10\n"
             "fold=1\n"
             "session.bookmarks=1\n"
             "session.folds=1\n");

  const fs::path f0 = work_dir / "first file.cpp";
  const fs::path f1 = work_dir / "second file.py";
  const fs::path session_path = work_dir / "workspace.session";
  const std::string cpp_src =
      "// header\n"
      "int alpha() {\n"
      "    int x = 1;\n"
      "    return x;\n"
      "}\n"
      "int beta() {\n"
      "    return 2;\n"
      "}\n";
  const std::string py_src =
      "def greet():\n"
      "    msg = \"hi\"\n"
      "    return msg\n";
  write_file(f0, cpp_src);
  write_file(f1, py_src);

  const std::string u = user_home.string();
  const std::string work_s = work_dir.string();
  KVList kv;

  {
    SciteHostConfig cfg = make_config(scite_props_dir, u.c_str());
    SciteHost *host = nullptr;
    must_ok(scite_host_create(&cfg, &host), "scite_host_create(session save)");

    must_ok(scite_host_open_path(host, f0.string().c_str()), "open f0");
    send_msg(host, SCITE_PANE_EDITOR, kSciColourise, 0, -1);
    send_msg(host, SCITE_PANE_EDITOR, kSciMarkerAdd, 5, 1);
    send_msg(host, SCITE_PANE_EDITOR, kSciToggleFold, 1, 0);
    send_msg(host, SCITE_PANE_EDITOR, kSciGotoPos,
             static_cast<uintptr_t>(cpp_src.find("return 2;")), 0);

    must_ok(scite_host_open_path(host, f1.string().c_str()), "open f1");
    send_msg(host, SCITE_PANE_EDITOR, kSciColourise, 0, -1);
    send_msg(host, SCITE_PANE_EDITOR, kSciMarkerAdd, 1, 1);
    send_msg(host, SCITE_PANE_EDITOR, kSciToggleFold, 0, 0);
    send_msg(host, SCITE_PANE_EDITOR, kSciGotoPos,
             static_cast<uintptr_t>(py_src.find("return msg")), 0);

    must_ok(scite_host_activate_buffer(host, 0), "activate buf 0");
    must_ok(scite_host_save_session(host, session_path.string().c_str()),
            "save session");
    scite_host_destroy(host);
  }

  const std::string raw = read_file(session_path);
  std::istringstream in(raw);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    const size_t eq = line.find('=');
    if (eq == std::string::npos) {
      continue;
    }
    const std::string k = line.substr(0, eq);
    std::string v = line.substr(eq + 1);
    if (k.rfind("buffer.", 0) == 0) {
      replace_all_substr(v, work_s, "<WORK_DIR>");
      kv.emplace_back("saved." + k, v);
    }
  }

  // Reload into a fresh host to verify round-trip fidelity
  {
    SciteHostConfig cfg = make_config(scite_props_dir, u.c_str());
    SciteHost *host = nullptr;
    must_ok(scite_host_create(&cfg, &host), "scite_host_create(session load)");
    must_ok(scite_host_load_session(host, session_path.string().c_str()),
            "load session");

    kv.emplace_back("reload.buf0.name", get_prop(host, "FileNameExt"));
    kv.emplace_back("reload.buf0.caret",
                    std::to_string(send_msg(host, SCITE_PANE_EDITOR,
                                            kSciGetCurrentPos)));
    kv.emplace_back("reload.buf0.bookmark5",
                    (send_msg(host, SCITE_PANE_EDITOR, kSciMarkerGet, 5, 0) &
                     kBookmarkMask) != 0
                        ? "1"
                        : "0");
    kv.emplace_back("reload.buf0.fold1_expanded",
                    send_msg(host, SCITE_PANE_EDITOR, kSciGetFoldExpanded, 1,
                             0) != 0
                        ? "1"
                        : "0");

    must_ok(scite_host_activate_buffer(host, 1), "activate buf 1");
    kv.emplace_back("reload.buf1.name", get_prop(host, "FileNameExt"));
    kv.emplace_back("reload.buf1.caret",
                    std::to_string(send_msg(host, SCITE_PANE_EDITOR,
                                            kSciGetCurrentPos)));
    kv.emplace_back("reload.buf1.bookmark1",
                    (send_msg(host, SCITE_PANE_EDITOR, kSciMarkerGet, 1, 0) &
                     kBookmarkMask) != 0
                        ? "1"
                        : "0");
    kv.emplace_back("reload.buf1.fold0_expanded",
                    send_msg(host, SCITE_PANE_EDITOR, kSciGetFoldExpanded, 0,
                             0) != 0
                        ? "1"
                        : "0");

    scite_host_destroy(host);
  }

  write_golden(out_dir, "session.golden",
               "SciTE++ Compatibility Suite normalized session golden", kv);
}

} // namespace

int main(int argc, char **argv) {
  if (argc < 4) {
    std::cerr << "Usage: " << argv[0]
              << " <scite_src_props_dir> <repo_root> <out_dir>\n";
    return 2;
  }

  const std::string scite_props_dir_s = fs::absolute(argv[1]).string();
  const char *scite_props_dir = scite_props_dir_s.c_str();
  const fs::path repo_root = fs::absolute(argv[2]);
  const fs::path out_dir = fs::absolute(argv[3]);
  const fs::path fixtures_dir = repo_root / "tests/compat/fixtures/languages";

  std::error_code ec;
  fs::create_directories(out_dir / "languages", ec);

  ScopedTempDir tmp("scitepp-oracle-dump");
  dump_properties(scite_props_dir, out_dir, tmp.root);
  dump_languages(scite_props_dir, fixtures_dir, out_dir, tmp.root);
  dump_find_replace(scite_props_dir, out_dir, tmp.root);
  dump_lua(scite_props_dir, out_dir, tmp.root);
  dump_session(scite_props_dir, out_dir, tmp.root);

  std::cout << "scite_oracle_dump: wrote normalized golden snapshots to "
            << out_dir.string() << "\n";
  return 0;
}
