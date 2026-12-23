// Compatibility Suite: 16-language release gate + plain/null baseline.
// Tests strictly via the pure-C ABI (editor_api.h).
//
// Usage:
//   scite_lang_matrix_test <scite_src_props_dir> <repo_root> [--write-golden]

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

#include "editor_api.h"

namespace fs = std::filesystem;

namespace {

// Standard Scintilla message IDs (from scintilla/include/Scintilla.h).
constexpr uint32_t kSciGetLength = 2006;
constexpr uint32_t kSciGetStyleAt = 2010;
constexpr uint32_t kSciGetLineCount = 2154;
constexpr uint32_t kSciPositionFromLine = 2167;
constexpr uint32_t kSciGetLineEndPosition = 2136;
constexpr uint32_t kSciGetFoldLevel = 2223;
constexpr uint32_t kSciColourise = 4003;
constexpr uint32_t kSciGetLexerLanguage = 4012;

constexpr intptr_t kFoldLevelBase = 0x400;
constexpr intptr_t kFoldLevelHeaderFlag = 0x2000;
constexpr intptr_t kFoldLevelNumberMask = 0x0FFF;

struct Probe {
  const char *role;
  const char *needle;
};

struct LanguageSpec {
  const char *id;
  const char *filename;
  const char *expected_lexer;
  const char *exc_tag; // "" or "EXC-NNN"
  bool requires_user_override;
  bool expect_fold_header;
  std::vector<Probe> probes;
};

const std::vector<LanguageSpec> &language_matrix() {
  static const std::vector<LanguageSpec> kMatrix = {
      {"c",
       "sample.c",
       "cpp",
       "",
       false,
       true,
       {{"comment_block", "/* block note */"},
        {"comment_line", "// line note"},
        {"keyword", "int "},
        {"string", "\"hello\""},
        {"number", "42"}}},
      {"cpp",
       "sample.cpp",
       "cpp",
       "",
       false,
       true,
       {{"comment", "// note"},
        {"keyword", "int "},
        {"string", "\"hi\""},
        {"number", "42"}}},
      {"python",
       "sample.py",
       "python",
       "",
       false,
       true,
       {{"comment", "# note"},
        {"keyword", "def "},
        {"number", "42"},
        {"string", "\"hi\""}}},
      {"javascript",
       "sample.js",
       "cpp",
       "",
       false,
       true,
       {{"comment", "// note"},
        {"keyword", "function "},
        {"string", "\"hi\""},
        {"number", "42"}}},
      {"typescript",
       "sample.ts",
       "cpp",
       "",
       false,
       true,
       {{"comment", "// note"},
        {"keyword", "function "},
        {"string", "\"hi\""},
        {"number", "42"}}},
      {"rust",
       "sample.rs",
       "rust",
       "EXC-004",
       true,
       true,
       {{"comment", "// note"},
        {"keyword", "fn "},
        {"number", "42"},
        {"string", "\"hi\""}}},
      {"go",
       "sample.go",
       "cpp",
       "",
       false,
       true,
       {{"comment", "// note"},
        {"keyword", "func "},
        {"string", "\"hi\""},
        {"number", "42"}}},
      {"java",
       "sample.java",
       "cpp",
       "",
       false,
       true,
       {{"comment", "// note"},
        {"keyword", "public "},
        {"string", "\"hi\""},
        {"number", "42"}}},
      {"csharp",
       "sample.cs",
       "cpp",
       "",
       false,
       true,
       {{"comment", "// note"},
        {"keyword", "public "},
        {"string", "\"hi\""},
        {"number", "42"}}},
      {"html",
       "sample.html",
       "hypertext",
       "",
       false,
       true,
       {{"comment", "<!-- note -->"},
        {"tag", "html"},
        {"attribute", "class"},
        {"string", "\"lead\""},
        {"number", "42"}}},
      {"css",
       "sample.css",
       "css",
       "",
       false,
       true,
       {{"comment", "/* note */"},
        {"tag", "body"},
        {"property", "content"},
        {"string", "\"hi\""},
        {"value", "42px"}}},
      {"json",
       "sample.json",
       "json",
       "",
       false,
       true,
       {{"property", "\"name\""},
        {"string", "\"scite\""},
        {"number", "42"},
        {"keyword", "true"}}},
      {"yaml",
       "sample.yaml",
       "yaml",
       "",
       false,
       true,
       {{"comment", "# note"},
        {"identifier", "service"},
        {"text", "\"scite\""},
        {"number", "42"},
        {"keyword", "true"}}},
      {"markdown",
       "sample.md",
       "markdown",
       "",
       false,
       false,
       {{"heading", "# Title"},
        {"strong", "**bold**"},
        {"code", "`code`"},
        {"ulist", "- item one"}}},
      {"sql",
       "sample.sql",
       "sql",
       "",
       false,
       true,
       {{"comment", "-- note"},
        {"keyword", "SELECT"},
        {"string", "'hi'"},
        {"number", "42"}}},
      {"bash",
       "sample.sh",
       "bash",
       "",
       false,
       true,
       {{"comment", "# note"},
        {"keyword", "if "},
        {"string", "\"hi\""},
        {"number", "42"}}},
      {"plain",
       "sample.txt",
       "null",
       "",
       false,
       false,
       {{"text", "plain line one"},
        {"number_literal", "42"},
        {"string_literal", "\"hi\""}}},
  };
  return kMatrix;
}

int g_failures = 0;

void check_impl(bool cond, const std::string &msg, int line) {
  if (!cond) {
    std::cerr << "FAIL line " << line << ": " << msg << "\n";
    ++g_failures;
  }
}

#define CHECK(expr) check_impl((expr), #expr, __LINE__)
#define CHECK_MSG(expr, msg) check_impl((expr), (msg), __LINE__)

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
  out << content;
}

