#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "editor_api.h"
#include "editor_events.h"

namespace fs = std::filesystem;

namespace {

// Standard Scintilla message IDs (from scintilla/include/Scintilla.h).
constexpr uint32_t kSciGetLength = 2006;
constexpr uint32_t kSciGetStyleAt = 2010;
constexpr uint32_t kSciPositionFromLine = 2167;
constexpr uint32_t kSciSetText = 2181;
constexpr uint32_t kSciGetText = 2182;
constexpr uint32_t kSciGetFoldLevel = 2223;
constexpr uint32_t kSciColourise = 4003;
constexpr uint32_t kSciGetLexerLanguage = 4012;

constexpr intptr_t kFoldLevelBase = 0x400;
constexpr intptr_t kFoldLevelHeaderFlag = 0x2000;
constexpr intptr_t kFoldLevelNumberMask = 0x0FFF;

// Standard Lexilla style IDs (from lexilla/include/SciLexer.h).
constexpr intptr_t kCppCommentLine = 2;
constexpr intptr_t kCppNumber = 4;
constexpr intptr_t kCppWord = 5;
constexpr intptr_t kCppString = 6;

constexpr intptr_t kPyCommentLine = 1;
constexpr intptr_t kPyNumber = 2;
constexpr intptr_t kPyString = 3;
constexpr intptr_t kPyWord = 5;

constexpr intptr_t kRustCommentLine = 2;
constexpr intptr_t kRustNumber = 5;
constexpr intptr_t kRustWord = 6;
constexpr intptr_t kRustString = 13;

int g_failures = 0;

void check_impl(bool cond, const char *expr, int line) {
  if (!cond) {
    std::cerr << "FAIL line " << line << ": " << expr << "\n";
    ++g_failures;
  }
}

#define CHECK(expr) check_impl((expr), #expr, __LINE__)

struct OwnedEventLog {
  struct ActiveBuf {
    int32_t index = -1;
    std::string path;
    std::string title;
    std::string language;
    std::string encoding;
    std::string eol_mode;
    bool dirty = false;
    int64_t byte_length = 0;
  };

  size_t tab_list_events = 0;
  size_t last_tab_count = 0;
  int32_t last_active_index = -1;
  std::vector<std::string> last_tab_paths;

  size_t active_buf_events = 0;
  ActiveBuf last_active_buf;

  size_t dirty_events = 0;
  bool last_dirty = false;

  size_t error_events = 0;
  SciteStatus last_error_code = SCITE_OK;
  std::string last_error_msg;

