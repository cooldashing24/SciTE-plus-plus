#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <csignal>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <thread>
#include <utility>
#include <vector>
#include <unistd.h>

#include "editor_api.h"
#include "editor_events.h"

namespace fs = std::filesystem;

namespace {

// Standard Scintilla message IDs (from scintilla/include/Scintilla.h).
constexpr uint32_t kSciGetLength = 2006;
constexpr uint32_t kSciGetCurrentPos = 2008;
constexpr uint32_t kSciGetStyleAt = 2010;
constexpr uint32_t kSciGotoPos = 2025;
constexpr uint32_t kSciGetViewWS = 2020;
constexpr uint32_t kSciMarkerAdd = 2043;
constexpr uint32_t kSciMarkerGet = 2046;
constexpr uint32_t kSciGetTabWidth = 2121;
constexpr uint32_t kSciGetUseTabs = 2125;
constexpr uint32_t kSciGetIndentationGuides = 2133;
constexpr uint32_t kSciGetReadOnly = 2140;
constexpr uint32_t kSciGetSelectionStart = 2143;
constexpr uint32_t kSciGetSelectionEnd = 2145;
constexpr uint32_t kSciSetSel = 2160;
constexpr uint32_t kSciLineFromPosition = 2166;
constexpr uint32_t kSciPositionFromLine = 2167;
constexpr uint32_t kSciSetText = 2181;
constexpr uint32_t kSciGetText = 2182;
constexpr uint32_t kSciGetFoldLevel = 2223;
constexpr uint32_t kSciGetFoldExpanded = 2230;
constexpr uint32_t kSciToggleFold = 2231;
constexpr uint32_t kSciGetMarginWidthN = 2243;
constexpr uint32_t kSciGetWrapMode = 2269;
constexpr uint32_t kSciGetViewEOL = 2355;
constexpr uint32_t kSciColourise = 4003;
constexpr uint32_t kSciGetLexerLanguage = 4012;
constexpr uint32_t kSciGetEOLMode = 2030;

// SciTE command IDs (from third_party/scite/src/SciTE.h).
constexpr int32_t kIdmSplitVertical = 401;
constexpr int32_t kIdmViewSpace = 402;
constexpr int32_t kIdmViewEOL = 403;
constexpr int32_t kIdmViewGuides = 404;
constexpr int32_t kIdmSelMargin = 405;
constexpr int32_t kIdmFoldMargin = 406;
constexpr int32_t kIdmLineNumberMargin = 407;
constexpr int32_t kIdmViewToolbar = 408;
constexpr int32_t kIdmToggleOutput = 409;
constexpr int32_t kIdmViewTabbar = 410;
constexpr int32_t kIdmViewStatusbar = 411;
constexpr int32_t kIdmWrap = 414;
constexpr int32_t kIdmWrapOutput = 415;
constexpr int32_t kIdmReadOnly = 416;
constexpr int32_t kIdmClearOutput = 420;
constexpr int32_t kIdmEolCRLF = 430;
constexpr int32_t kIdmEolCR = 431;
constexpr int32_t kIdmEolLF = 432;
constexpr int32_t kIdmMonoFont = 450;
constexpr int32_t kIdmBuffer = 1200;
constexpr int32_t kIdmLanguage = 1400;

constexpr intptr_t kBookmarkMask = (1 << 1); // SciTEBase::markerBookmark = 1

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

  size_t cursor_events = 0;
  SciteCursorStatusPayload last_cursor{};

  size_t chrome_events = 0;
  SciteChromeVisibilityPayload last_chrome{};

  size_t menu_state_events = 0;
  std::map<int32_t, SciteMenuStatePayload> menu_states;

  size_t error_events = 0;
  SciteStatus last_error_code = SCITE_OK;
  std::string last_error_msg;

  std::vector<std::pair<bool, std::string>> job_states;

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
    case SCITE_EV_CURSOR_STATUS:
      ++self->cursor_events;
      self->last_cursor = ev->data.cursor_status;
      break;
    case SCITE_EV_CHROME_VISIBILITY:
      ++self->chrome_events;
      self->last_chrome = ev->data.chrome_visibility;
      break;
    case SCITE_EV_MENU_STATE_CHANGED:
      ++self->menu_state_events;
      self->menu_states[ev->data.menu_state.menu_id] = ev->data.menu_state;
      break;
    case SCITE_EV_JOB_STATE_CHANGED:
      self->job_states.emplace_back(
          ev->data.job_state.running,
          ev->data.job_state.command_label ? ev->data.job_state.command_label
                                           : "");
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
    static std::atomic<uint64_t> counter{0};
    root = fs::temp_directory_path() /
           (prefix + "-" + std::to_string(static_cast<long>(::getpid())) +
            "-" + std::to_string(counter.fetch_add(1, std::memory_order_relaxed)));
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

intptr_t get_sel_start(SciteHost *host) {
  intptr_t pos = -1;
  CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciGetSelectionStart,
                                0, 0, &pos) == SCITE_OK);
  return pos;
}

intptr_t get_sel_end(SciteHost *host) {
  intptr_t pos = -1;
  CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciGetSelectionEnd, 0,
                                0, &pos) == SCITE_OK);
  return pos;
}

void set_sel(SciteHost *host, intptr_t anchor, intptr_t caret) {
  CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciSetSel,
                                static_cast<uintptr_t>(anchor), caret,
                                nullptr) == SCITE_OK);
}