std::string read_file(const fs::path &path) {
  std::ifstream in(path, std::ios::binary);
  std::ostringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

std::string trim(const std::string &s) {
  size_t start = 0;
  while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
    ++start;
  }
  size_t end = s.size();
  while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
    --end;
  }
  return s.substr(start, end - start);
}

SciteHostConfig make_config(const char *default_home, const char *user_home) {
  SciteHostConfig cfg{};
  cfg.abi_version = SCITE_HOST_ABI_VERSION;
  cfg.struct_size = sizeof(SciteHostConfig);
  cfg.default_home_utf8 = default_home;
  cfg.user_home_utf8 = user_home;
  return cfg;
}

std::string get_property_str(SciteHost *host, const char *key) {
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
  buf.resize(needed > 0 ? needed - 1 : 0);
  return buf;
}

intptr_t send_msg(SciteHost *host, uint32_t msg, uintptr_t wp = 0,
                  intptr_t lp = 0) {
  intptr_t res = 0;
  CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, msg, wp, lp, &res) ==
        SCITE_OK);
  return res;
}

std::string get_lexer_language(SciteHost *host) {
  const intptr_t len = send_msg(host, kSciGetLexerLanguage, 0, 0);
  if (len <= 0) {
    return {};
  }
  std::string buf(static_cast<size_t>(len) + 1, '\0');
  const intptr_t got = send_msg(host, kSciGetLexerLanguage, 0,
                                reinterpret_cast<intptr_t>(buf.data()));
  buf.resize(got > 0 ? static_cast<size_t>(got) : 0);
  return buf;
}