  static void callback(const SciteEvent *ev, void *user_data) {
    if (!ev || !user_data) {
      return;
    }
    auto *self = static_cast<OwnedEventLog *>(user_data);
    if (ev->struct_size != sizeof(SciteEvent)) {
      ++g_failures;
      return;
    }
    // Copy every borrowed pointer immediately into owned strings.
    switch (ev->kind) {
    case SCITE_EV_TAB_LIST_CHANGED:
      ++self->tab_list_events;
      self->last_tab_count = ev->data.tab_list.count;
      self->last_active_index = ev->data.tab_list.active_index;
      self->last_tab_paths.clear();
      for (size_t i = 0; i < ev->data.tab_list.count; ++i) {
        const auto &item = ev->data.tab_list.items[i];
        self->last_tab_paths.emplace_back(item.file_path ? item.file_path : "");
      }
      break;
    case SCITE_EV_ACTIVE_BUFFER_CHANGED:
      ++self->active_buf_events;
      self->last_active_buf.index = ev->data.active_buffer.index;
      self->last_active_buf.path =
          ev->data.active_buffer.file_path ? ev->data.active_buffer.file_path : "";
      self->last_active_buf.title =
          ev->data.active_buffer.title ? ev->data.active_buffer.title : "";
      self->last_active_buf.language =
          ev->data.active_buffer.language ? ev->data.active_buffer.language : "";
      self->last_active_buf.encoding =
          ev->data.active_buffer.encoding ? ev->data.active_buffer.encoding : "";
      self->last_active_buf.eol_mode =
          ev->data.active_buffer.eol_mode ? ev->data.active_buffer.eol_mode : "";
      self->last_active_buf.dirty = ev->data.active_buffer.dirty;
      self->last_active_buf.byte_length = ev->data.active_buffer.byte_length;
      break;
    case SCITE_EV_DIRTY_CHANGED:
      ++self->dirty_events;
      self->last_dirty = ev->data.dirty_changed.dirty;
      break;
    case SCITE_EV_ERROR:
      ++self->error_events;
      self->last_error_code = ev->data.error.code;
      self->last_error_msg =
          ev->data.error.message ? ev->data.error.message : "";
      break;
    default:
      break;
    }
  }
};

SciteHostConfig make_config(const char *default_home = nullptr,
                            const char *user_home = nullptr,
                            SciteEventCallback cb = nullptr,
                            void *user_data = nullptr) {
  SciteHostConfig cfg{};
  cfg.abi_version = SCITE_HOST_ABI_VERSION;
  cfg.struct_size = sizeof(SciteHostConfig);
  cfg.default_home_utf8 = default_home;
  cfg.user_home_utf8 = user_home;
  cfg.on_event = cb;
  cfg.user_data = user_data;
  return cfg;
}

std::string get_property_str(SciteHost *host, const char *key) {
  size_t needed = 0;
  if (scite_host_get_property(host, key, nullptr, 0, &needed) != SCITE_OK) {
    return {};
  }
  if (needed == 0) {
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

void set_env(const char *name, const char *val) {
  if (val) {
    setenv(name, val, 1);
  } else {
    unsetenv(name);
  }
}

std::string get_lexer_language(SciteHost *host, ScitePane pane) {
  intptr_t len = 0;
  if (scite_host_send_message(host, pane, kSciGetLexerLanguage, 0, 0, &len) !=
          SCITE_OK ||
      len <= 0) {
    return {};
  }
  std::string buf(static_cast<size_t>(len) + 1, '\0');
  intptr_t got = 0;
  if (scite_host_send_message(host, pane, kSciGetLexerLanguage, 0,
                              reinterpret_cast<intptr_t>(buf.data()),
                              &got) != SCITE_OK) {
    return {};
  }
  buf.resize(static_cast<size_t>(got));
  return buf;
}

std::string get_editor_text(SciteHost *host) {
  intptr_t len = 0;
  CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciGetLength, 0, 0,
                                &len) == SCITE_OK);
  if (len <= 0) {
    return {};
  }
  std::string buf(static_cast<size_t>(len) + 1, '\0');
  CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciGetText,
                                static_cast<uintptr_t>(len + 1),
                                reinterpret_cast<intptr_t>(buf.data()),
                                nullptr) == SCITE_OK);
  buf.resize(static_cast<size_t>(len));
  return buf;
}

void set_editor_text_and_colourise(SciteHost *host, const std::string &text) {
  CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciSetText, 0,
                                reinterpret_cast<intptr_t>(text.c_str()),
                                nullptr) == SCITE_OK);
  CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciColourise, 0, -1,
                                nullptr) == SCITE_OK);
}

intptr_t style_at(SciteHost *host, const std::string &src,
                  const std::string &needle) {
  const size_t pos = src.find(needle);
  CHECK(pos != std::string::npos);
  if (pos == std::string::npos) {
    return -1;
  }
  intptr_t style = -1;
  CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciGetStyleAt, pos, 0,
                                &style) == SCITE_OK);
  return style;
}

intptr_t fold_level_of_line(SciteHost *host, intptr_t line) {
  intptr_t level = -1;
  CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciGetFoldLevel,
                                static_cast<uintptr_t>(line), 0,
                                &level) == SCITE_OK);
  return level;
}