void test_slice_5_find_text(const char *scite_props_dir) {
  std::cout << "[Slice 5] scite_host_find_text (case, whole-word, word-start, "
               "regex, wrap, up, unslash, not-found)\n";

  OwnedEventLog log;
  SciteHost *host = nullptr;
  SciteHostConfig cfg = make_config(scite_props_dir, nullptr,
                                    &OwnedEventLog::callback, &log);
  CHECK(scite_host_create(&cfg, &host) == SCITE_OK);

  // Null / empty arg checks
  bool found = true;
  SciteFindParams empty_params{};
  CHECK(scite_host_find_text(host, nullptr, &found) == SCITE_ERR_INVALID_ARG);
  CHECK(scite_host_find_text(host, &empty_params, &found) ==
        SCITE_ERR_INVALID_ARG);
  empty_params.find_text = "";
  CHECK(scite_host_find_text(host, &empty_params, &found) ==
        SCITE_ERR_INVALID_ARG);
  empty_params.find_text = "abc";
  CHECK(scite_host_find_text(host, &empty_params, nullptr) ==
        SCITE_ERR_INVALID_ARG);

  // Off-main-thread check
  SciteStatus bg_status = SCITE_OK;
  std::thread worker([&]() {
    bool bg_found = false;
    bg_status = scite_host_find_text(host, &empty_params, &bg_found);
  });
  worker.join();
  CHECK(bg_status == SCITE_ERR_WRONG_THREAD);

  const size_t errors_before = log.error_events;
  const std::string doc =
      "Alpha scatter cat caterpillar alpha\n"
      "item123 a\tb end\n";
  set_editor_text_and_colourise(host, doc);

  // Case-insensitive finds "Alpha" at 0
  set_sel(host, 0, 0);
  SciteFindParams p{};
  p.find_text = "alpha";
  p.match_case = false;
  p.wrap_around = false;
  CHECK(scite_host_find_text(host, &p, &found) == SCITE_OK);
  CHECK(found == true);
  CHECK(get_sel_start(host) == 0);
  CHECK(get_sel_end(host) == 5);

  // Case-sensitive skips "Alpha" and matches "alpha" at 30
  set_sel(host, 0, 0);
  p.match_case = true;
  CHECK(scite_host_find_text(host, &p, &found) == SCITE_OK);
  CHECK(found == true);
  CHECK(get_sel_start(host) == static_cast<intptr_t>(doc.find("alpha")));
  CHECK(get_sel_end(host) == get_sel_start(host) + 5);

  // Whole-word skips "scatter" and "caterpillar", finds standalone "cat"
  set_sel(host, 0, 0);
  p = {};
  p.find_text = "cat";
  p.whole_word = true;
  CHECK(scite_host_find_text(host, &p, &found) == SCITE_OK);
  CHECK(found == true);
  CHECK(get_sel_start(host) == static_cast<intptr_t>(doc.find(" cat ") + 1));
  CHECK(get_sel_end(host) == get_sel_start(host) + 3);

  // Word-start skips "scatter", matches "cat", then "caterpillar"
  set_sel(host, 0, 0);
  p = {};
  p.find_text = "cat";
  p.word_start = true;
  CHECK(scite_host_find_text(host, &p, &found) == SCITE_OK);
  CHECK(found == true);
  CHECK(get_sel_start(host) == static_cast<intptr_t>(doc.find(" cat ") + 1));
  CHECK(scite_host_find_text(host, &p, &found) == SCITE_OK);
  CHECK(found == true);
  CHECK(get_sel_start(host) ==
        static_cast<intptr_t>(doc.find("caterpillar")));

  // Wrap-around off vs on
  set_sel(host, static_cast<intptr_t>(doc.size()),
          static_cast<intptr_t>(doc.size()));
  p = {};
  p.find_text = "Alpha";
  p.match_case = true;
  p.wrap_around = false;
  CHECK(scite_host_find_text(host, &p, &found) == SCITE_OK);
  CHECK(found == false);

  p.wrap_around = true;
  CHECK(scite_host_find_text(host, &p, &found) == SCITE_OK);
  CHECK(found == true);
  CHECK(get_sel_start(host) == 0);

  // Search up from end finds last "alpha" (case-insensitive)
  set_sel(host, static_cast<intptr_t>(doc.size()),
          static_cast<intptr_t>(doc.size()));
  p = {};
  p.find_text = "alpha";
  p.search_up = true;
  CHECK(scite_host_find_text(host, &p, &found) == SCITE_OK);
  CHECK(found == true);
  CHECK(get_sel_start(host) == static_cast<intptr_t>(doc.rfind("alpha")));

  // Regex match
  set_sel(host, 0, 0);
  p = {};
  p.find_text = "item[0-9]+";
  p.reg_exp = true;
  CHECK(scite_host_find_text(host, &p, &found) == SCITE_OK);
  CHECK(found == true);
  CHECK(get_sel_start(host) == static_cast<intptr_t>(doc.find("item123")));
  CHECK(get_sel_end(host) == get_sel_start(host) + 7);

  // Transform backslash (\t)
  set_sel(host, 0, 0);
  p = {};
  p.find_text = "a\\tb";
  p.transform_backslash = true;
  CHECK(scite_host_find_text(host, &p, &found) == SCITE_OK);
  CHECK(found == true);
  CHECK(get_sel_start(host) == static_cast<intptr_t>(doc.find("a\tb")));
  CHECK(get_sel_end(host) == get_sel_start(host) + 3);

  // Not-found returns SCITE_OK with found == false and no error event
  set_sel(host, 0, 0);
  p = {};
  p.find_text = "definitely-absent-token";
  CHECK(scite_host_find_text(host, &p, &found) == SCITE_OK);
  CHECK(found == false);
  CHECK(log.error_events == errors_before);

  scite_host_destroy(host);
}

void test_slice_6_replace_text(const char *scite_props_dir) {
  std::cout << "[Slice 6] scite_host_replace_text (single, replace-all, "
               "whole-word, regex, unslash, in-selection, not-found)\n";

  SciteHost *host = nullptr;
  SciteHostConfig cfg = make_config(scite_props_dir, nullptr);
  CHECK(scite_host_create(&cfg, &host) == SCITE_OK);

  int32_t count = -1;
  SciteFindParams p{};
  CHECK(scite_host_replace_text(host, nullptr, &count) == SCITE_ERR_INVALID_ARG);
  CHECK(scite_host_replace_text(host, &p, &count) == SCITE_ERR_INVALID_ARG);
  p.find_text = "";
  CHECK(scite_host_replace_text(host, &p, &count) == SCITE_ERR_INVALID_ARG);

  // Off-main-thread rejection
  p.find_text = "foo";
  p.replace_text = "bar";
  SciteStatus bg_status = SCITE_OK;
  std::thread worker([&]() {
    int32_t bg_count = 0;
    bg_status = scite_host_replace_text(host, &p, &bg_count);
  });
  worker.join();
  CHECK(bg_status == SCITE_ERR_WRONG_THREAD);

  // Single replace (replaces only first occurrence, exact count 1)
  set_editor_text_and_colourise(host, "foo Foo foo");
  set_sel(host, 0, 0);
  p = {};
  p.find_text = "foo";
  p.replace_text = "baz";
  p.match_case = true;
  p.wrap_around = true;
  p.replace_all = false;
  CHECK(scite_host_replace_text(host, &p, &count) == SCITE_OK);
  CHECK(count == 1);
  CHECK(get_editor_text(host) == "baz Foo foo");

  // Single replace not found -> SCITE_OK, count 0
  p.find_text = "missing";
  CHECK(scite_host_replace_text(host, &p, &count) == SCITE_OK);
  CHECK(count == 0);
  CHECK(get_editor_text(host) == "baz Foo foo");

  // Single replace with in_selection=true returns SCITE_ERR_UNSUPPORTED
  p = {};
  p.find_text = "foo";
  p.replace_text = "QUX";
  p.replace_all = false;
  p.in_selection = true;
  CHECK(scite_host_replace_text(host, &p, &count) == SCITE_ERR_UNSUPPORTED);

  // Single replace with search_up=true replaces occurrence before caret
  set_editor_text_and_colourise(host, "one two one end");
  set_sel(host, 15, 15);
  p = {};
  p.find_text = "one";
  p.replace_text = "ONE";
  p.search_up = true;
  p.wrap_around = false;
  p.replace_all = false;
  CHECK(scite_host_replace_text(host, &p, &count) == SCITE_OK);
  CHECK(count == 1);
  CHECK(get_editor_text(host) == "one two ONE end");

  // Replace-all with nullptr replace_text deletes matches
  set_editor_text_and_colourise(host, "a-b-c-");
  set_sel(host, 0, 0);
  p = {};
  p.find_text = "-";
  p.replace_text = nullptr;
  p.wrap_around = true;
  p.replace_all = true;
  CHECK(scite_host_replace_text(host, &p, &count) == SCITE_OK);
  CHECK(count == 3);
  CHECK(get_editor_text(host) == "abc");

  // Whole-word replace-all leaves "scatter" untouched
  set_editor_text_and_colourise(host, "cat scatter CAT cat");
  set_sel(host, 0, 0);
  p = {};
  p.find_text = "cat";
  p.replace_text = "dog";
  p.match_case = false;
  p.whole_word = true;
  p.wrap_around = true;
  p.replace_all = true;
  CHECK(scite_host_replace_text(host, &p, &count) == SCITE_OK);
  CHECK(count == 3);
  CHECK(get_editor_text(host) == "dog scatter dog dog");

  // Replace-all with wrap_around=false replaces only from caret to end
  const std::string wrap_doc = "xx 1 xx 2 xx";
  set_editor_text_and_colourise(host, wrap_doc);
  set_sel(host, 3, 3);
  p = {};
  p.find_text = "xx";
  p.replace_text = "YY";
  p.wrap_around = false;
  p.replace_all = true;
  CHECK(scite_host_replace_text(host, &p, &count) == SCITE_OK);
  CHECK(count == 2);
  CHECK(get_editor_text(host) == "xx 1 YY 2 YY");

  // Regex replace-all with capture groups (classic SciTE/Scintilla syntax)
  set_editor_text_and_colourise(host, "a=1 b=22 c=333");
  set_sel(host, 0, 0);
  p = {};
  p.find_text = "\\([a-z]+\\)=\\([0-9]+\\)";
  p.replace_text = "\\2:\\1";
  p.reg_exp = true;
  p.wrap_around = true;
  p.replace_all = true;
  CHECK(scite_host_replace_text(host, &p, &count) == SCITE_OK);
  CHECK(count == 3);
  CHECK(get_editor_text(host) == "1:a 22:b 333:c");

  // Transform backslash replace-all
  set_editor_text_and_colourise(host, "1\t2\t3");
  set_sel(host, 0, 0);
  p = {};
  p.find_text = "\\t";
  p.replace_text = "  ";
  p.transform_backslash = true;
  p.wrap_around = true;
  p.replace_all = true;
  CHECK(scite_host_replace_text(host, &p, &count) == SCITE_OK);
  CHECK(count == 2);
  CHECK(get_editor_text(host) == "1  2  3");

  // In-selection replace-all (only replaces inside selection)
  const std::string sel_doc = "foo [foo foo] foo";
  set_editor_text_and_colourise(host, sel_doc);
  set_sel(host, static_cast<intptr_t>(sel_doc.find('[')),
          static_cast<intptr_t>(sel_doc.find(']') + 1));
  p = {};
  p.find_text = "foo";
  p.replace_text = "BAR";
  p.replace_all = true;
  p.in_selection = true;
  CHECK(scite_host_replace_text(host, &p, &count) == SCITE_OK);
  CHECK(count == 2);
  CHECK(get_editor_text(host) == "foo [BAR BAR] foo");

  // In-selection with empty selection returns SCITE_OK and 0 replacements
  set_sel(host, 0, 0);
  CHECK(scite_host_replace_text(host, &p, &count) == SCITE_OK);
  CHECK(count == 0);
  CHECK(get_editor_text(host) == "foo [BAR BAR] foo");

  // out_count == nullptr is permitted
  p.in_selection = false;
  p.wrap_around = true;
  CHECK(scite_host_replace_text(host, &p, nullptr) == SCITE_OK);
  CHECK(get_editor_text(host) == "BAR [BAR BAR] BAR");

  scite_host_destroy(host);
}