// Parse all documented EXC-NNN IDs from docs/compatibility/exceptions.md.
std::set<std::string> load_documented_exceptions(const fs::path &doc_path) {
  std::set<std::string> ids;
  const std::string text = read_file(doc_path);
  size_t pos = 0;
  while ((pos = text.find("`EXC-", pos)) != std::string::npos) {
    const size_t start = pos + 1;
    const size_t end = text.find('`', start);
    if (end == std::string::npos) {
      break;
    }
    const std::string candidate = text.substr(start, end - start);
    if (candidate.size() >= 7 && candidate.substr(0, 4) == "EXC-") {
      bool digits = true;
      for (size_t i = 4; i < candidate.size(); ++i) {
        if (!std::isdigit(static_cast<unsigned char>(candidate[i]))) {
          digits = false;
          break;
        }
      }
      if (digits) {
        ids.insert(candidate);
      }
    }
    pos = end + 1;
  }
  return ids;
}

struct AllowlistEntry {
  std::string golden_id;
  std::string key;
  std::string exc_id;
  std::string reason;
};

bool load_allowlist(const fs::path &path,
                    const std::set<std::string> &valid_excs,
                    std::vector<AllowlistEntry> &out,
                    std::string &error_out) {
  out.clear();
  if (!fs::is_regular_file(path)) {
    error_out = "missing allowlist file: " + path.string();
    return false;
  }
  std::ifstream in(path);
  std::string line;
  size_t line_no = 0;
  while (std::getline(in, line)) {
    ++line_no;
    const size_t hash = line.find('#');
    if (hash != std::string::npos) {
      line.erase(hash);
    }
    line = trim(line);
    if (line.empty()) {
      continue;
    }
    std::istringstream iss(line);
    AllowlistEntry e;
    if (!(iss >> e.golden_id >> e.key >> e.exc_id)) {
      error_out = "malformed allowlist line " + std::to_string(line_no) + ": " +
                  line;
      return false;
    }
    std::getline(iss, e.reason);
    e.reason = trim(e.reason);
    if (!valid_excs.contains(e.exc_id)) {
      error_out = "allowlist line " + std::to_string(line_no) +
                  " references undocumented exception " + e.exc_id;
      return false;
    }
    out.push_back(std::move(e));
  }
  return true;
}

using Snapshot = std::map<std::string, std::string>;

Snapshot parse_golden_text(const std::string &text) {
  Snapshot snap;
  std::istringstream in(text);
  std::string line;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.empty() || line[0] == '#') {
      continue;
    }
    const size_t eq = line.find('=');
    if (eq == std::string::npos) {
      continue;
    }
    snap[line.substr(0, eq)] = line.substr(eq + 1);
  }
  return snap;
}

std::string serialize_golden(const std::string &id,
                             const std::vector<std::string> &key_order,
                             const Snapshot &snap) {
  std::ostringstream out;
  out << "# SciTE++ Compatibility Suite normalized language golden (" << id
      << ")\n";
  for (const std::string &k : key_order) {
    const auto it = snap.find(k);
    if (it != snap.end()) {
      out << k << "=" << it->second << "\n";
    }
  }
  return out.str();
}

struct CompareResult {
  bool ok = true;
  std::vector<std::string> unexpected_diffs;
  std::vector<std::string> allowlisted_excs;
};

std::string find_allowlist_exc(const std::vector<AllowlistEntry> &allowlist,
                               const std::string &golden_id,
                               const std::string &key) {
  for (const auto &e : allowlist) {
    if (e.golden_id == golden_id && (e.key == key || e.key == "*")) {
      return e.exc_id;
    }
  }
  return {};
}