struct ScopedTempDir {
  fs::path root;
  explicit ScopedTempDir(const std::string &prefix) {
    root = fs::temp_directory_path() /
           (prefix + "-" + std::to_string(std::rand()));
    fs::remove_all(root);
    fs::create_directories(root);
  }
  ~ScopedTempDir() {
    std::error_code ec;
    fs::remove_all(root, ec);
  }
};

void test_slice_1_lifecycle_and_guards() {
  std::cout << "[Slice 1] lifecycle, ABI mismatch, null args, wrong-thread\n";

  SciteHost *host = nullptr;
  CHECK(scite_host_create(nullptr, &host) == SCITE_ERR_INVALID_ARG);
  SciteHostConfig valid_cfg = make_config();
  CHECK(scite_host_create(&valid_cfg, nullptr) == SCITE_ERR_INVALID_ARG);

  SciteHostConfig bad_ver = make_config();
  bad_ver.abi_version = SCITE_HOST_ABI_VERSION + 99u;
  CHECK(scite_host_create(&bad_ver, &host) == SCITE_ERR_ABI_MISMATCH);
  CHECK(host == nullptr);

  SciteHostConfig bad_size = make_config();
  bad_size.struct_size = sizeof(SciteHostConfig) - 1u;
  CHECK(scite_host_create(&bad_size, &host) == SCITE_ERR_ABI_MISMATCH);
  CHECK(host == nullptr);

  CHECK(scite_host_create(&valid_cfg, &host) == SCITE_OK);
  CHECK(host != nullptr);
  const char *err = scite_host_last_error(host);
  CHECK(err != nullptr && err[0] == '\0');

  // Invalid arg sets last_error without throwing
  CHECK(scite_host_get_property(host, nullptr, nullptr, 0, nullptr) ==
        SCITE_ERR_INVALID_ARG);
  err = scite_host_last_error(host);
  CHECK(err != nullptr && err[0] != '\0');

  // Stubbed functions from later tickets return SCITE_ERR_UNSUPPORTED
  bool found = false;
  CHECK(scite_host_find_text(host, nullptr, &found) == SCITE_ERR_UNSUPPORTED);
  CHECK(scite_host_save_session(host, "/tmp/unused.session") ==
        SCITE_ERR_UNSUPPORTED);
  CHECK(scite_host_open_dialog(host) == SCITE_ERR_UNSUPPORTED);

  // Off-main-thread rejection
  SciteStatus bg_status = SCITE_OK;
  std::thread worker([&]() {
    bg_status = scite_host_reload_properties(host);
  });
  worker.join();
  CHECK(bg_status == SCITE_ERR_WRONG_THREAD);

  scite_host_destroy(nullptr);
  scite_host_destroy(host);
}