intptr_t get_caret_pos(SciteHost *host) {
  intptr_t pos = -1;
  CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciGetCurrentPos, 0,
                                0, &pos) == SCITE_OK);
  return pos;
}

intptr_t get_fold_expanded(SciteHost *host, intptr_t line) {
  intptr_t expanded = -1;
  CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciGetFoldExpanded,
                                static_cast<uintptr_t>(line), 0,
                                &expanded) == SCITE_OK);
  return expanded;
}

intptr_t get_marker_mask(SciteHost *host, intptr_t line) {
  intptr_t mask = 0;
  CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciMarkerGet,
                                static_cast<uintptr_t>(line), 0,
                                &mask) == SCITE_OK);
  return mask;
}

void test_slice_7_session_round_trip(const char *scite_props_dir) {
  std::cout << "[Slice 7] scite_host_save_session / scite_host_load_session "
               "round-trip (paths, active tab, caret, bookmarks, folds)\n";

  ScopedTempDir tmp("scitepp-session");
  const fs::path work_dir = tmp.root / "Sample Dir++";
  const fs::path file_0 = work_dir / "first file.cpp";
  const fs::path file_1 = work_dir / "second file.py";
  const fs::path session_file = work_dir / "my workspace++.session";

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
  write_file(file_0, cpp_src);
  write_file(file_1, py_src);

  const intptr_t file_0_caret =
      static_cast<intptr_t>(cpp_src.find("return 2;"));
  const intptr_t file_1_caret =
      static_cast<intptr_t>(py_src.find("return msg"));

  // Host A: open files, set caret/bookmarks/folds, activate buffer 0, save
  {
    SciteHost *host = nullptr;
    SciteHostConfig cfg = make_config(scite_props_dir, nullptr);
    CHECK(scite_host_create(&cfg, &host) == SCITE_OK);

    // Arg / IO / thread checks
    CHECK(scite_host_save_session(host, nullptr) == SCITE_ERR_INVALID_ARG);
    CHECK(scite_host_save_session(host, "") == SCITE_ERR_INVALID_ARG);
    CHECK(scite_host_load_session(host, nullptr) == SCITE_ERR_INVALID_ARG);
    CHECK(scite_host_load_session(host, "") == SCITE_ERR_INVALID_ARG);
    CHECK(scite_host_load_session(
              host, (work_dir / "missing.session").string().c_str()) ==
          SCITE_ERR_IO);
    CHECK(scite_host_save_session(
              host, (work_dir / "no_such_dir" / "bad.session").string().c_str()) ==
          SCITE_ERR_IO);

    // Existing read-only session file returns SCITE_ERR_IO and stays intact
    const fs::path ro_session = work_dir / "readonly.session";
    write_file(ro_session, "original-session-content\n");
    fs::permissions(ro_session,
                    fs::perms::owner_read | fs::perms::group_read |
                        fs::perms::others_read,
                    fs::perm_options::replace);
    CHECK(scite_host_save_session(host, ro_session.string().c_str()) ==
          SCITE_ERR_IO);
    CHECK(read_file(ro_session) == "original-session-content\n");
    fs::permissions(ro_session, fs::perms::owner_write, fs::perm_options::add);

    SciteStatus bg_save = SCITE_OK;
    SciteStatus bg_load = SCITE_OK;
    std::thread worker([&]() {
      bg_save = scite_host_save_session(host, session_file.string().c_str());
      bg_load = scite_host_load_session(host, session_file.string().c_str());
    });
    worker.join();
    CHECK(bg_save == SCITE_ERR_WRONG_THREAD);
    CHECK(bg_load == SCITE_ERR_WRONG_THREAD);

    // Open buffer 0 (.cpp), bookmark line 5, fold line 1 (alpha), set caret on line 6
    CHECK(scite_host_open_path(host, file_0.string().c_str()) == SCITE_OK);
    CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciColourise, 0, -1,
                                  nullptr) == SCITE_OK);
    CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciMarkerAdd, 5, 1,
                                  nullptr) == SCITE_OK);
    CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciToggleFold, 1, 0,
                                  nullptr) == SCITE_OK);
    CHECK(get_fold_expanded(host, 1) == 0);
    CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciGotoPos,
                                  static_cast<uintptr_t>(file_0_caret), 0,
                                  nullptr) == SCITE_OK);

    // Open buffer 1 (.py), bookmark line 1, fold line 0 (greet), set caret
    CHECK(scite_host_open_path(host, file_1.string().c_str()) == SCITE_OK);
    CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciColourise, 0, -1,
                                  nullptr) == SCITE_OK);
    CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciMarkerAdd, 1, 1,
                                  nullptr) == SCITE_OK);
    CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciToggleFold, 0, 0,
                                  nullptr) == SCITE_OK);
    CHECK(get_fold_expanded(host, 0) == 0);
    CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciGotoPos,
                                  static_cast<uintptr_t>(file_1_caret), 0,
                                  nullptr) == SCITE_OK);

    // Switch back to buffer 0 so active index != last buffer
    CHECK(scite_host_activate_buffer(host, 0) == SCITE_OK);
    CHECK(scite_host_save_session(host, session_file.string().c_str()) ==
          SCITE_OK);
    CHECK(fs::exists(session_file));

    scite_host_destroy(host);
  }

  // Fresh Host B: load session and verify every restored attribute via C ABI
  {
    OwnedEventLog log;
    SciteHost *host = nullptr;
    SciteHostConfig cfg = make_config(scite_props_dir, nullptr,
                                      &OwnedEventLog::callback, &log);
    CHECK(scite_host_create(&cfg, &host) == SCITE_OK);

    const size_t tabs_before = log.tab_list_events;
    const size_t active_before = log.active_buf_events;
    CHECK(scite_host_load_session(host, session_file.string().c_str()) ==
          SCITE_OK);
    CHECK(log.tab_list_events > tabs_before);
    CHECK(log.active_buf_events > active_before);

    CHECK(log.last_tab_count == 2);
    CHECK(log.last_active_index == 0);
    if (log.last_tab_paths.size() == 2) {
      CHECK(log.last_tab_paths[0] == file_0.string());
      CHECK(log.last_tab_paths[1] == file_1.string());
    }
    CHECK(log.last_active_buf.path == file_0.string());

    // Buffer 0 restored caret, bookmark, fold
    CHECK(get_caret_pos(host) == file_0_caret);
    CHECK((get_marker_mask(host, 5) & kBookmarkMask) != 0);
    CHECK(get_fold_expanded(host, 1) == 0);

    // Buffer 1 restored caret, bookmark, fold
    CHECK(scite_host_activate_buffer(host, 1) == SCITE_OK);
    CHECK(log.last_active_buf.path == file_1.string());
    CHECK(get_caret_pos(host) == file_1_caret);
    CHECK((get_marker_mask(host, 1) & kBookmarkMask) != 0);
    CHECK(get_fold_expanded(host, 0) == 0);

    scite_host_destroy(host);
  }
}