CompareResult compare_snapshots(const std::string &golden_id,
                                const Snapshot &expected,
                                const Snapshot &actual,
                                const std::vector<AllowlistEntry> &allowlist) {
  CompareResult res;
  std::set<std::string> all_keys;
  for (const auto &[k, _] : expected) {
    all_keys.insert(k);
  }
  for (const auto &[k, _] : actual) {
    all_keys.insert(k);
  }
  for (const std::string &k : all_keys) {
    const auto eit = expected.find(k);
    const auto ait = actual.find(k);
    const bool eq = (eit != expected.end() && ait != actual.end() &&
                     eit->second == ait->second);
    if (eq) {
      continue;
    }
    const std::string exc = find_allowlist_exc(allowlist, golden_id, k);
    if (!exc.empty()) {
      if (std::find(res.allowlisted_excs.begin(), res.allowlisted_excs.end(),
                    exc) == res.allowlisted_excs.end()) {
        res.allowlisted_excs.push_back(exc);
      }
      continue;
    }
    res.ok = false;
    const std::string ev = (eit == expected.end()) ? "<missing>" : eit->second;
    const std::string av = (ait == actual.end()) ? "<missing>" : ait->second;
    res.unexpected_diffs.push_back(k + ": expected=" + ev + " actual=" + av);
  }
  return res;
}

Snapshot capture_snapshot(SciteHost *host, const LanguageSpec &spec,
                          const std::string &src,
                          std::vector<std::string> &key_order_out) {
  key_order_out.clear();
  Snapshot snap;
  auto put = [&](const std::string &k, const std::string &v) {
    snap[k] = v;
    key_order_out.push_back(k);
  };

  send_msg(host, kSciColourise, 0, -1);
  put("id", spec.id);
  put("file", spec.filename);
  put("lexer", get_lexer_language(host));
  put("exception", spec.exc_tag);

  for (const auto &probe : spec.probes) {
    const size_t pos = src.find(probe.needle);
    CHECK_MSG(pos != std::string::npos,
              std::string(spec.id) + ": probe needle not found: " +
                  probe.needle);
    intptr_t style = -1;
    if (pos != std::string::npos) {
      style = send_msg(host, kSciGetStyleAt, pos, 0);
    }
    put(std::string("probe.") + probe.role, std::to_string(style));
  }

  const intptr_t line_count = send_msg(host, kSciGetLineCount, 0, 0);
  const intptr_t doc_len = send_msg(host, kSciGetLength, 0, 0);
  for (intptr_t line = 0; line < line_count; ++line) {
    const intptr_t line_start =
        send_msg(host, kSciPositionFromLine, static_cast<uintptr_t>(line), 0);
    const intptr_t line_end =
        send_msg(host, kSciGetLineEndPosition, static_cast<uintptr_t>(line), 0);
    if (line == line_count - 1 && line_start == doc_len) {
      // Skip trailing empty phantom line after final newline.
      continue;
    }
    const intptr_t raw_level =
        send_msg(host, kSciGetFoldLevel, static_cast<uintptr_t>(line), 0);
    const intptr_t depth = (raw_level & kFoldLevelNumberMask) - kFoldLevelBase;
    const bool is_header = (raw_level & kFoldLevelHeaderFlag) != 0;
    put("fold." + std::to_string(line),
        std::to_string(depth) + ":" + (is_header ? "H" : "-"));

    std::ostringstream runs;
    intptr_t cur = line_start;
    bool first = true;
    while (cur < line_end) {
      const intptr_t st = send_msg(host, kSciGetStyleAt,
                                   static_cast<uintptr_t>(cur), 0);
      intptr_t end = cur + 1;
      while (end < line_end &&
             send_msg(host, kSciGetStyleAt, static_cast<uintptr_t>(end), 0) ==
                 st) {
        ++end;
      }
      if (!first) {
        runs << ",";
      }
      first = false;
      runs << (cur - line_start) << "-" << (end - line_start) << ":" << st;
      cur = end;
    }
    put("runs." + std::to_string(line), runs.str());
  }

  return snap;
}