void test_slice_2_homes_and_properties() {
  std::cout << "[Slice 2] SciTE++ home dirs, $SciTE_HOME/$SciTE_USERHOME, "
               "spaces/++, properties loading\n";

  // 1. Default homes never point at org.scintilla.SciTE
  set_env("SciTE_HOME", nullptr);
  set_env("SciTE_USERHOME", nullptr);
  {
    SciteHost *host = nullptr;
    SciteHostConfig cfg = make_config();
    CHECK(scite_host_create(&cfg, &host) == SCITE_OK);
    const std::string def_home = get_property_str(host, "SciteDefaultHome");
    const std::string usr_home = get_property_str(host, "SciteUserHome");
    CHECK(!def_home.empty());
    CHECK(!usr_home.empty());
    CHECK(def_home.find("SciTE++") != std::string::npos);
    CHECK(usr_home.find("SciTE++") != std::string::npos);
    CHECK(def_home.find("org.scintilla.SciTE") == std::string::npos);
    CHECK(usr_home.find("org.scintilla.SciTE") == std::string::npos);
    scite_host_destroy(host);
  }

  // 2. Env overrides with spaces and "++" in directory paths
  ScopedTempDir tmp("scitepp-homes");
  const fs::path env_default_home = tmp.root / "SciTE++ Global Home";
  const fs::path env_user_home = tmp.root / "SciTE++ User Home";
  const fs::path cfg_user_home = tmp.root / "SciTE++ Explicit User";

  write_file(env_default_home / "SciTEGlobal.properties",
             "compat.base=from-global\n"
             "compat.override=global-value\n"
             "compat.greeting=hello-$(compat.base)\n"
             "import custom_lang\n");
  write_file(env_default_home / "custom_lang.properties",
             "compat.lang=loaded-from-lang-prop\n");
  write_file(env_user_home / "SciTEUser.properties",
             "compat.override=user-env-value\n"
             "compat.user_only=yes-env\n");
  write_file(cfg_user_home / "SciTEUser.properties",
             "compat.override=user-config-value\n");

  const std::string env_def_s = env_default_home.string();
  const std::string env_usr_s = env_user_home.string();
  const std::string cfg_usr_s = cfg_user_home.string();

  set_env("SciTE_HOME", env_def_s.c_str());
  set_env("SciTE_USERHOME", env_usr_s.c_str());
  {
    SciteHost *host = nullptr;
    SciteHostConfig cfg = make_config();
    CHECK(scite_host_create(&cfg, &host) == SCITE_OK);
    CHECK(get_property_str(host, "SciteDefaultHome") == env_def_s);
    CHECK(get_property_str(host, "SciteUserHome") == env_usr_s);
    CHECK(get_property_str(host, "compat.base") == "from-global");
    CHECK(get_property_str(host, "compat.override") == "user-env-value");
    CHECK(get_property_str(host, "compat.greeting") == "hello-from-global");
    CHECK(get_property_str(host, "compat.lang") == "loaded-from-lang-prop");
    CHECK(get_property_str(host, "compat.user_only") == "yes-env");

    // Buffer-too-small check returns SCITE_ERR_INVALID_ARG with required size
    char tiny[4]{};
    size_t needed = 0;
    CHECK(scite_host_get_property(host, "compat.override", tiny, sizeof(tiny),
                                  &needed) == SCITE_ERR_INVALID_ARG);
    CHECK(needed == std::string("user-env-value").size() + 1);

    // Modify user properties and verify reload_properties picks it up
    write_file(env_user_home / "SciTEUser.properties",
               "compat.override=reloaded-user-value\n");
    CHECK(scite_host_reload_properties(host) == SCITE_OK);
    CHECK(get_property_str(host, "compat.override") == "reloaded-user-value");

    scite_host_destroy(host);
  }

  // 3. Explicit config->user_home_utf8 beats $SciTE_USERHOME
  {
    SciteHost *host = nullptr;
    SciteHostConfig cfg = make_config(nullptr, cfg_usr_s.c_str());
    CHECK(scite_host_create(&cfg, &host) == SCITE_OK);
    CHECK(get_property_str(host, "SciteDefaultHome") == env_def_s);
    CHECK(get_property_str(host, "SciteUserHome") == cfg_usr_s);
    CHECK(get_property_str(host, "compat.override") == "user-config-value");
    scite_host_destroy(host);
  }

  set_env("SciTE_HOME", nullptr);
  set_env("SciTE_USERHOME", nullptr);
}