void test_slice_8_cursor_status_events(const char *scite_props_dir) {
  std::cout << "[Slice 8] SCITE_EV_CURSOR_STATUS emission on UpdateUI\n";

  OwnedEventLog log;
  SciteHost *host = nullptr;
  SciteHostConfig cfg =
      make_config(scite_props_dir, nullptr, &OwnedEventLog::callback, &log);
  CHECK(scite_host_create(&cfg, &host) == SCITE_OK);

  const std::string doc = "line1\nline2 abc\nline3\n";
  set_editor_text_and_colourise(host, doc);
  // Wait > 60ms so the subsequent cursor change is not coalesced.
  std::this_thread::sleep_for(std::chrono::milliseconds(75));
  const size_t before = log.cursor_events;
  const intptr_t target = static_cast<intptr_t>(doc.find("abc"));
  set_sel(host, target, target + 3);

  CHECK(log.cursor_events > before);
  CHECK(log.last_cursor.line == 2);
  // "line2 " is 6 chars; caret is at end of "abc" (offset 9 -> 1-based col 10).
  CHECK(log.last_cursor.column == 10);
  CHECK(log.last_cursor.sel_chars == 3);
  CHECK(log.last_cursor.sel_lines == 1);

  scite_host_destroy(host);
}

intptr_t send_get(SciteHost *host, ScitePane pane, uint32_t msg,
                  uintptr_t wparam = 0, intptr_t lparam = 0) {
  intptr_t out = 0;
  CHECK(scite_host_send_message(host, pane, msg, wparam, lparam, &out) ==
        SCITE_OK);
  return out;
}

std::string localize_str(SciteHost *host, const char *key) {
  size_t needed = 0;
  if (scite_host_localize_string(host, key, nullptr, 0, &needed) != SCITE_OK ||
      needed == 0) {
    return {};
  }
  std::string buf(needed, '\0');
  if (scite_host_localize_string(host, key, buf.data(), buf.size(), &needed) !=
      SCITE_OK) {
    return {};
  }
  buf.resize(needed > 0 ? needed - 1 : 0);
  return buf;
}

void test_slice_9_commands_and_menu_state(const char *scite_props_dir) {
  std::cout << "[Slice 9] execute_command_id toggles, menu state sync, "
               "menu.language, EXC-004\n";

  OwnedEventLog log;
  SciteHost *host = nullptr;
  SciteHostConfig cfg =
      make_config(scite_props_dir, nullptr, &OwnedEventLog::callback, &log);
  CHECK(scite_host_create(&cfg, &host) == SCITE_OK);

  // Initial CheckMenus() ran during initialise()
  CHECK(log.menu_state_events > 0);
  CHECK(log.menu_states.count(kIdmWrap) == 1);
  CHECK(log.menu_states.count(kIdmReadOnly) == 1);

  // Verify EXC-004: upstream imports.exclude (including rust) is untouched
  const std::string imports_exclude = get_property_str(host, "imports.exclude");
  CHECK(imports_exclude.find("rust") != std::string::npos);

  // Invalid / out-of-range command IDs rejected
  CHECK(scite_host_execute_command_id(host, 0) == SCITE_ERR_INVALID_ARG);
  CHECK(scite_host_execute_command_id(host, -42) == SCITE_ERR_INVALID_ARG);
  CHECK(scite_host_execute_command_id(host, 999) == SCITE_ERR_INVALID_ARG);
  CHECK(scite_host_execute_command_id(host, kIdmBuffer + 99) ==
        SCITE_ERR_INVALID_ARG);
  CHECK(scite_host_execute_command_id(host, kIdmLanguage + 99) ==
        SCITE_ERR_INVALID_ARG);
  CHECK(scite_host_execute_command_id(host, 2000) == SCITE_ERR_INVALID_ARG);

  // Toggle options and verify both Scintilla state and menu state event
  const bool wrap_before = log.menu_states[kIdmWrap].checked;
  CHECK(scite_host_execute_command_id(host, kIdmWrap) == SCITE_OK);
  CHECK(log.menu_states[kIdmWrap].checked == !wrap_before);
  CHECK(log.menu_states[kIdmWrap].enabled == true);
  CHECK((send_get(host, SCITE_PANE_EDITOR, kSciGetWrapMode) != 0) ==
        !wrap_before);
  CHECK(scite_host_execute_command_id(host, kIdmWrap) == SCITE_OK);
  CHECK(log.menu_states[kIdmWrap].checked == wrap_before);

  const bool wrap_out_before = log.menu_states[kIdmWrapOutput].checked;
  CHECK(scite_host_execute_command_id(host, kIdmWrapOutput) == SCITE_OK);
  CHECK(log.menu_states[kIdmWrapOutput].checked == !wrap_out_before);
  CHECK((send_get(host, SCITE_PANE_OUTPUT, kSciGetWrapMode) != 0) ==
        !wrap_out_before);

  const bool ln_before = log.menu_states[kIdmLineNumberMargin].checked;
  CHECK(scite_host_execute_command_id(host, kIdmLineNumberMargin) == SCITE_OK);
  CHECK(log.menu_states[kIdmLineNumberMargin].checked == !ln_before);

  const bool ws_before = log.menu_states[kIdmViewSpace].checked;
  CHECK(scite_host_execute_command_id(host, kIdmViewSpace) == SCITE_OK);
  CHECK(log.menu_states[kIdmViewSpace].checked == !ws_before);
  CHECK((send_get(host, SCITE_PANE_EDITOR, kSciGetViewWS) != 0) == !ws_before);

  const bool eol_before = log.menu_states[kIdmViewEOL].checked;
  CHECK(scite_host_execute_command_id(host, kIdmViewEOL) == SCITE_OK);
  CHECK(log.menu_states[kIdmViewEOL].checked == !eol_before);
  CHECK((send_get(host, SCITE_PANE_EDITOR, kSciGetViewEOL) != 0) ==
        !eol_before);

  const bool guides_before = log.menu_states[kIdmViewGuides].checked;
  CHECK(scite_host_execute_command_id(host, kIdmViewGuides) == SCITE_OK);
  CHECK(log.menu_states[kIdmViewGuides].checked == !guides_before);
  CHECK((send_get(host, SCITE_PANE_EDITOR, kSciGetIndentationGuides) != 0) ==
        !guides_before);

  const bool selm_before = log.menu_states[kIdmSelMargin].checked;
  CHECK(scite_host_execute_command_id(host, kIdmSelMargin) == SCITE_OK);
  CHECK(log.menu_states[kIdmSelMargin].checked == !selm_before);
  CHECK((send_get(host, SCITE_PANE_EDITOR, kSciGetMarginWidthN, 1) > 0) ==
        !selm_before);

  const bool foldm_before = log.menu_states[kIdmFoldMargin].checked;
  CHECK(scite_host_execute_command_id(host, kIdmFoldMargin) == SCITE_OK);
  CHECK(log.menu_states[kIdmFoldMargin].checked == !foldm_before);

  const bool ro_before = log.menu_states[kIdmReadOnly].checked;
  CHECK(scite_host_execute_command_id(host, kIdmReadOnly) == SCITE_OK);
  CHECK(log.menu_states[kIdmReadOnly].checked == !ro_before);
  CHECK(log.menu_states[kIdmReadOnly].enabled == true);
  CHECK((send_get(host, SCITE_PANE_EDITOR, kSciGetReadOnly) != 0) == !ro_before);
  CHECK(scite_host_execute_command_id(host, kIdmReadOnly) == SCITE_OK);
  CHECK(log.menu_states[kIdmReadOnly].checked == ro_before);

  // EOL mode commands
  CHECK(scite_host_execute_command_id(host, kIdmEolCRLF) == SCITE_OK);
  CHECK(send_get(host, SCITE_PANE_EDITOR, kSciGetEOLMode) == 0);
  CHECK(log.last_active_buf.eol_mode == "CRLF");
  CHECK(scite_host_execute_command_id(host, kIdmEolCR) == SCITE_OK);
  CHECK(send_get(host, SCITE_PANE_EDITOR, kSciGetEOLMode) == 1);
  CHECK(log.last_active_buf.eol_mode == "CR");
  CHECK(scite_host_execute_command_id(host, kIdmEolLF) == SCITE_OK);
  CHECK(send_get(host, SCITE_PANE_EDITOR, kSciGetEOLMode) == 2);
  CHECK(log.last_active_buf.eol_mode == "LF");

  // Monospace font toggle
  const bool mono_before = log.menu_states[kIdmMonoFont].checked;
  CHECK(scite_host_execute_command_id(host, kIdmMonoFont) == SCITE_OK);
  CHECK(log.menu_states[kIdmMonoFont].checked == !mono_before);

  // Clear output pane
  CHECK(scite_host_send_message(host, SCITE_PANE_OUTPUT, kSciSetText, 0,
                                reinterpret_cast<intptr_t>("build output\n"),
                                nullptr) == SCITE_OK);
  CHECK(send_get(host, SCITE_PANE_OUTPUT, kSciGetLength) > 0);
  CHECK(scite_host_execute_command_id(host, kIdmClearOutput) == SCITE_OK);
  CHECK(send_get(host, SCITE_PANE_OUTPUT, kSciGetLength) == 0);

  // Chrome visibility events
  const size_t chrome_before = log.chrome_events;
  CHECK(scite_host_execute_command_id(host, kIdmViewToolbar) == SCITE_OK);
  CHECK(scite_host_execute_command_id(host, kIdmViewTabbar) == SCITE_OK);
  CHECK(scite_host_execute_command_id(host, kIdmViewStatusbar) == SCITE_OK);
  CHECK(scite_host_execute_command_id(host, kIdmToggleOutput) == SCITE_OK);
  CHECK(scite_host_execute_command_id(host, kIdmSplitVertical) == SCITE_OK);
  CHECK(log.chrome_events >= chrome_before + 5);

  // Verify menu.language expansion and select Python via IDM_LANGUAGE + j
  const std::string menu_lang = get_property_str(host, "menu.language");
  CHECK(!menu_lang.empty());
  CHECK(menu_lang.find("|py|") != std::string::npos);

  int32_t python_idx = -1;
  size_t pos = 0;
  int32_t idx = 0;
  while (pos < menu_lang.size()) {
    const size_t p1 = menu_lang.find('|', pos);
    if (p1 == std::string::npos) break;
    const size_t p2 = menu_lang.find('|', p1 + 1);
    if (p2 == std::string::npos) break;
    const size_t p3 = menu_lang.find('|', p2 + 1);
    if (p3 == std::string::npos) break;
    const std::string label = menu_lang.substr(pos, p1 - pos);
    const std::string ext = menu_lang.substr(p1 + 1, p2 - p1 - 1);
    if (ext == "py" || label.find("Python") != std::string::npos) {
      python_idx = idx;
      break;
    }
    pos = p3 + 1;
    ++idx;
  }
  CHECK(python_idx >= 0);
  if (python_idx >= 0) {
    CHECK(scite_host_execute_command_id(host, kIdmLanguage + python_idx) ==
          SCITE_OK);
    CHECK(get_lexer_language(host, SCITE_PANE_EDITOR) == "python");
  }

  scite_host_destroy(host);
}