void verify_allowlist_mechanism(const std::set<std::string> &valid_excs) {
  std::cout << "[Policy] EXC-NNN allowlist validation self-test\n";
  Snapshot expected{{"lexer", "rust"}, {"probe.keyword", "6"}};
  Snapshot actual{{"lexer", "null"}, {"probe.keyword", "6"}};

  // 1. Un-allowlisted diff fails
  {
    std::vector<AllowlistEntry> empty;
    const auto r = compare_snapshots("rust", expected, actual, empty);
    CHECK(!r.ok);
    CHECK(r.unexpected_diffs.size() == 1);
  }

  // 2. Allowlisted diff with documented EXC-004 passes
  {
    ScopedTempDir tmp("scitepp-allowlist-ok");
    const fs::path f = tmp.root / "exceptions.allowlist";
    write_file(f, "rust lexer EXC-004 intentional exclusion\n");
    std::vector<AllowlistEntry> entries;
    std::string err;
    CHECK(load_allowlist(f, valid_excs, entries, err));
    const auto r = compare_snapshots("rust", expected, actual, entries);
    CHECK(r.ok);
    CHECK(r.allowlisted_excs.size() == 1 && r.allowlisted_excs[0] == "EXC-004");
  }

  // 3. Undocumented EXC-999 rejected
  {
    ScopedTempDir tmp("scitepp-allowlist-bad");
    const fs::path f = tmp.root / "exceptions.allowlist";
    write_file(f, "rust lexer EXC-999 bogus exception\n");
    std::vector<AllowlistEntry> entries;
    std::string err;
    CHECK(!load_allowlist(f, valid_excs, entries, err));
    CHECK(err.find("EXC-999") != std::string::npos);
  }
}

void verify_ts_and_rust_policy(const char *scite_props_dir,
                               const fs::path &fixtures_dir) {
  std::cout << "[Policy] *.ts upstream mapping & EXC-004 rust exclusion/override\n";
  ScopedTempDir tmp("scitepp-lang-policy");
  const fs::path default_user_home = tmp.root / "UserDefault";
  fs::create_directories(default_user_home);

  // Default upstream config (no SciTEUser.properties overrides)
  SciteHost *host = nullptr;
  const std::string usr_s = default_user_home.string();
  SciteHostConfig cfg = make_config(scite_props_dir, usr_s.c_str());
  CHECK(scite_host_create(&cfg, &host) == SCITE_OK);

  // *.ts follows upstream cpp.properties file.patterns.js -> cpp
  const std::string js_patterns = get_property_str(host, "file.patterns.js");
  CHECK_MSG(js_patterns.find("*.ts") != std::string::npos,
            "upstream file.patterns.js should include *.ts, got: " +
                js_patterns);
  CHECK_MSG(get_property_str(host, "lexer.*.ts").empty(),
            "no surprise lexer.*.ts override should exist");
  CHECK_MSG(get_property_str(host, "filter.js").find("*.ts") !=
                std::string::npos,
            "upstream filter.js should include *.ts");

  const fs::path ts_path = fixtures_dir / "sample.ts";
  CHECK(scite_host_open_path(host, ts_path.string().c_str()) == SCITE_OK);
  CHECK_MSG(get_lexer_language(host) == "cpp",
            "*.ts must map to upstream cpp lexer without surprise override");

  // EXC-004: imports.exclude contains rust by default
  const std::string excludes = get_property_str(host, "imports.exclude");
  CHECK_MSG(excludes.find("rust") != std::string::npos,
            "EXC-004: upstream imports.exclude must retain rust");

  // Default open of sample.rs does NOT select rust lexer
  const fs::path rs_path = fixtures_dir / "sample.rs";
  CHECK(scite_host_open_path(host, rs_path.string().c_str()) == SCITE_OK);
  const std::string rs_default_lexer = get_lexer_language(host);
  CHECK_MSG(rs_default_lexer == "null",
            "EXC-004: sample.rs should default to null when excluded, got: " +
                rs_default_lexer);

  // Explicit set_language("rust") still works even when excluded from imports.
  // Note: direct Lexilla fallback selects LexRust without importing
  // rust.properties (so structural tokens work; keywords/fold require
  // overriding imports.exclude in SciTEUser.properties).
  CHECK(scite_host_set_language(host, "rust") == SCITE_OK);
  CHECK_MSG(get_lexer_language(host) == "rust",
            "EXC-004: set_language(\"rust\") should activate rust lexer");
  send_msg(host, kSciColourise, 0, -1);
  const std::string rs_src = read_file(rs_path);
  const size_t comment_pos = rs_src.find("// note");
  const size_t num_pos = rs_src.find("42");
  const size_t str_pos = rs_src.find("\"hi\"");
  CHECK(comment_pos != std::string::npos);
  CHECK(num_pos != std::string::npos);
  CHECK(str_pos != std::string::npos);
  CHECK(send_msg(host, kSciGetStyleAt, comment_pos, 0) == 2); // SCE_RUST_COMMENTLINE
  CHECK(send_msg(host, kSciGetStyleAt, num_pos, 0) == 5);     // SCE_RUST_NUMBER
  CHECK(send_msg(host, kSciGetStyleAt, str_pos, 0) == 13);    // SCE_RUST_STRING

  scite_host_destroy(host);
}