void test_slice_3_buffers_and_borrowed_events() {
  std::cout << "[Slice 3] buffer open/edit/save/switch/close & borrowed events\n";

  ScopedTempDir tmp("scitepp-bufs");
  const fs::path file_a = tmp.root / "Sample Dir++" / "alpha file.txt";
  const fs::path file_b = tmp.root / "Sample Dir++" / "beta.txt";
  fs::create_directories(file_a.parent_path());
  write_file(file_b, "beta-content\n");

  OwnedEventLog log;
  SciteHost *host = nullptr;
  SciteHostConfig cfg = make_config(nullptr, nullptr, &OwnedEventLog::callback, &log);
  CHECK(scite_host_create(&cfg, &host) == SCITE_OK);
  CHECK(log.tab_list_events >= 1);
  CHECK(log.active_buf_events >= 1);

  // Edit initial buffer and save_as to a path with spaces and "++"
  CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciSetText, 0,
                                reinterpret_cast<intptr_t>("alpha-v1\n"),
                                nullptr) == SCITE_OK);
  CHECK(log.dirty_events >= 1);
  CHECK(log.last_dirty == true);

  CHECK(scite_host_save_as_path(host, file_a.string().c_str()) == SCITE_OK);
  CHECK(read_file(file_a) == "alpha-v1\n");
  CHECK(log.last_active_buf.path == file_a.string());
  CHECK(log.last_active_buf.dirty == false);

  // Modify and save in place
  CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciSetText, 0,
                                reinterpret_cast<intptr_t>("alpha-v2\n"),
                                nullptr) == SCITE_OK);
  CHECK(scite_host_save(host) == SCITE_OK);
  CHECK(read_file(file_a) == "alpha-v2\n");

  // Open second buffer (verify multi-buffer works via buffers property or new)
  CHECK(scite_host_open_path(host, file_b.string().c_str()) == SCITE_OK);
  CHECK(get_editor_text(host) == "beta-content\n");

  // Missing file returns SCITE_ERR_IO and emits SCITE_EV_ERROR
  const size_t errors_before = log.error_events;
  CHECK(scite_host_open_path(host, (tmp.root / "missing.txt").string().c_str()) ==
        SCITE_ERR_IO);
  CHECK(log.error_events == errors_before + 1);
  CHECK(log.last_error_code == SCITE_ERR_IO);
  CHECK(!log.last_error_msg.empty());

  // Close current buffer
  CHECK(scite_host_close_buffer(host, 0) == SCITE_OK);
  scite_host_destroy(host);
}