void test_slice_10_abi_stubs_and_security(const char *scite_props_dir) {
  std::cout << "[Slice 10] export_as (5 formats), save_copy, goto_line, "
               "set_tab_size, set_parameters, localize_string, request_quit, "
               "negative & security checks\n";

  ScopedTempDir tmp("scitepp-stubs");
  const fs::path user_home = tmp.root / "user";
  const fs::path global_home = tmp.root / "global";
  fs::create_directories(user_home);
  // Copy/point localization test via custom global dir with locale.properties
  write_file(global_home / "SciTEGlobal.properties",
             "locale.properties=locale.properties\n"
             "buffers=5\n");
  write_file(global_home / "locale.properties",
             "File=Fichier\n"
             "Save=Enregistrer\n");

  const std::string sample_src =
      "int main() {\n"
      "    int x = 1;\n"
      "    int y = 2;\n"
      "    return x + y;\n"
      "}\n";

  // 1. Export all 5 formats + save_copy + goto_line + set_tab_size +
  //    set_parameters + request_quit using full SciTE properties
  {
    SciteHost *host = nullptr;
    SciteHostConfig cfg = make_config(scite_props_dir, nullptr);
    CHECK(scite_host_create(&cfg, &host) == SCITE_OK);

    // Initially clean -> request_quit allows quit
    bool allow_quit = false;
    CHECK(scite_host_request_quit(host, nullptr) == SCITE_ERR_INVALID_ARG);
    CHECK(scite_host_request_quit(host, &allow_quit) == SCITE_OK);
    CHECK(allow_quit == true);

    const fs::path orig_file = tmp.root / "orig.cpp";
    write_file(orig_file, sample_src);
    CHECK(scite_host_open_path(host, orig_file.string().c_str()) == SCITE_OK);
    CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciColourise, 0, -1,
                                  nullptr) == SCITE_OK);

    // Edit to mark dirty -> request_quit returns false (non-destructively)
    CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, kSciSetText, 0,
                                  reinterpret_cast<intptr_t>(
                                      (sample_src + "// dirty\n").c_str()),
                                  nullptr) == SCITE_OK);
    CHECK(scite_host_request_quit(host, &allow_quit) == SCITE_OK);
    CHECK(allow_quit == false);
    // Buffer still intact after request_quit
    CHECK(get_editor_text(host).find("// dirty") != std::string::npos);

    // save_copy writes copy without resetting dirty flag
    CHECK(scite_host_save_copy(host, nullptr) == SCITE_ERR_INVALID_ARG);
    CHECK(scite_host_save_copy(host, "") == SCITE_ERR_INVALID_ARG);
    const fs::path copy_file = tmp.root / "copy.cpp";
    CHECK(scite_host_save_copy(host, copy_file.string().c_str()) == SCITE_OK);
    CHECK(read_file(copy_file).find("// dirty") != std::string::npos);
    CHECK(scite_host_request_quit(host, &allow_quit) == SCITE_OK);
    CHECK(allow_quit == false);

    // export_as: all 5 formats
    const struct {
      SciteExportFormat fmt;
      const char *name;
    } formats[] = {
        {SCITE_EXPORT_HTML, "out.html"},
        {SCITE_EXPORT_PDF, "out.pdf"},
        {SCITE_EXPORT_RTF, "out.rtf"},
        {SCITE_EXPORT_TEX, "out.tex"},
        {SCITE_EXPORT_XML, "out.xml"},
    };
    for (const auto &entry : formats) {
      const fs::path out_path = tmp.root / entry.name;
      CHECK(scite_host_export_as(host, entry.fmt, out_path.string().c_str()) ==
            SCITE_OK);
      CHECK(fs::exists(out_path));
      CHECK(fs::file_size(out_path) > 0);
    }
    // Negative export_as checks
    CHECK(scite_host_export_as(host, static_cast<SciteExportFormat>(99),
                               (tmp.root / "bad.out").string().c_str()) ==
          SCITE_ERR_INVALID_ARG);
    CHECK(scite_host_export_as(host, SCITE_EXPORT_HTML, nullptr) ==
          SCITE_ERR_INVALID_ARG);
    CHECK(scite_host_export_as(host, SCITE_EXPORT_HTML, "") ==
          SCITE_ERR_INVALID_ARG);
    CHECK(scite_host_export_as(
              host, SCITE_EXPORT_HTML,
              (tmp.root / "no_such_dir" / "bad.html").string().c_str()) ==
          SCITE_ERR_IO);

    // goto_line (1-based, plus clamping and invalid args)
    CHECK(scite_host_goto_line(host, 0) == SCITE_ERR_INVALID_ARG);
    CHECK(scite_host_goto_line(host, -5) == SCITE_ERR_INVALID_ARG);
    CHECK(scite_host_goto_line(host, 4) == SCITE_OK);
    const intptr_t cur_pos = get_caret_pos(host);
    CHECK(send_get(host, SCITE_PANE_EDITOR, kSciLineFromPosition,
                   static_cast<uintptr_t>(cur_pos)) == 3);
    CHECK(scite_host_goto_line(host, 99999) == SCITE_OK);

    // set_tab_size
    CHECK(scite_host_set_tab_size(host, 0, false) == SCITE_ERR_INVALID_ARG);
    CHECK(scite_host_set_tab_size(host, -1, false) == SCITE_ERR_INVALID_ARG);
    CHECK(scite_host_set_tab_size(host, 65, true) == SCITE_ERR_INVALID_ARG);
    CHECK(scite_host_set_tab_size(host, 2, false) == SCITE_OK);
    CHECK(send_get(host, SCITE_PANE_EDITOR, kSciGetTabWidth) == 2);
    CHECK(send_get(host, SCITE_PANE_EDITOR, kSciGetUseTabs) == 0);
    CHECK(scite_host_set_tab_size(host, 8, true) == SCITE_OK);
    CHECK(send_get(host, SCITE_PANE_EDITOR, kSciGetTabWidth) == 8);
    CHECK(send_get(host, SCITE_PANE_EDITOR, kSciGetUseTabs) == 1);

    // set_parameters
    CHECK(scite_host_set_parameters(host, nullptr, 1) == SCITE_ERR_INVALID_ARG);
    CHECK(scite_host_set_parameters(host, nullptr, 0) == SCITE_OK);
    CHECK(scite_host_set_parameters(host, nullptr, 257) ==
          SCITE_ERR_INVALID_ARG);
    const SciteKeyValue pairs[] = {
        {"1", "param-one"},
        {"custom.param", "hello-world"},
        {nullptr, "ignored"},
        {"empty.val", nullptr},
    };
    CHECK(scite_host_set_parameters(host, pairs, 4) == SCITE_OK);
    CHECK(get_property_str(host, "1") == "param-one");
    CHECK(get_property_str(host, "custom.param") == "hello-world");
    CHECK(get_property_str(host, "empty.val").empty());

    // Security checks: open_path rejects directory and FIFO
    CHECK(scite_host_open_path(host, tmp.root.string().c_str()) == SCITE_ERR_IO);
    const fs::path fifo_path = tmp.root / "test.fifo";
    if (mkfifo(fifo_path.c_str(), 0600) == 0) {
      CHECK(scite_host_open_path(host, fifo_path.string().c_str()) ==
            SCITE_ERR_IO);
    }

    // Security checks: set_language rejects >64 chars and disallowed chars
    CHECK(scite_host_set_language(host, "cpp\ninjected=1") ==
          SCITE_ERR_INVALID_ARG);
    const std::string too_long(65, 'a');
    CHECK(scite_host_set_language(host, too_long.c_str()) ==
          SCITE_ERR_INVALID_ARG);

    scite_host_destroy(host);
  }

  // 2. localize_string with locale.properties
  {
    const std::string g_s = global_home.string();
    const std::string u_s = user_home.string();
    SciteHost *host = nullptr;
    SciteHostConfig cfg = make_config(g_s.c_str(), u_s.c_str());
    CHECK(scite_host_create(&cfg, &host) == SCITE_OK);

    CHECK(scite_host_localize_string(host, nullptr, nullptr, 0, nullptr) ==
          SCITE_ERR_INVALID_ARG);
    CHECK(localize_str(host, "File") == "Fichier");
    CHECK(localize_str(host, "Save") == "Enregistrer");
    CHECK(localize_str(host, "UntranslatedKey") == "UntranslatedKey");

    char tiny[3]{};
    size_t needed = 0;
    CHECK(scite_host_localize_string(host, "File", tiny, sizeof(tiny),
                                     &needed) == SCITE_ERR_INVALID_ARG);
    CHECK(needed == std::string("Fichier").size() + 1);

    scite_host_destroy(host);
  }
}