struct MatrixRow {
  std::string id;
  std::string file;
  std::string lexer;
  std::string fold_info;
  std::string status;
};

} // namespace

int main(int argc, char **argv) {
  std::cout << std::unitbuf;
  if (argc < 3) {
    std::cerr << "Usage: " << argv[0]
              << " <scite_src_props_dir> <repo_root> [--write-golden]\n";
    return 2;
  }

  const char *scite_props_dir = argv[1];
  const fs::path repo_root = fs::absolute(argv[2]);
  const bool write_golden = (argc >= 4 && std::string(argv[3]) == "--write-golden");

  const fs::path fixtures_dir = repo_root / "tests/compat/fixtures/languages";
  const fs::path golden_dir = repo_root / "tests/compat/golden/languages";
  const fs::path allowlist_path = repo_root / "tests/compat/golden/exceptions.allowlist";
  const fs::path exceptions_doc = repo_root / "docs/compatibility/exceptions.md";

  const std::set<std::string> valid_excs =
      load_documented_exceptions(exceptions_doc);
  CHECK_MSG(!valid_excs.empty(),
            "failed to parse EXC-NNN entries from " + exceptions_doc.string());
  CHECK_MSG(valid_excs.contains("EXC-004"),
            "docs/compatibility/exceptions.md must contain EXC-004");

  std::vector<AllowlistEntry> allowlist;
  std::string allowlist_err;
  if (!load_allowlist(allowlist_path, valid_excs, allowlist, allowlist_err)) {
    std::cerr << "FAIL: " << allowlist_err << "\n";
    ++g_failures;
  }

  if (!write_golden) {
    verify_allowlist_mechanism(valid_excs);
    verify_ts_and_rust_policy(scite_props_dir, fixtures_dir);
  }

  ScopedTempDir tmp("scitepp-lang-matrix");
  const fs::path default_user_home = tmp.root / "UserDefault";
  const fs::path override_user_home = tmp.root / "UserRustOverride";
  fs::create_directories(default_user_home);
  // EXC-004: opt into rust.properties via SciTEUser.properties override.
  write_file(override_user_home / "SciTEUser.properties", "imports.exclude=\n");

  const std::string def_usr_s = default_user_home.string();
  const std::string ovr_usr_s = override_user_home.string();

  std::vector<MatrixRow> rows;
  size_t passed_langs = 0;

  for (const auto &spec : language_matrix()) {
    const fs::path fixture_path = fixtures_dir / spec.filename;
    const fs::path golden_path = golden_dir / (std::string(spec.id) + ".golden");
    const std::string src = read_file(fixture_path);
    CHECK_MSG(!src.empty(), "missing or empty fixture: " + fixture_path.string());

    SciteHost *host = nullptr;
    const char *usr_home =
        spec.requires_user_override ? ovr_usr_s.c_str() : def_usr_s.c_str();
    SciteHostConfig cfg = make_config(scite_props_dir, usr_home);
    CHECK(scite_host_create(&cfg, &host) == SCITE_OK);
    CHECK(scite_host_open_path(host, fixture_path.string().c_str()) == SCITE_OK);

    std::vector<std::string> key_order;
    const Snapshot actual = capture_snapshot(host, spec, src, key_order);

    bool has_header = false;
    intptr_t max_depth = 0;
    for (const auto &[k, v] : actual) {
      if (k.rfind("fold.", 0) == 0) {
        const size_t colon = v.find(':');
        if (colon != std::string::npos) {
          const intptr_t d = std::stoi(v.substr(0, colon));
          max_depth = std::max(max_depth, d);
          if (v.substr(colon + 1) == "H") {
            has_header = true;
          }
        }
      }
    }

    const std::string actual_lexer = actual.at("lexer");
    bool row_ok = true;
    std::string status = "PASS";

    if (actual_lexer != spec.expected_lexer) {
      std::cerr << "FAIL [" << spec.id << "]: expected lexer '"
                << spec.expected_lexer << "', got '" << actual_lexer << "'\n";
      row_ok = false;
    }

    if (spec.expect_fold_header && (!has_header || max_depth <= 0)) {
      std::cerr << "FAIL [" << spec.id
                << "]: expected fold header and nested depth > 0 (has_header="
                << has_header << ", max_depth=" << max_depth << ")\n";
      row_ok = false;
    }

    if (write_golden) {
      write_file(golden_path, serialize_golden(spec.id, key_order, actual));
      status = "WROTE";
    } else if (!fs::is_regular_file(golden_path)) {
      std::cerr << "FAIL [" << spec.id
                << "]: missing golden file: " << golden_path.string() << "\n";
      row_ok = false;
      status = "MISSING";
    } else {
      const Snapshot expected = parse_golden_text(read_file(golden_path));
      const CompareResult cmp =
          compare_snapshots(spec.id, expected, actual, allowlist);
      if (!cmp.ok) {
        std::cerr << "FAIL [" << spec.id << "] golden diff:\n";
        for (const auto &d : cmp.unexpected_diffs) {
          std::cerr << "  " << d << "\n";
        }
        row_ok = false;
        status = "DIFF";
      } else if (!cmp.allowlisted_excs.empty()) {
        status = "ALLOW(" + cmp.allowlisted_excs[0] + ")";
      } else if (spec.exc_tag && spec.exc_tag[0] != '\0') {
        status = std::string("PASS(") + spec.exc_tag + ")";
      }
    }

    if (row_ok) {
      ++passed_langs;
    } else {
      ++g_failures;
      if (status == "PASS") {
        status = "FAIL";
      }
    }

    rows.push_back({spec.id, spec.filename, actual_lexer,
                    std::string(has_header ? "H" : "-") + "/d" +
                        std::to_string(max_depth),
                    status});

    scite_host_destroy(host);
  }

  std::cout << "\n=== Languages (16-language gate + plain/null) ===\n";
  std::cout << std::left << std::setw(13) << "LANGUAGE" << std::setw(14)
            << "FIXTURE" << std::setw(12) << "LEXER" << std::setw(8) << "FOLD"
            << "STATUS\n";
  for (const auto &r : rows) {
    std::cout << std::left << std::setw(13) << r.id << std::setw(14) << r.file
              << std::setw(12) << r.lexer << std::setw(8) << r.fold_info
              << r.status << "\n";
  }
  std::cout << "Summary: " << passed_langs << "/" << rows.size()
            << " languages passed\n";

  if (g_failures > 0) {
    std::cerr << "Languages (16-language gate): FAIL (" << g_failures
              << " failure(s))\n";
    return 1;
  }
  std::cout << "Languages (16-language gate): PASS\n";
  return 0;
}