void test_slice_4_three_language_lexilla(const char *scite_props_dir) {
  std::cout << "[Slice 4] C++, Python, Rust lexing, styles, and fold levels\n";

  ScopedTempDir tmp("scitepp-lex");
  const fs::path user_home = tmp.root / "SciTE++ User";
  // Enable rust.properties (listed in upstream SciTEGlobal.properties imports.exclude).
  write_file(user_home / "SciTEUser.properties",
             "buffers=10\n"
             "fold=1\n"
             "imports.exclude=\n");

  const std::string user_home_s = user_home.string();
  OwnedEventLog log;
  SciteHost *host = nullptr;
  SciteHostConfig cfg = make_config(scite_props_dir, user_home_s.c_str(),
                                    &OwnedEventLog::callback, &log);
  CHECK(scite_host_create(&cfg, &host) == SCITE_OK);

  // Verify wOutput uses upstream errorlist lexer
  CHECK(get_lexer_language(host, SCITE_PANE_OUTPUT) == "errorlist");

  // --- C++ ---
  const std::string cpp_src =
      "// note\n"
      "int main() {\n"
      "    const char *s = \"hi\";\n"
      "    return 42;\n"
      "}\n";
  const fs::path cpp_file = tmp.root / "sample.cpp";
  write_file(cpp_file, cpp_src);
  CHECK(scite_host_open_path(host, cpp_file.string().c_str()) == SCITE_OK);
  CHECK(get_lexer_language(host, SCITE_PANE_EDITOR) == "cpp");
  CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciColourise, 0, -1,
                                nullptr) == SCITE_OK);
  CHECK(style_at(host, cpp_src, "// note") == kCppCommentLine);
  CHECK(style_at(host, cpp_src, "int ") == kCppWord);
  CHECK(style_at(host, cpp_src, "\"hi\"") == kCppString);
  CHECK(style_at(host, cpp_src, "42") == kCppNumber);
  CHECK((fold_level_of_line(host, 1) & kFoldLevelHeaderFlag) != 0);
  CHECK((fold_level_of_line(host, 2) & kFoldLevelNumberMask) > kFoldLevelBase);

  // --- Python ---
  const std::string py_src =
      "# note\n"
      "def greet():\n"
      "    x = 42\n"
      "    return \"hi\"\n";
  CHECK(scite_host_new_buffer(host) == SCITE_OK);
  CHECK(scite_host_set_language(host, "Python") == SCITE_OK);
  CHECK(get_lexer_language(host, SCITE_PANE_EDITOR) == "python");
  set_editor_text_and_colourise(host, py_src);
  CHECK(style_at(host, py_src, "# note") == kPyCommentLine);
  CHECK(style_at(host, py_src, "def ") == kPyWord);
  CHECK(style_at(host, py_src, "42") == kPyNumber);
  CHECK(style_at(host, py_src, "\"hi\"") == kPyString);
  CHECK((fold_level_of_line(host, 1) & kFoldLevelHeaderFlag) != 0);
  CHECK((fold_level_of_line(host, 2) & kFoldLevelNumberMask) > kFoldLevelBase);

  // --- Rust ---
  const std::string rs_src =
      "// note\n"
      "fn main() {\n"
      "    let x = 42;\n"
      "    let s = \"hi\";\n"
      "}\n";
  const fs::path rs_file = tmp.root / "sample.rs";
  write_file(rs_file, rs_src);
  CHECK(scite_host_open_path(host, rs_file.string().c_str()) == SCITE_OK);
  CHECK(get_lexer_language(host, SCITE_PANE_EDITOR) == "rust");
  CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciColourise, 0, -1,
                                nullptr) == SCITE_OK);
  CHECK(style_at(host, rs_src, "// note") == kRustCommentLine);
  CHECK(style_at(host, rs_src, "fn ") == kRustWord);
  CHECK(style_at(host, rs_src, "42") == kRustNumber);
  CHECK(style_at(host, rs_src, "\"hi\"") == kRustString);
  CHECK((fold_level_of_line(host, 1) & kFoldLevelHeaderFlag) != 0);
  CHECK((fold_level_of_line(host, 2) & kFoldLevelNumberMask) > kFoldLevelBase);

  // Explicit set_language("C++") override on untitled buffer
  CHECK(scite_host_new_buffer(host) == SCITE_OK);
  CHECK(scite_host_set_language(host, "C++") == SCITE_OK);
  CHECK(get_lexer_language(host, SCITE_PANE_EDITOR) == "cpp");

  // Unknown language rejected cleanly
  CHECK(scite_host_set_language(host, "definitely_not_a_lexer_xyz") ==
        SCITE_ERR_INVALID_ARG);

  // Verify position helper was not violated
  intptr_t line2_pos = 0;
  set_editor_text_and_colourise(host, cpp_src);
  CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciPositionFromLine,
                                2, 0, &line2_pos) == SCITE_OK);
  CHECK(line2_pos > 0);

  scite_host_destroy(host);
}

} // namespace

int main(int argc, char **argv) {
  std::cout << std::unitbuf;
  const char *scite_props_dir = (argc >= 2) ? argv[1] : nullptr;
  test_slice_1_lifecycle_and_guards();
  test_slice_2_homes_and_properties();
  test_slice_3_buffers_and_borrowed_events();
  if (scite_props_dir && scite_props_dir[0] != '\0') {
    test_slice_4_three_language_lexilla(scite_props_dir);
  } else {
    std::cerr << "FAIL: missing scite/src properties directory argument\n";
    ++g_failures;
  }

  if (g_failures > 0) {
    std::cerr << g_failures << " check(s) failed\n";
    return 1;
  }
  std::cout << "ALL CHECKS PASSED\n";
  return 0;
}