std::string get_output_text(SciteHost *host) {
  intptr_t len = 0;
  CHECK(scite_host_send_message(host, SCITE_PANE_OUTPUT, kSciGetLength, 0, 0,
                                &len) == SCITE_OK);
  if (len <= 0) {
    return {};
  }
  std::string buf(static_cast<size_t>(len) + 1, '\0');
  CHECK(scite_host_send_message(host, SCITE_PANE_OUTPUT, kSciGetText,
                                static_cast<uintptr_t>(len + 1),
                                reinterpret_cast<intptr_t>(buf.data()),
                                nullptr) == SCITE_OK);
  buf.resize(static_cast<size_t>(len));
  return buf;
}

bool wait_for_job_states(SciteHost *host, OwnedEventLog &log,
                         size_t min_states, int timeout_ms = 5000) {
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  while (std::chrono::steady_clock::now() < deadline) {
    intptr_t len = 0;
    // Polling via C ABI drains headless main-thread job callbacks safely.
    CHECK(scite_host_send_message(host, SCITE_PANE_OUTPUT, kSciGetLength, 0, 0,
                                  &len) == SCITE_OK);
    if (log.job_states.size() >= min_states && !log.job_states.back().first) {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  }
  return false;
}

void test_slice_9_posix_jobqueue(const char *scite_props_dir) {
  std::cout << "[Slice 9] POSIX JobQueue (output, errorlist, tool index, "
               "compile_and_run, stop grandchild, destroy mid-job)\n";

  ScopedTempDir tmp("scitepp-jobqueue");
  const fs::path src = tmp.root / "file.cpp";
  const fs::path marker_ok = tmp.root / "go_ok.marker";
  const fs::path marker_fail = tmp.root / "go_fail.marker";
  write_file(src, "int main() { return 0; }\n");

  const fs::path user_home = tmp.root / "SciTE++ User";
  // Tool 0: emit GCC error line to both stdout and stderr
  // Tool 1: spawn child + grandchild sleeper and print PIDs
  // Compile/Go for .ok vs .fail extensions (via separate temp files)
  write_file(
      user_home / "SciTEUser.properties",
      "command.name.0.*=Emit Error\n"
      "command.0.*=sh -c \"echo 'file.cpp:12: error: boom'; echo 'stderr-line' >&2\"\n"
      "command.subsystem.0.*=0\n"
      "command.save.before.0.*=2\n"
      "command.name.1.*=Grandchild Sleeper\n"
      "command.1.*=sh -c 'echo CHILD=$$; sleep 30 & echo GRAND=$!; wait'\n"
      "command.subsystem.1.*=0\n"
      "command.save.before.1.*=2\n"
      "command.compile.*.okext=sh -c \"echo compile-ok\"\n"
      "command.compile.subsystem.*.okext=0\n"
      "command.go.*.okext=sh -c \"echo ran > '" +
          marker_ok.string() +
          "'; echo go-ok\"\n"
          "command.go.subsystem.*.okext=0\n"
          "command.compile.*.failext=sh -c \"echo compile-fail >&2; exit 7\"\n"
          "command.compile.subsystem.*.failext=0\n"
          "command.go.*.failext=sh -c \"echo should-not-run > '" +
          marker_fail.string() +
          "'\"\n"
          "command.go.subsystem.*.failext=0\n");

  const std::string user_home_s = user_home.string();
  OwnedEventLog log;
  SciteHost *host = nullptr;
  SciteHostConfig cfg = make_config(scite_props_dir, user_home_s.c_str(),
                                    &OwnedEventLog::callback, &log);
  CHECK(scite_host_create(&cfg, &host) == SCITE_OK);
  CHECK(scite_host_open_path(host, src.string().c_str()) == SCITE_OK);

  // Invalid tool indices rejected
  CHECK(scite_host_run_tool_index(host, -1) == SCITE_ERR_INVALID_ARG);
  CHECK(scite_host_run_tool_index(host, 50) == SCITE_ERR_INVALID_ARG);
  CHECK(scite_host_run_tool_index(host, 999) == SCITE_ERR_INVALID_ARG);
  CHECK(scite_host_run_tool_index(host, 12) == SCITE_ERR_INVALID_ARG);

  // Off-main-thread checks
  SciteStatus bg_tool = SCITE_OK;
  SciteStatus bg_stop = SCITE_OK;
  SciteStatus bg_cr = SCITE_OK;
  std::thread t([&]() {
    bg_tool = scite_host_run_tool_index(host, 0);
    bg_stop = scite_host_stop_execute(host);
    bg_cr = scite_host_compile_and_run(host);
  });
  t.join();
  CHECK(bg_tool == SCITE_ERR_WRONG_THREAD);
  CHECK(bg_stop == SCITE_ERR_WRONG_THREAD);
  CHECK(bg_cr == SCITE_ERR_WRONG_THREAD);

  // 1. Run tool 0 -> stdout + stderr coalesced, errorlist lexer + style, job state events
  log.job_states.clear();
  CHECK(scite_host_run_tool_index(host, 0) == SCITE_OK);
  CHECK(wait_for_job_states(host, log, 2));
  CHECK(log.job_states.size() >= 2);
  CHECK(log.job_states.front().first == true);
  CHECK(log.job_states.back().first == false);
  CHECK(get_lexer_language(host, SCITE_PANE_OUTPUT) == "errorlist");
  const std::string out = get_output_text(host);
  CHECK(out.find("file.cpp:12: error: boom") != std::string::npos);
  CHECK(out.find("stderr-line") != std::string::npos);
  CHECK(out.find(">Exit code: 0") != std::string::npos);
  const size_t err_pos = out.find("\nfile.cpp:12: error: boom");
  CHECK(err_pos != std::string::npos);
  if (err_pos != std::string::npos) {
    intptr_t err_style = 0;
    CHECK(scite_host_send_message(host, SCITE_PANE_OUTPUT, kSciGetStyleAt,
                                  err_pos + 1, 0, &err_style) == SCITE_OK);
    // Lexilla errorlist styles GCC errors as SCE_ERR_GCC (2), not default (0).
    CHECK(err_style == 2);
  }

  // 2. compile_and_run: exit 0 runs Go
  const fs::path ok_file = tmp.root / "main.okext";
  write_file(ok_file, "ok\n");
  CHECK(scite_host_open_path(host, ok_file.string().c_str()) == SCITE_OK);
  log.job_states.clear();
  CHECK(scite_host_compile_and_run(host) == SCITE_OK);
  // Expect: (true, compile), (true, go), (false, go)
  CHECK(wait_for_job_states(host, log, 3));
  CHECK(fs::exists(marker_ok));
  const std::string ok_out = get_output_text(host);
  CHECK(ok_out.find("compile-ok") != std::string::npos);
  CHECK(ok_out.find("go-ok") != std::string::npos);

  // 3. compile_and_run: non-zero compile aborts without running Go
  const fs::path fail_file = tmp.root / "main.failext";
  write_file(fail_file, "fail\n");
  CHECK(scite_host_open_path(host, fail_file.string().c_str()) == SCITE_OK);
  log.job_states.clear();
  CHECK(scite_host_compile_and_run(host) == SCITE_OK);
  CHECK(wait_for_job_states(host, log, 2));
  CHECK(!fs::exists(marker_fail));
  const std::string fail_out = get_output_text(host);
  CHECK(fail_out.find("compile-fail") != std::string::npos);
  CHECK(fail_out.find(">Exit code: 7") != std::string::npos);

  // Regression: after failed compile_and_run, running a succeeding tool must
  // NOT trigger the stale pending Go command.
  log.job_states.clear();
  CHECK(scite_host_run_tool_index(host, 0) == SCITE_OK);
  CHECK(wait_for_job_states(host, log, 2));
  CHECK(!fs::exists(marker_fail));

  // 4. Stop kills child AND grandchild process group promptly with zero zombies
  log.job_states.clear();
  CHECK(scite_host_run_tool_index(host, 1) == SCITE_OK);
  pid_t child_pid = -1;
  pid_t grand_pid = -1;
  const auto pid_deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(5);
  while (std::chrono::steady_clock::now() < pid_deadline &&
         (child_pid <= 0 || grand_pid <= 0)) {
    const std::string cur = get_output_text(host);
    const size_t cpos = cur.find("\nCHILD=");
    if (cpos != std::string::npos) {
      child_pid = static_cast<pid_t>(std::atoi(cur.c_str() + cpos + 7));
    }
    const size_t gpos = cur.find("\nGRAND=");
    if (gpos != std::string::npos) {
      grand_pid = static_cast<pid_t>(std::atoi(cur.c_str() + gpos + 7));
    }
    if (child_pid <= 0 || grand_pid <= 0) {
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
  }
  CHECK(child_pid > 0);
  CHECK(grand_pid > 0);

  const auto stop_start = std::chrono::steady_clock::now();
  CHECK(scite_host_stop_execute(host) == SCITE_OK);
  const auto stop_elapsed_ms =
      std::chrono::duration_cast<std::chrono::milliseconds>(
          std::chrono::steady_clock::now() - stop_start)
          .count();
  CHECK(stop_elapsed_ms < 2000);
  CHECK(!log.job_states.empty() && !log.job_states.back().first);

  // Allow PID 1 a brief moment to reap any orphaned grandchild after SIGTERM/SIGKILL.
  const auto reap_deadline =
      std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
  bool child_dead = false;
  bool grand_dead = false;
  while (std::chrono::steady_clock::now() < reap_deadline) {
    child_dead = (child_pid > 0 && ::kill(child_pid, 0) == -1);
    grand_dead = (grand_pid > 0 && ::kill(grand_pid, 0) == -1);
    if (child_dead && grand_dead) {
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(15));
  }
  CHECK(child_dead);
  CHECK(grand_dead);

  // 5. Destroy host while a job is running (zero crashes/races under ASan+UBSan)
  CHECK(scite_host_run_tool_index(host, 1) == SCITE_OK);
  std::this_thread::sleep_for(std::chrono::milliseconds(40));
  scite_host_destroy(host);
}

void test_slice_12_persisted_prefs_and_indentation(const char *scite_props_dir) {
  std::cout << "[Slice 12] persisted UI preferences, split.vertical, output sizes, and indentation\n";

  ScopedTempDir tmp("scitepp-prefs");
  const fs::path user_home = tmp.root / "SciTE++ User";
  const std::string user_home_s = user_home.string();

  // First session: toggle options, set split vertical, output sizes, and indentation.
  {
    OwnedEventLog log;
    SciteHost *host = nullptr;
    SciteHostConfig cfg = make_config(scite_props_dir, user_home_s.c_str(),
                                      &OwnedEventLog::callback, &log);
    CHECK(scite_host_create(&cfg, &host) == SCITE_OK);

    // Invalid args rejected cleanly
    CHECK(scite_host_set_indentation(host, 0, 4, false) == SCITE_ERR_INVALID_ARG);
    CHECK(scite_host_set_indentation(host, 4, 65, false) == SCITE_ERR_INVALID_ARG);
    CHECK(scite_host_set_output_size(host, false, 10) == SCITE_ERR_INVALID_ARG);
    CHECK(scite_host_set_output_size(host, true, 99999) == SCITE_ERR_INVALID_ARG);
    CHECK(scite_host_get_ui_prefs(host, nullptr) == SCITE_ERR_INVALID_ARG);

    // Record initial states (SciTEGlobal.properties defaults split.vertical=1, guides=1).
    const bool init_split = log.menu_states[kIdmSplitVertical].checked;
    const bool init_guides = log.menu_states[kIdmViewGuides].checked;
    CHECK(init_split == true);
    CHECK(init_guides == true);

    // Toggle line numbers, wrap, wrap output, whitespace, eol, guides, split vertical
    CHECK(scite_host_execute_command_id(host, kIdmLineNumberMargin) == SCITE_OK);
    CHECK(scite_host_execute_command_id(host, kIdmWrap) == SCITE_OK);
    CHECK(scite_host_execute_command_id(host, kIdmWrapOutput) == SCITE_OK);
    CHECK(scite_host_execute_command_id(host, kIdmViewSpace) == SCITE_OK);
    CHECK(scite_host_execute_command_id(host, kIdmViewEOL) == SCITE_OK);
    CHECK(scite_host_execute_command_id(host, kIdmViewGuides) == SCITE_OK);
    CHECK(scite_host_execute_command_id(host, kIdmSplitVertical) == SCITE_OK);

    CHECK(scite_host_set_output_size(host, false, 240) == SCITE_OK);
    CHECK(scite_host_set_output_size(host, true, 380) == SCITE_OK);
    CHECK(scite_host_set_indentation(host, 2, 3, false) == SCITE_OK);
    // Zoom out editor twice (-2) and zoom in output via property round-trip.
    CHECK(scite_host_adjust_zoom(host, -1) == SCITE_OK);
    CHECK(scite_host_adjust_zoom(host, -1) == SCITE_OK);

    SciteUiPrefs prefs{};
    CHECK(scite_host_get_ui_prefs(host, &prefs) == SCITE_OK);
    CHECK(prefs.tab_width == 2);
    CHECK(prefs.indent_size == 3);
    CHECK(prefs.use_tabs == false);
    CHECK(prefs.split_vertical == !init_split);
    CHECK(prefs.output_height == 240);
    CHECK(prefs.output_width == 380);

    scite_host_destroy(host);
  }

  // Second session: verify every setting reloaded from scitepp_state.properties.
  const fs::path state_file = user_home / "scitepp_state.properties";
  CHECK(fs::is_regular_file(state_file));

  {
    OwnedEventLog log;
    SciteHost *host = nullptr;
    SciteHostConfig cfg = make_config(scite_props_dir, user_home_s.c_str(),
                                      &OwnedEventLog::callback, &log);
    CHECK(scite_host_create(&cfg, &host) == SCITE_OK);

    SciteUiPrefs prefs{};
    CHECK(scite_host_get_ui_prefs(host, &prefs) == SCITE_OK);
    CHECK(prefs.tab_width == 2);
    CHECK(prefs.indent_size == 3);
    CHECK(prefs.use_tabs == false);
    CHECK(prefs.split_vertical == false);
    CHECK(prefs.output_height == 240);
    CHECK(prefs.output_width == 380);

    CHECK(log.menu_states[kIdmLineNumberMargin].checked == true);
    CHECK(log.menu_states[kIdmWrap].checked == true);
    CHECK(log.menu_states[kIdmWrapOutput].checked == true);
    CHECK(log.menu_states[kIdmViewSpace].checked == true);
    CHECK(log.menu_states[kIdmViewEOL].checked == true);
    CHECK(log.menu_states[kIdmViewGuides].checked == false);
    CHECK(log.menu_states[kIdmSplitVertical].checked == false);

    CHECK(send_get(host, SCITE_PANE_EDITOR, kSciGetTabWidth) == 2);
    CHECK(send_get(host, SCITE_PANE_EDITOR, kSciGetUseTabs) == 0);
    CHECK(send_get(host, SCITE_PANE_EDITOR, kSciGetWrapMode) != 0);
    CHECK(send_get(host, SCITE_PANE_OUTPUT, kSciGetWrapMode) != 0);
    CHECK(send_get(host, SCITE_PANE_EDITOR, kSciGetViewWS) != 0);
    CHECK(send_get(host, SCITE_PANE_EDITOR, kSciGetViewEOL) != 0);
    CHECK(send_get(host, SCITE_PANE_EDITOR, kSciGetIndentationGuides) == 0);
    // Signed zoom level (-2) persisted across restart.
    CHECK(send_get(host, SCITE_PANE_EDITOR, 2374 /* SCI_GETZOOM */) == -2);

    // Friendly compile_and_run error on untitled buffer.
    CHECK(scite_host_compile_and_run(host) == SCITE_ERR_INVALID_ARG);
    CHECK(std::string(scite_host_last_error(host)).find("Save this file") !=
          std::string::npos);

    scite_host_destroy(host);
  }
}

struct CategoryResult {
  const char *name;
  int failures;
  const char *note;
};

template <typename Fn>
void run_in_category(std::map<std::string, int> &cat_failures,
                     const char *category, Fn &&fn) {
  const int before = g_failures;
  fn();
  cat_failures[category] += (g_failures - before);
}

} // namespace

int main(int argc, char **argv) {
  std::cout << std::unitbuf;
  const char *scite_props_dir = (argc >= 2) ? argv[1] : nullptr;
  std::map<std::string, int> cat_failures = {
      {"Configuration", 0},
      {"Editing", 0},
      {"Languages (16-language gate)", 0},
      {"Application Features", 0},
  };

  run_in_category(cat_failures, "Application Features",
                  [] { test_slice_1_lifecycle_and_guards(); });
  run_in_category(cat_failures, "Configuration",
                  [] { test_slice_2_homes_and_properties(); });
  run_in_category(cat_failures, "Editing",
                  [] { test_slice_3_buffers_and_borrowed_events(); });
  if (scite_props_dir && scite_props_dir[0] != '\0') {
    run_in_category(cat_failures, "Languages (16-language gate)",
                    [&] { test_slice_4_three_language_lexilla(scite_props_dir); });
    run_in_category(cat_failures, "Editing",
                    [&] { test_slice_5_find_text(scite_props_dir); });
    run_in_category(cat_failures, "Editing",
                    [&] { test_slice_6_replace_text(scite_props_dir); });
    run_in_category(cat_failures, "Application Features",
                    [&] { test_slice_7_session_round_trip(scite_props_dir); });
    run_in_category(cat_failures, "Editing",
                    [&] { test_slice_8_cursor_status_events(scite_props_dir); });
    run_in_category(cat_failures, "Application Features",
                    [&] { test_slice_9_commands_and_menu_state(scite_props_dir); });
    run_in_category(cat_failures, "Application Features",
                    [&] { test_slice_10_abi_stubs_and_security(scite_props_dir); });
    run_in_category(cat_failures, "Application Features",
                    [&] { test_slice_9_posix_jobqueue(scite_props_dir); });
    run_in_category(cat_failures, "Configuration",
                    [&] { test_slice_12_persisted_prefs_and_indentation(scite_props_dir); });
  } else {
    std::cerr << "FAIL: missing scite/src properties directory argument\n";
    ++g_failures;
    cat_failures["Configuration"] += 1;
  }

  const CategoryResult summary[] = {
      {"Configuration", cat_failures["Configuration"],
       "homes, properties, persisted UI prefs"},
      {"Editing", cat_failures["Editing"],
       "buffers, find/replace, cursor status"},
      {"Languages (16-language gate)",
       cat_failures["Languages (16-language gate)"],
       "3-lang baseline here; full 16+plain golden gate in lang_matrix_gate"},
      {"Application Features", cat_failures["Application Features"],
       "lifecycle, session, commands, exports, POSIX JobQueue"},
  };

  std::cout << "\n=== Compatibility Suite Category Summary ===\n";
  for (const auto &c : summary) {
    std::cout << "  " << c.name << ": "
              << (c.failures == 0 ? "PASS" : "FAIL")
              << (c.failures > 0 ? (" (" + std::to_string(c.failures) + ")") : "")
              << " [" << c.note << "]\n";
  }
  std::cout << "  Upstream Differential Parity: INFO "
               "[local golden parity runs via oracle_golden_parity (ctest); "
               "live GTK oracle runs via CI upstream-oracle]\n";

  if (g_failures > 0) {
    std::cerr << g_failures << " check(s) failed\n";
    return 1;
  }
  std::cout << "ALL CHECKS PASSED\n";
  return 0;
}
