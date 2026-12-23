#include "scite_host.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <limits>
#include <queue>
#include <string>
#include <string_view>
#include <thread>
#include <vector>
#if !defined(_WIN32)
#include <sys/stat.h>
#include <unistd.h>
#endif

#include "ILexer.h"
#include "Lexilla.h"
#include "LexillaAccess.h"
#include "LuaExtension.h"

#include "home_paths.h"

// Required upstream SciTE global (SciTEBase.h).
const GUI::gui_char appName[] = GUI_TEXT("SciTE++");

namespace scite_host {

namespace {

std::mutex g_lua_owner_mutex;
bool g_lua_owner_claimed = false;

bool try_acquire_lua_extension() noexcept {
  std::lock_guard<std::mutex> lock(g_lua_owner_mutex);
  if (g_lua_owner_claimed) {
    return false;
  }
  g_lua_owner_claimed = true;
  return true;
}

void release_lua_extension() noexcept {
  std::lock_guard<std::mutex> lock(g_lua_owner_mutex);
  g_lua_owner_claimed = false;
}

struct LuaOwnerGuard {
  bool owns = false;
  explicit LuaOwnerGuard(bool o) noexcept : owns(o) {}
  ~LuaOwnerGuard() {
    if (owns) {
      release_lua_extension();
    }
  }
  LuaOwnerGuard(const LuaOwnerGuard &) = delete;
  LuaOwnerGuard &operator=(const LuaOwnerGuard &) = delete;
  void release() noexcept { owns = false; }
};

bool is_lua_error_trace(std::string_view s) noexcept {
  return s.find(">Lua: error") != std::string_view::npos ||
         s.find("> Lua: error") != std::string_view::npos ||
         s.find("> Lua: memory allocation error") != std::string_view::npos ||
         s.find("> Lua: unexpected error") != std::string_view::npos ||
         s.find("> Lua: this expression is not a function") !=
             std::string_view::npos ||
         s.find("> Lua: string library not loaded") !=
             std::string_view::npos ||
         s.find(">Lua: Scintilla failure") != std::string_view::npos;
}

constexpr const char *kSavedPrefsFilename = "scitepp_state.properties";
constexpr int32_t kMinOutputSizePx = 40;
constexpr int32_t kMaxOutputSizePx = 65536;
constexpr int32_t kMinZoomLevel = -10;
constexpr int32_t kMaxZoomLevel = 20;

bool is_allowed_pref_key(std::string_view key) {
  return key == "line.margin.visible" || key == "view.whitespace" ||
         key == "view.eol" || key == "view.indentation.guides" ||
         key == "margin.width" || key == "fold.margin.width" ||
         key == "wrap" || key == "output.wrap" ||
         key == "split.vertical" || key == "output.initial.hide" ||
         key == "output.vertical.size" || key == "output.horizontal.size" ||
         key == "tabsize" || key == "indent.size" || key == "use.tabs" ||
         key == "magnification" || key == "output.magnification";
}

bool parse_strict_int(std::string_view s, int32_t &out,
                      bool allow_negative = false) {
  if (s.empty() || s.size() > 11) {
    return false;
  }
  size_t idx = 0;
  bool neg = false;
  if (allow_negative && s[0] == '-') {
    neg = true;
    idx = 1;
    if (idx == s.size()) {
      return false;
    }
  }
  int64_t val = 0;
  for (; idx < s.size(); ++idx) {
    const char ch = s[idx];
    if (ch < '0' || ch > '9') {
      return false;
    }
    val = val * 10 + (ch - '0');
    if (val > kMaxOutputSizePx) {
      return false;
    }
  }
  out = static_cast<int32_t>(neg ? -val : val);
  return true;
}

std::string strip_mnemonic(std::string_view s) {
  std::string out;
  out.reserve(s.size());
  for (char ch : s) {
    if (ch != '&' && ch != '_') {
      out.push_back(ch);
    }
  }
  return out;
}

std::string to_lower_ascii(std::string_view s) {
  std::string out(s);
  std::transform(out.begin(), out.end(), out.begin(), [](unsigned char ch) {
    return static_cast<char>(std::tolower(ch));
  });
  return out;
}

const char *eol_mode_string(SA::EndOfLine eol) noexcept {
  switch (eol) {
  case SA::EndOfLine::CrLf:
    return "CRLF";
  case SA::EndOfLine::Cr:
    return "CR";
  case SA::EndOfLine::Lf:
  default:
    return "LF";
  }
}

constexpr size_t kMaxLanguageNameLen = 64;
constexpr int32_t kMinTabWidth = 1;
constexpr int32_t kMaxTabWidth = 64;
constexpr size_t kMaxParameterPairs = 256;
constexpr size_t kMaxLastJobOutputBytes = 4 * 1024 * 1024;
constexpr size_t kMaxJobOutputPaneBytes = 8 * 1024 * 1024;
constexpr char kJobOutputTruncatedMsg[] = "\n>Output truncated after 8 MiB\n";

constexpr int kWorkFindInFilesMask = 0x70000000;
constexpr int kWorkFindInFilesOutput = 0x10000000;
constexpr int kWorkFindInFilesShowOutput = 0x20000000;
constexpr int kWorkFindInFilesDone = 0x30000000;
constexpr uint32_t kWorkFindInFilesSeqMask = 0x0FFFFFFFu;
constexpr size_t kGrepCoalesceBytes = 16 * 1024;
constexpr auto kGrepCoalesceInterval = std::chrono::milliseconds(25);

std::string normalize_file_patterns(std::string_view raw) {
  std::string out;
  out.reserve(raw.size());
  bool prev_space = true;
  for (char ch : raw) {
    if (ch == ';' || ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
      if (!prev_space) {
        out.push_back(' ');
        prev_space = true;
      }
    } else {
      out.push_back(ch);
      prev_space = false;
    }
  }
  while (!out.empty() && out.back() == ' ') {
    out.pop_back();
  }
  return out;
}

std::string format_find_summary(bool cancelled, size_t match_count,
                                double duration_sec) {
  std::string msg = ">";
  if (cancelled) {
    msg += "Search cancelled";
    if (match_count > 0) {
      msg += " (";
      msg += StdStringFromInteger(static_cast<intptr_t>(match_count));
      msg += (match_count == 1) ? " match" : " matches";
      msg += " before cancel)";
    }
  } else if (match_count == 0) {
    msg += "No matches found";
  } else {
    msg += "Found ";
    msg += StdStringFromInteger(static_cast<intptr_t>(match_count));
    msg += (match_count == 1) ? " match" : " matches";
  }
  msg += "    Time: ";
  msg += StdStringFromDouble(duration_sec, 3);
  msg += "s\n";
  return msg;
}

thread_local FindInFilesWorker *g_active_grep_worker = nullptr;

bool is_allowed_language_name(std::string_view name) noexcept {
  if (name.empty() || name.size() > kMaxLanguageNameLen) {
    return false;
  }
  for (unsigned char ch : name) {
    const bool ok = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                    (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' ||
                    ch == '+' || ch == '-';
    if (!ok) {
      return false;
    }
  }
  return true;
}

bool is_chrome_command(int32_t cmd_id) noexcept {
  switch (cmd_id) {
  case IDM_SPLITVERTICAL:
  case IDM_VIEWTOOLBAR:
  case IDM_TOGGLEOUTPUT:
  case IDM_VIEWTABBAR:
  case IDM_VIEWSTATUSBAR:
    return true;
  default:
    return false;
  }
}

bool is_tab_list_command(int32_t cmd_id) noexcept {
  if (cmd_id >= IDM_BUFFER && cmd_id < IDM_IMPORT) {
    return true;
  }
  if (cmd_id >= IDM_MRUFILE && cmd_id < IDM_TOOLS) {
    return true;
  }
  switch (cmd_id) {
  case IDM_NEW:
  case IDM_CLOSE:
  case IDM_CLOSEALL:
  case IDM_NEXTFILE:
  case IDM_PREVFILE:
  case IDM_NEXTFILESTACK:
  case IDM_PREVFILESTACK:
  case IDM_MOVETABRIGHT:
  case IDM_MOVETABLEFT:
  case IDM_READONLY:
  case IDM_OPENLOCALPROPERTIES:
  case IDM_OPENUSERPROPERTIES:
  case IDM_OPENGLOBALPROPERTIES:
  case IDM_OPENABBREVPROPERTIES:
  case IDM_OPENLUAEXTERNALFILE:
  case IDM_OPENDIRECTORYPROPERTIES:
    return true;
  default:
    return false;
  }
}

struct ScopedBoolFlag {
  bool &flag;
  explicit ScopedBoolFlag(bool &f) noexcept : flag(f) { flag = true; }
  ~ScopedBoolFlag() { flag = false; }
  ScopedBoolFlag(const ScopedBoolFlag &) = delete;
  ScopedBoolFlag &operator=(const ScopedBoolFlag &) = delete;
};

SciteStatus check_host_and_thread(SciteHost *host) noexcept {
  if (!host || !host->impl) {
    return SCITE_ERR_INVALID_ARG;
  }
  if (!host->impl->backend().is_main_thread()) {
    return SCITE_ERR_WRONG_THREAD;
  }
  return SCITE_OK;
}

SciteStatus fail_with(SciteHost *host, SciteStatus code,
                      const std::string &message) noexcept {
  if (host && host->impl) {
    host->impl->set_last_error(message);
    host->impl->emit_error(code, message.c_str());
  }
  return code;
}

template <typename Fn>
SciteStatus guarded_call(SciteHost *host, Fn &&fn) noexcept {
  const SciteStatus check = check_host_and_thread(host);
  if (check != SCITE_OK) {
    return check;
  }
  try {
    host->impl->backend().drain_main_thread_tasks(0);
    host->impl->set_last_error({});
    const SciteStatus st = fn(*host->impl);
    if (st != SCITE_OK) {
      host->impl->emit_error(st, host->impl->last_error());
    }
    return st;
  } catch (const std::exception &ex) {
    return fail_with(host, SCITE_ERR_INTERNAL, ex.what());
  } catch (...) {
    return fail_with(host, SCITE_ERR_INTERNAL, "unexpected C++ exception");
  }
}

} // namespace

struct FindInFilesWorker final : public Worker {
  SciTEHostImpl *owner = nullptr;
  uint32_t seq = 0;
  GrepFlags flags = GrepFlags::none;
  FilePath directory;
  GUI::gui_string file_types;
  GUI::gui_string excluded_types;
  std::string search_text;
  std::string label;

  std::atomic<bool> cancel_requested{false};
  std::atomic<size_t> match_count{0};
  std::atomic<bool> saw_header{false};
  std::chrono::steady_clock::time_point start_time{};
  std::atomic<double> duration_sec{0.0};

  std::mutex output_mutex;
  std::queue<std::string> output_chunks;
  std::string pending_chunk;
  std::chrono::steady_clock::time_point last_flush{};

  std::thread thread;

  void Cancel() noexcept override {
    cancel_requested.store(true, std::memory_order_release);
    if (thread.joinable() && std::this_thread::get_id() != thread.get_id()) {
      thread.join();
    }
  }

  void join_if_needed() noexcept {
    if (thread.joinable() && std::this_thread::get_id() != thread.get_id()) {
      thread.join();
    }
  }

  void post_cmd(int kind) noexcept {
    if (!owner) {
      return;
    }
    const int cmd = kind | static_cast<int>(seq & kWorkFindInFilesSeqMask);
    owner->PostOnMainThread(cmd, this);
  }

  void enqueue_output(std::string_view s) {
    if (s.empty()) {
      return;
    }
    // Upstream InternalGrep emits header first, hit batches next, and a bare
    // footer last (">\n" or ">    Time: ...\n"). Replace the bare footer with
    // our match-count + elapsed-time summary on completion.
    const bool is_header =
        !saw_header.load(std::memory_order_relaxed) &&
        s.starts_with(">Internal search for ");
    if (is_header) {
      saw_header.store(true, std::memory_order_relaxed);
    } else if (s == ">\n" ||
               (s.starts_with(">    Time: ") && s.ends_with("\n"))) {
      return;
    } else {
      const size_t lines = static_cast<size_t>(
          std::count(s.begin(), s.end(), '\n'));
      if (lines > 0) {
        match_count.fetch_add(lines, std::memory_order_relaxed);
      }
    }

    bool should_post = false;
    {
      std::lock_guard<std::mutex> lock(output_mutex);
      pending_chunk.append(s.data(), s.size());
      const auto now = std::chrono::steady_clock::now();
      if (is_header || pending_chunk.size() >= kGrepCoalesceBytes ||
          (now - last_flush) >= kGrepCoalesceInterval) {
        output_chunks.push(std::move(pending_chunk));
        pending_chunk.clear();
        last_flush = now;
        should_post = true;
      }
    }
    if (should_post && !cancel_requested.load(std::memory_order_acquire)) {
      post_cmd(kWorkFindInFilesOutput);
    }
  }

  void flush_output() {
    bool should_post = false;
    {
      std::lock_guard<std::mutex> lock(output_mutex);
      if (!pending_chunk.empty()) {
        output_chunks.push(std::move(pending_chunk));
        pending_chunk.clear();
        last_flush = std::chrono::steady_clock::now();
        should_post = true;
      }
    }
    if (should_post && !cancel_requested.load(std::memory_order_acquire)) {
      post_cmd(kWorkFindInFilesOutput);
    }
  }

  std::vector<std::string> take_chunks() {
    std::vector<std::string> out;
    std::lock_guard<std::mutex> lock(output_mutex);
    if (!pending_chunk.empty()) {
      output_chunks.push(std::move(pending_chunk));
      pending_chunk.clear();
    }
    out.reserve(output_chunks.size());
    while (!output_chunks.empty()) {
      out.push_back(std::move(output_chunks.front()));
      output_chunks.pop();
    }
    return out;
  }

  void Execute() noexcept override {
    g_active_grep_worker = this;
    start_time = std::chrono::steady_clock::now();
    last_flush = start_time;
    try {
      if (owner) {
        owner->run_find_in_files_internal(this);
      }
    } catch (...) {
    }
    try {
      flush_output();
    } catch (...) {
    }
    const auto elapsed = std::chrono::steady_clock::now() - start_time;
    duration_sec.store(std::chrono::duration<double>(elapsed).count(),
                       std::memory_order_release);
    g_active_grep_worker = nullptr;
    SetCompleted();
    if (!cancel_requested.load(std::memory_order_acquire)) {
      post_cmd(kWorkFindInFilesDone);
    }
  }
};

SciTEHostImpl::SciTEHostImpl(const SciteHostConfig &config,
                             std::unique_ptr<PlatformBackend> backend,
                             Extension *ext)
    : SciTEBase(ext),
      backend_(std::move(backend)),
      job_alive_(std::make_shared<std::atomic<bool>>(true)),
      job_runner_(std::make_unique<PosixJobRunner>()),
      on_event_(config.on_event),
      user_data_(config.user_data),
      config_default_home_(config.default_home_utf8 ? config.default_home_utf8
                                                    : ""),
      config_user_home_(config.user_home_utf8 ? config.user_home_utf8 : "") {
  refresh_homes();
}

SciTEHostImpl::~SciTEHostImpl() {
  if (job_alive_) {
    job_alive_->store(false, std::memory_order_release);
  }
  ++active_job_id_;
  pending_after_success_.reset();
  cancel_find_in_files(false);
  if (job_runner_) {
    job_runner_->stop();
    job_runner_.reset();
  }
  for (auto &buf : buffers.buffers) {
    buf.CancelLoad();
  }
  try {
    Finalise();
  } catch (...) {
  }
  if (owns_lua_extension_) {
    if (extender) {
      try {
        extender->Finalise();
        // Upstream LuaExtension::Finalise() does not reset curBufferIndex.
        extender->RemoveBuffer(0);
      } catch (...) {
      }
      extender = nullptr;
    }
    owns_lua_extension_ = false;
    release_lua_extension();
  }
  if (backend_) {
    backend_->destroy_views();
  }
}

void SciTEHostImpl::refresh_homes() {
  const std::string fallback =
      backend_ ? backend_->default_app_data_dir() : platform_default_scite_app_dir();
  const ResolvedHomes homes = resolve_homes(
      config_default_home_.empty() ? nullptr : config_default_home_.c_str(),
      config_user_home_.empty() ? nullptr : config_user_home_.c_str(),
      fallback);
  resolved_default_home_ = homes.default_home;
  resolved_user_home_ = homes.user_home;
}

void SciTEHostImpl::set_last_error(const std::string &msg) noexcept {
  try {
    last_error_ = msg;
  } catch (...) {
  }
}

void SciTEHostImpl::emit_event(const SciteEvent &ev) noexcept {
  if (!on_event_) {
    return;
  }
  try {
    on_event_(&ev, user_data_);
  } catch (...) {
  }
}

SciteEvent SciTEHostImpl::make_event(SciteEventKind kind) noexcept {
  SciteEvent ev{};
  ev.struct_size = sizeof(SciteEvent);
  ev.kind = kind;
  return ev;
}

void SciTEHostImpl::emit_error(SciteStatus code, const char *message) noexcept {
  SciteEvent ev = make_event(SCITE_EV_ERROR);
  ev.data.error.code = code;
  ev.data.error.message = message ? message : "";
  emit_event(ev);
}

void SciTEHostImpl::emit_focus_changed(ScitePane pane) noexcept {
  SciteEvent ev = make_event(SCITE_EV_FOCUS_CHANGED);
  ev.data.focused_pane = pane;
  emit_event(ev);
}

void SciTEHostImpl::emit_job_state_changed(bool running,
                                           const char *label) noexcept {
  SciteEvent ev = make_event(SCITE_EV_JOB_STATE_CHANGED);
  ev.data.job_state.running = running;
  ev.data.job_state.command_label = label ? label : "";
  emit_event(ev);
}

void SciTEHostImpl::focus_changed_trampoline(void *ctx,
                                             ScitePane pane) noexcept {
  auto *self = static_cast<SciTEHostImpl *>(ctx);
  if (!self) {
    return;
  }
  try {
    self->emit_focus_changed(pane);
  } catch (...) {
  }
}

void SciTEHostImpl::maybe_emit_cursor_status() noexcept {
  if (!wEditor.CanCall()) {
    return;
  }
  try {
    const SA::Position pos = wEditor.CurrentPos();
    const SA::Line line0 = wEditor.LineFromPosition(pos);
    const SA::Position col0 = wEditor.Column(pos);
    const SA::Span sel = wEditor.SelectionSpan();
    const int64_t sel_chars =
        sel.Length() > 0 ? wEditor.CountCharacters(sel.start, sel.end) : 0;
    const int64_t sel_lines =
        sel.Length() > 0
            ? (wEditor.LineFromPosition(sel.end) -
               wEditor.LineFromPosition(sel.start) + 1)
            : 0;

    const SciteCursorStatusPayload cur{
        line0 + 1,
        col0 + 1,
        sel_chars,
        sel_lines,
    };

    if (has_last_cursor_ &&
        cur.line == last_cursor_.line &&
        cur.column == last_cursor_.column &&
        cur.sel_chars == last_cursor_.sel_chars &&
        cur.sel_lines == last_cursor_.sel_lines) {
      return;
    }

    const auto now = std::chrono::steady_clock::now();
    if (has_last_cursor_ &&
        (now - last_cursor_emit_) < std::chrono::milliseconds(60)) {
      return;
    }

    has_last_cursor_ = true;
    last_cursor_ = cur;
    last_cursor_emit_ = now;

    SciteEvent ev = make_event(SCITE_EV_CURSOR_STATUS);
    ev.data.cursor_status = cur;
    emit_event(ev);
  } catch (...) {
  }
}

void SciTEHostImpl::emit_chrome_visibility() {
  last_output_visible_ = heightOutput > 0;
  SciteEvent ev = make_event(SCITE_EV_CHROME_VISIBILITY);
  ev.data.chrome_visibility.show_toolbar = tbVisible;
  ev.data.chrome_visibility.show_tabbar = tabVisible;
  ev.data.chrome_visibility.show_statusbar = sbVisible;
  ev.data.chrome_visibility.show_output = last_output_visible_;
  ev.data.chrome_visibility.output_split_vertical = splitVertical;
  emit_event(ev);
}

void SciTEHostImpl::emit_tab_list_changed() {
  std::vector<std::string> titles;
  std::vector<std::string> paths;
  std::vector<SciteTabInfo> items;

  const BufferIndex raw_count =
      buffers.lengthVisible > 0 ? buffers.lengthVisible : 0;
  const size_t count =
      std::min(static_cast<size_t>(raw_count), buffers.buffers.size());
  titles.reserve(count);
  paths.reserve(count);
  items.reserve(count);

  for (size_t i = 0; i < count; ++i) {
    const Buffer &buf = buffers.buffers[i];
    if (buf.file.IsUntitled()) {
      titles.push_back("Untitled");
      paths.emplace_back();
    } else {
      titles.push_back(buf.file.Name().AsUTF8());
      paths.push_back(buf.file.AsUTF8());
    }
    SciteTabInfo info{};
    info.index = static_cast<int32_t>(i);
    info.title = titles.back().c_str();
    info.file_path = paths.back().c_str();
    info.dirty = buf.isDirty;
    info.read_only = buf.isReadOnly;
    items.push_back(info);
  }

  SciteEvent ev = make_event(SCITE_EV_TAB_LIST_CHANGED);
  ev.data.tab_list.items = items.empty() ? nullptr : items.data();
  ev.data.tab_list.count = items.size();
  ev.data.tab_list.active_index = buffers.Current();
  emit_event(ev);
}

void SciTEHostImpl::emit_active_buffer_changed() {
  const Buffer *buf = CurrentBufferConst();
  const std::string path =
      (buf && !buf->file.IsUntitled()) ? buf->file.AsUTF8() : std::string();
  const std::string title =
      (buf && !buf->file.IsUntitled()) ? buf->file.Name().AsUTF8() : "Untitled";
  const std::string lang = wEditor.CanCall() ? wEditor.LexerLanguage() : language;
  const std::string encoding =
      (buf && buf->unicodeMode == UniMode::cookie) ? "UTF-8"
      : (buf && buf->unicodeMode == UniMode::utf8) ? "UTF-8"
      : (buf && buf->unicodeMode == UniMode::uni16LE) ? "UTF-16LE"
      : (buf && buf->unicodeMode == UniMode::uni16BE) ? "UTF-16BE"
      : "UTF-8";
  const SA::EndOfLine eol = wEditor.CanCall() ? wEditor.EOLMode() : SA::EndOfLine::Lf;

  SciteEvent ev = make_event(SCITE_EV_ACTIVE_BUFFER_CHANGED);
  ev.data.active_buffer.index = buffers.Current();
  ev.data.active_buffer.file_path = path.c_str();
  ev.data.active_buffer.title = title.c_str();
  ev.data.active_buffer.language = lang.c_str();
  ev.data.active_buffer.encoding = encoding.c_str();
  ev.data.active_buffer.eol_mode = eol_mode_string(eol);
  ev.data.active_buffer.read_only = buf ? buf->isReadOnly : false;
  ev.data.active_buffer.dirty = buf ? buf->isDirty : false;
  ev.data.active_buffer.overwrite_mode = wEditor.CanCall() ? wEditor.Overtype() : false;
  ev.data.active_buffer.line_count = wEditor.CanCall() ? wEditor.LineCount() : 0;
  ev.data.active_buffer.byte_length = wEditor.CanCall() ? wEditor.Length() : 0;
  emit_event(ev);
}

bool SciTEHostImpl::initialise() {
  if (initialised_) {
    return true;
  }
  if (!backend_) {
    set_last_error("platform backend is null");
    return false;
  }

  // Register statically linked Lexilla 5.6.0 (all 125 lexers).
  Lexilla::SetDefault(CreateLexer);

  backend_->set_focus_callback(&SciTEHostImpl::focus_changed_trampoline, this);
  if (!backend_->create_views(&SciTEHostImpl::scintilla_notify_trampoline, this,
                              wEditor, wOutput)) {
    set_last_error("failed to create dual Scintilla views");
    return false;
  }

  refresh_homes();
  // Safe lowest-precedence defaults in propsPlatform so hosts without an OS
  // event loop do not spawn detached FileLoader threads for every small file
  // (SciTEGlobal.properties / SciTEUser.properties still override these).
  propsPlatform.Set("background.open.size", "100000000");
  propsPlatform.Set("background.save.size", "100000000");
  // Enable bookmark and fold persistence in .session files by default
  // (upstream SciTEGlobal.properties comments these out; global/user props
  // still override propsPlatform).
  propsPlatform.Set("session.bookmarks", "1");
  propsPlatform.Set("session.folds", "1");
  // Disable untrusted per-directory SciTE.properties by default (overridable
  // in SciTEGlobal.properties / SciTEUser.properties); see EXC-005.
  propsPlatform.Set("properties.local.enable", "0");
  ReadEnvironment();
  ReadGlobalPropFile();
  load_saved_prefs_into_props();
  CreateBuffers();
  ReadAbbrevPropFile();
  ReadPropertiesInitial();
  InitialiseBuffers();
  // Upstream LuaExtension::Load() dereferences its global host pointer (still
  // null until UIAvailable() calls Initialise(this)) if extension.<pat> is set
  // in SciTEUser.properties. Defer extender calls until UIAvailable().
  Extension *pending_ext = extender;
  extender = nullptr;
  ReadProperties();
  extender = pending_ext;
  SetIndentSettings();
  if (owns_lua_extension_ && extender) {
    // Ensure stale curBufferIndex from any prior host is cleared before
    // ext.lua.startup.script executes inside UIAvailable().
    extender->RemoveBuffer(0);
  }
  UIAvailable();
  if (extender) {
    extender->InitBuffer(buffers.Current());
  }

  // Note: SciTEBase::SciTEBase(ext) already ran; ensure buffers[0] is marked opened.
  if (Buffer *buf = CurrentBuffer()) {
    buf->CompleteLoading();
  }
  initialised_ = true;
  CheckMenus();
  sync_extra_menu_states();
  emit_tab_list_changed();
  emit_active_buffer_changed();
  return true;
}

void SciTEHostImpl::replay_initial_state() {
  if (!initialised_) {
    return;
  }
  CheckMenus();
  sync_extra_menu_states();
  for (const auto &[item_id, state] : menu_states_) {
    emit_menu_state(item_id, state);
  }
  emit_chrome_visibility();
  emit_tab_list_changed();
  emit_active_buffer_changed();
}

void SciTEHostImpl::sync_extra_menu_states() {
  if (!wEditor.CanCall()) {
    return;
  }
  const SA::EndOfLine eol = wEditor.EOLMode();
  CheckAMenuItem(IDM_EOL_CRLF, eol == SA::EndOfLine::CrLf);
  CheckAMenuItem(IDM_EOL_CR, eol == SA::EndOfLine::Cr);
  CheckAMenuItem(IDM_EOL_LF, eol == SA::EndOfLine::Lf);

  const Buffer *buf = CurrentBufferConst();
  const UniMode mode = buf ? buf->unicodeMode : UniMode::uni8Bit;
  CheckAMenuItem(IDM_ENCODING_DEFAULT, mode == UniMode::uni8Bit);
  CheckAMenuItem(IDM_ENCODING_UCS2BE, mode == UniMode::uni16BE);
  CheckAMenuItem(IDM_ENCODING_UCS2LE, mode == UniMode::uni16LE);
  CheckAMenuItem(IDM_ENCODING_UTF8, mode == UniMode::utf8);
  CheckAMenuItem(IDM_ENCODING_UCOOKIE, mode == UniMode::cookie);

  if (languageMenu.empty()) {
    return;
  }
  std::string ext_target;
  if (buf && !buf->overrideExtension.empty()) {
    const std::string &ov = buf->overrideExtension;
    const size_t dot = ov.rfind('.');
    ext_target = to_lower_ascii(dot == std::string::npos ? ov : ov.substr(dot + 1));
  } else if (buf && !buf->file.IsUntitled()) {
    ext_target = to_lower_ascii(buf->file.Extension().AsUTF8());
  }
  const std::string active_lexer = to_lower_ascii(wEditor.LexerLanguage());

  size_t matched = languageMenu.size();
  if (!ext_target.empty()) {
    for (size_t i = 0; i < languageMenu.size(); ++i) {
      if (to_lower_ascii(languageMenu[i].extension) == ext_target) {
        matched = i;
        break;
      }
    }
  }
  if (matched == languageMenu.size() &&
      (active_lexer.empty() || active_lexer == "null")) {
    for (size_t i = 0; i < languageMenu.size(); ++i) {
      const std::string menu_ext = to_lower_ascii(languageMenu[i].extension);
      if (menu_ext == "txt") {
        matched = i;
        break;
      }
    }
  }
  if (matched == languageMenu.size() && !active_lexer.empty()) {
    for (size_t i = 0; i < languageMenu.size(); ++i) {
      const std::string menu_ext = to_lower_ascii(languageMenu[i].extension);
      if (!menu_ext.empty() &&
          to_lower_ascii(props.GetNewExpandString("lexer.", "x." + menu_ext)) ==
              active_lexer) {
        matched = i;
        break;
      }
    }
  }

  for (size_t i = 0; i < languageMenu.size(); ++i) {
    CheckAMenuItem(IDM_LANGUAGE + static_cast<int>(i), i == matched);
  }
}

void SciTEHostImpl::scintilla_notify_trampoline(void *ctx,
                                                SCNotification *notification) {
  auto *self = static_cast<SciTEHostImpl *>(ctx);
  if (!self || !notification) {
    return;
  }
  try {
    self->Notify(notification);
  } catch (...) {
  }
}

void SciTEHostImpl::Trace(const char *s) {
  if (!s || !wOutput.CanCall()) {
    return;
  }
  SciTEBase::Trace(s);
  const std::string_view sv(s);
  if (is_lua_error_trace(sv)) {
    std::string msg(sv);
    while (!msg.empty() && (msg.front() == '\n' || msg.front() == '\r')) {
      msg.erase(0, 1);
    }
    while (!msg.empty() && (msg.back() == '\n' || msg.back() == '\r')) {
      msg.pop_back();
    }
    if (!msg.empty()) {
      emit_error(SCITE_ERR_INTERNAL, msg.c_str());
    }
  }
}

void SciTEHostImpl::Notify(SCNotification *notification) {
  const bool was_dirty = CurrentBufferConst() ? CurrentBufferConst()->isDirty : false;
  SciTEBase::Notify(notification);
  if (const Buffer *buf = CurrentBufferConst()) {
    if (buf->isDirty != was_dirty) {
      SciteEvent ev = make_event(SCITE_EV_DIRTY_CHANGED);
      ev.data.dirty_changed.index = buffers.Current();
      ev.data.dirty_changed.dirty = buf->isDirty;
      emit_event(ev);
    }
  }
  if (notification && notification->nmhdr.idFrom == IDM_SRCWIN &&
      notification->nmhdr.code == SCN_UPDATEUI &&
      (notification->updated & (SC_UPDATE_SELECTION | SC_UPDATE_CONTENT)) != 0) {
    maybe_emit_cursor_status();
  }
  if (notification && notification->nmhdr.code == SCN_ZOOM) {
    if (notification->nmhdr.idFrom == IDM_SRCWIN && wEditor.CanCall()) {
      const int32_t z =
          std::clamp<int32_t>(wEditor.Zoom(), kMinZoomLevel, kMaxZoomLevel);
      const std::string zs = std::to_string(z);
      if (saved_prefs_["magnification"] != zs) {
        saved_prefs_["magnification"] = zs;
        propsUser.Set("magnification", zs);
        save_persisted_prefs();
      }
    } else if (notification->nmhdr.idFrom == IDM_RUNWIN && wOutput.CanCall()) {
      const int32_t z =
          std::clamp<int32_t>(wOutput.Zoom(), kMinZoomLevel, kMaxZoomLevel);
      const std::string zs = std::to_string(z);
      if (saved_prefs_["output.magnification"] != zs) {
        saved_prefs_["output.magnification"] = zs;
        propsUser.Set("output.magnification", zs);
        save_persisted_prefs();
      }
    }
  }
}

// ---------------------------------------------------------------------------
// Public C ABI operations
// ---------------------------------------------------------------------------

SciteStatus SciTEHostImpl::new_buffer() {
  New();
  CheckMenus();
  sync_extra_menu_states();
  emit_tab_list_changed();
  emit_active_buffer_changed();
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::open_path(const char *path_utf8) {
  if (!path_utf8 || path_utf8[0] == '\0') {
    set_last_error("path_utf8 must not be empty");
    return SCITE_ERR_INVALID_ARG;
  }
#if !defined(_WIN32)
  struct stat st {};
  if (::stat(path_utf8, &st) != 0) {
    set_last_error(std::string("file does not exist: ") + path_utf8);
    return SCITE_ERR_IO;
  }
  if (!S_ISREG(st.st_mode)) {
    set_last_error(std::string("path is not a regular file: ") + path_utf8);
    return SCITE_ERR_IO;
  }
#endif
  const FilePath fp(GUI::StringFromUTF8(path_utf8));
  if (!fp.Exists()) {
    set_last_error(std::string("file does not exist: ") + path_utf8);
    return SCITE_ERR_IO;
  }
  const OpenFlags flags =
      static_cast<OpenFlags>(ofSynchronous | ofNoSaveIfDirty | ofQuiet);
  if (!Open(fp, flags)) {
    set_last_error(std::string("failed to open file: ") + path_utf8);
    return SCITE_ERR_IO;
  }
  CheckMenus();
  sync_extra_menu_states();
  emit_tab_list_changed();
  emit_active_buffer_changed();
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::save() {
  if (filePath.IsUntitled()) {
    set_last_error("cannot save untitled buffer without path");
    return SCITE_ERR_INVALID_ARG;
  }
  if (!Save(sfSynchronous)) {
    set_last_error("failed to save buffer");
    return SCITE_ERR_IO;
  }
  emit_tab_list_changed();
  emit_active_buffer_changed();
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::save_as_path(const char *path_utf8) {
  if (!path_utf8 || path_utf8[0] == '\0') {
    set_last_error("path_utf8 must not be empty");
    return SCITE_ERR_INVALID_ARG;
  }
  const FilePath dest(GUI::StringFromUTF8(path_utf8));
  if (!SaveBuffer(dest, sfSynchronous)) {
    set_last_error(std::string("failed to save file: ") + path_utf8);
    return SCITE_ERR_IO;
  }
  SetFileName(dest, true);
  if (Buffer *buf = CurrentBuffer()) {
    buf->isDirty = false;
    buf->file.Set(dest);
    buf->SetTimeFromFile();
    buf->CompleteLoading();
    buf->CompleteStoring();
  }
  wEditor.SetSavePoint();
  ReadProperties();
  CheckMenus();
  sync_extra_menu_states();
  emit_tab_list_changed();
  emit_active_buffer_changed();
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::save_copy(const char *path_utf8) {
  if (!path_utf8 || path_utf8[0] == '\0') {
    set_last_error("path_utf8 must not be empty");
    return SCITE_ERR_INVALID_ARG;
  }
  const FilePath dest(GUI::StringFromUTF8(path_utf8));
  if (!SaveBuffer(dest, sfSynchronous)) {
    set_last_error(std::string("failed to save copy: ") + path_utf8);
    return SCITE_ERR_IO;
  }
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::export_as(int32_t raw_format,
                                     const char *path_utf8) {
  if (!path_utf8 || path_utf8[0] == '\0') {
    set_last_error("path_utf8 must not be empty");
    return SCITE_ERR_INVALID_ARG;
  }
  switch (raw_format) {
  case SCITE_EXPORT_HTML:
  case SCITE_EXPORT_PDF:
  case SCITE_EXPORT_RTF:
  case SCITE_EXPORT_TEX:
  case SCITE_EXPORT_XML:
    break;
  default:
    set_last_error("invalid SciteExportFormat");
    return SCITE_ERR_INVALID_ARG;
  }
  const FilePath dest(GUI::StringFromUTF8(path_utf8));
  save_failed_ = false;
  {
    ScopedBoolFlag capture(capturing_save_failure_);
    switch (raw_format) {
    case SCITE_EXPORT_HTML:
      SaveToHTML(dest);
      break;
    case SCITE_EXPORT_PDF:
      SaveToPDF(dest);
      break;
    case SCITE_EXPORT_RTF:
      SaveToRTF(dest);
      break;
    case SCITE_EXPORT_TEX:
      SaveToTEX(dest);
      break;
    case SCITE_EXPORT_XML:
      SaveToXML(dest);
      break;
    default:
      break;
    }
  }
  if (save_failed_ || !dest.Exists()) {
    set_last_error(std::string("failed to export file: ") + path_utf8);
    return SCITE_ERR_IO;
  }
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::close_buffer(int32_t index) {
  if (index < 0 || index >= buffers.lengthVisible) {
    set_last_error("buffer index out of range");
    return SCITE_ERR_INVALID_ARG;
  }
  {
    ScopedBoolFlag sync_save(saving_synchronously_);
    CloseTab(index);
  }
  CheckMenus();
  sync_extra_menu_states();
  emit_tab_list_changed();
  emit_active_buffer_changed();
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::activate_buffer(int32_t index) {
  if (index < 0 || index >= buffers.length) {
    set_last_error("buffer index out of range");
    return SCITE_ERR_INVALID_ARG;
  }
  SetDocumentAt(index);
  CheckMenus();
  sync_extra_menu_states();
  emit_tab_list_changed();
  emit_active_buffer_changed();
  return SCITE_OK;
}

bool SciTEHostImpl::is_valid_command_id(int32_t cmd_id) const noexcept {
  if (cmd_id <= 0) {
    return false;
  }
  // File
  if ((cmd_id >= IDM_NEW && cmd_id <= IDM_SAVE) ||
      (cmd_id >= IDM_SAVEAS && cmd_id <= IDM_ALLOWACCESS) ||
      (cmd_id >= IDM_PRINTSETUP && cmd_id <= IDM_SAVESESSION) ||
      cmd_id == IDM_QUIT ||
      (cmd_id >= IDM_ENCODING_DEFAULT && cmd_id <= IDM_ENCODING_UCOOKIE)) {
    return true;
  }
  // Edit
  if ((cmd_id >= IDM_UNDO && cmd_id <= IDM_LINEREVERSE) ||
      (cmd_id >= IDM_GOTO && cmd_id <= IDM_BOOKMARK_SELECT_ALL) ||
      (cmd_id >= IDM_MATCHBRACE && cmd_id <= IDM_EXPAND_ENSURECHILDRENVISIBLE) ||
      (cmd_id >= IDM_UPRCASE && cmd_id <= IDM_DUPLICATE) ||
      cmd_id == IDM_INCSEARCH ||
      (cmd_id >= IDM_ENTERSELECTION && cmd_id <= IDM_FILTER) ||
      (cmd_id >= IDM_PREVMATCHPPC && cmd_id <= IDM_SELECTTONEXTMATCHPPC)) {
    return true;
  }
  // Tools
  if ((cmd_id >= IDM_COMPILE && cmd_id <= IDM_STOPEXECUTE) ||
      (cmd_id >= IDM_NEXTMSG && cmd_id <= IDM_CLEAN) ||
      (cmd_id >= IDM_MACRORECORD && cmd_id <= IDM_MACROLIST)) {
    return true;
  }
  // Options
  if ((cmd_id >= IDM_SPLITVERTICAL && cmd_id <= IDM_READONLY) ||
      cmd_id == IDM_CLEAROUTPUT || cmd_id == IDM_SWITCHPANE ||
      (cmd_id >= IDM_EOL_CRLF && cmd_id <= IDM_EOL_CONVERT) ||
      cmd_id == IDM_TABSIZE || cmd_id == IDM_MONOFONT ||
      (cmd_id >= IDM_OPENLOCALPROPERTIES &&
       cmd_id <= IDM_OPENDIRECTORYPROPERTIES)) {
    return true;
  }
  // Buffers
  if ((cmd_id >= IDM_PREVFILE && cmd_id <= IDM_SAVEALL) ||
      (cmd_id >= IDM_PREVFILESTACK && cmd_id <= IDM_MOVETABLEFT)) {
    return true;
  }
  // Help
  if (cmd_id >= IDM_HELP && cmd_id <= IDM_HELP_SCITE) {
    return true;
  }
  // Dynamic ranges with strict bounds checks against live containers.
  if (cmd_id >= fileStackCmdID && cmd_id < fileStackCmdID + fileStackMax) {
    return true;
  }
  if (cmd_id >= IDM_TOOLS && cmd_id < IDM_TOOLS + toolMax) {
    return true;
  }
  if (cmd_id >= bufferCmdID && cmd_id < bufferCmdID + bufferMax) {
    const size_t buf_idx = static_cast<size_t>(cmd_id - bufferCmdID);
    const size_t live_count =
        buffers.lengthVisible > 0
            ? std::min(static_cast<size_t>(buffers.lengthVisible),
                       buffers.buffers.size())
            : 0;
    return buf_idx < live_count;
  }
  if (cmd_id >= importCmdID && cmd_id < importCmdID + importMax) {
    return true;
  }
  if (cmd_id >= IDM_LANGUAGE && cmd_id < IDM_LANGUAGE + maxLanguages) {
    const size_t lang_idx = static_cast<size_t>(cmd_id - IDM_LANGUAGE);
    return lang_idx < languageMenu.size();
  }
  return false;
}

SciteStatus SciTEHostImpl::execute_command_id(int32_t idm_cmd_id) {
  if (!is_valid_command_id(idm_cmd_id)) {
    set_last_error("invalid or out-of-range IDM command ID");
    return SCITE_ERR_INVALID_ARG;
  }
  if (idm_cmd_id == IDM_SPLITVERTICAL) {
    const GUI::Rectangle rc = GetClientRectangle();
    if (rc.Width() <= 0 || rc.Height() <= 0) {
      // Avoid division by zero inside upstream SciTEBase::MenuCommand.
      splitVertical = !splitVertical;
      heightOutput = NormaliseSplit(heightOutput);
      CheckMenus();
      emit_chrome_visibility();
      return SCITE_OK;
    }
  }
  const bool needs_sync_save =
      idm_cmd_id == IDM_CLOSE || idm_cmd_id == IDM_CLOSEALL ||
      idm_cmd_id == IDM_COMPILE || idm_cmd_id == IDM_BUILD ||
      idm_cmd_id == IDM_CLEAN || idm_cmd_id == IDM_GO;
  if (needs_sync_save) {
    ScopedBoolFlag sync_save(saving_synchronously_);
    MenuCommand(idm_cmd_id, 0);
  } else {
    MenuCommand(idm_cmd_id, 0);
  }
  persist_pref_after_command(idm_cmd_id);
  CheckMenus();
  sync_extra_menu_states();
  if (is_chrome_command(idm_cmd_id)) {
    emit_chrome_visibility();
  }
  if (is_tab_list_command(idm_cmd_id)) {
    emit_tab_list_changed();
  }
  emit_active_buffer_changed();
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::reload_properties() {
  refresh_homes();
  languageMenu.clear();
  shortCutItemList.clear();
  localiser.read = false;
  ReadEnvironment();
  ReadGlobalPropFile();
  load_saved_prefs_into_props();
  ReadAbbrevPropFile();
  ReadPropertiesInitial();
  ReadLocalPropFile();
  ReadDirectoryPropFile();
  ReadProperties();
  SetIndentSettings();
  wEditor.ColouriseAll();
  CheckMenus();
  sync_extra_menu_states();
  emit_active_buffer_changed();
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::copy_utf8_result(const std::string &val,
                                            char *out_buf, size_t cap,
                                            size_t *out_needed,
                                            const char *too_small_msg) {
  const size_t needed = val.size() + 1;
  *out_needed = needed;
  if (!out_buf) {
    return SCITE_OK;
  }
  if (cap < needed) {
    if (cap > 0) {
      std::memcpy(out_buf, val.data(), cap - 1);
      out_buf[cap - 1] = '\0';
    }
    set_last_error(too_small_msg);
    return SCITE_ERR_INVALID_ARG;
  }
  std::memcpy(out_buf, val.data(), val.size());
  out_buf[val.size()] = '\0';
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::get_property(const char *key_utf8, char *out_buf,
                                        size_t cap, size_t *out_needed) {
  if (!key_utf8 || !out_needed) {
    set_last_error("key_utf8 and out_needed must not be null");
    return SCITE_ERR_INVALID_ARG;
  }
  const std::string val = props.GetExpandedString(key_utf8);
  return copy_utf8_result(val, out_buf, cap, out_needed,
                          "output buffer too small for property value");
}

SciteStatus SciTEHostImpl::localize_string(const char *key_utf8, char *out_buf,
                                           size_t cap, size_t *out_needed) {
  if (!key_utf8 || !out_needed) {
    set_last_error("key_utf8 and out_needed must not be null");
    return SCITE_ERR_INVALID_ARG;
  }
  const std::string val = GUI::UTF8FromString(localiser.Text(key_utf8, true));
  return copy_utf8_result(val, out_buf, cap, out_needed,
                          "output buffer too small for localized string");
}

bool SciTEHostImpl::apply_language_override(const std::string &name) {
  const std::string target_lower = to_lower_ascii(strip_mnemonic(name));
  std::string ext_target = target_lower;
  if (!ext_target.empty() && ext_target[0] == '.') {
    ext_target.erase(0, 1);
  }

  // 1. Match upstream language menu entries (label or extension).
  for (size_t i = 0; i < languageMenu.size(); ++i) {
    const std::string menu_label =
        to_lower_ascii(strip_mnemonic(languageMenu[i].menuItem));
    const std::string menu_ext = to_lower_ascii(languageMenu[i].extension);
    if (menu_label == target_lower || menu_ext == ext_target) {
      SetOverrideLanguage(static_cast<int>(i));
      return true;
    }
  }

  // 2. Match extension directly via properties (e.g. "rs", "py", "cpp").
  const std::string candidate_ext = "x." + ext_target;
  if (!props.GetNewExpandString("lexer.", candidate_ext).empty()) {
    const FilePosition fp = GetFilePosition();
    EnsureRangeVisible(wEditor, SA::Span(0, wEditor.Length()), false);
    wEditor.ClearDocumentStyle();
    CurrentBuffer()->overrideExtension = candidate_ext;
    ReadProperties();
    SetIndentSettings();
    wEditor.ColouriseAll();
    DisplayAround(fp);
    return true;
  }

  // 3. Direct Lexilla lexer name fallback (handles languages whose .properties
  //    was excluded or not in languageMenu).
  std::string lexer_alias = target_lower;
  if (lexer_alias == "c++" || lexer_alias == "cxx" || lexer_alias == "cc") {
    lexer_alias = "cpp";
  }
  if (Scintilla::ILexer5 *lexer = Lexilla::MakeLexer(lexer_alias)) {
    wEditor.ClearDocumentStyle();
    wEditor.SetILexer(lexer);
    language = lexer_alias;
    lexLanguage = wEditor.Lexer();
    props.Set("Language", language);
    SetStyleFor(wEditor, "*");
    SetStyleFor(wEditor, language.c_str());
    wEditor.ColouriseAll();
    return true;
  }

  return false;
}

SciteStatus SciTEHostImpl::set_language(const char *language_name) {
  if (!language_name || !is_allowed_language_name(language_name)) {
    set_last_error(
        "language_name must be 1..64 chars matching [A-Za-z0-9._+-]");
    return SCITE_ERR_INVALID_ARG;
  }
  if (!apply_language_override(language_name)) {
    set_last_error(std::string("unknown language: ") + language_name);
    return SCITE_ERR_INVALID_ARG;
  }
  CheckMenus();
  sync_extra_menu_states();
  emit_active_buffer_changed();
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::send_message(ScitePane pane, uint32_t msg,
                                        uintptr_t wparam, intptr_t lparam,
                                        intptr_t *out_result) {
  GUI::ScintillaWindow *target = nullptr;
  if (pane == SCITE_PANE_EDITOR) {
    target = &wEditor;
  } else if (pane == SCITE_PANE_OUTPUT) {
    target = &wOutput;
  } else {
    set_last_error("invalid ScitePane for send_message");
    return SCITE_ERR_INVALID_ARG;
  }
  if (!target->CanCall()) {
    set_last_error("Scintilla view is not initialized");
    return SCITE_ERR_INTERNAL;
  }
  const intptr_t res = target->Send(msg, wparam, lparam);
  if (out_result) {
    *out_result = res;
  }
  return SCITE_OK;
}

void SciTEHostImpl::apply_find_params(const SciteFindParams &params) {
  findWhat = params.find_text ? params.find_text : "";
  replaceWhat = params.replace_text ? params.replace_text : "";
  matchCase = params.match_case;
  wholeWord = params.whole_word;
  regExp = params.reg_exp;
  wrapFind = params.wrap_around;
  reverseFind = params.search_up;
  unSlash = params.transform_backslash;
}

SA::Position SciTEHostImpl::find_next_word_start(bool reverse_direction) {
  std::string find_target = EncodeString(findWhat);
  if (unSlash) {
    find_target = regExp ? UnSlashLowOctalString(find_target)
                         : UnSlashString(find_target);
  }
  if (find_target.empty()) {
    return -1;
  }

  SA::FindOption flags = SA::FindOption::WordStart;
  if (wholeWord) {
    flags |= SA::FindOption::WholeWord;
  }
  if (matchCase) {
    flags |= SA::FindOption::MatchCase;
  }
  if (regExp) {
    flags |= SA::FindOption::RegExp;
    if (props.GetInt("find.replace.regexp.posix")) {
      flags |= SA::FindOption::Posix;
    }
    if (props.GetInt("find.replace.regexp.cpp11")) {
      flags |= SA::FindOption::Cxx11RegEx;
    }
  }

  const SA::Position length_doc = wEditor.Length();
  const SA::Span range_sel = wEditor.SelectionSpan();
  const SA::Span range_search = reverse_direction
                                    ? SA::Span(range_sel.start, 0)
                                    : SA::Span(range_sel.end, length_doc);

  wEditor.SetSearchFlags(flags);
  const bool not_empty_at_start_re = regExp && (range_sel.Length() == 0);
  SA::Position pos_find =
      FindInTarget(find_target, range_search, not_empty_at_start_re);
  if (pos_find == -1 && wrapFind) {
    const SA::Span range_all = reverse_direction ? SA::Span(length_doc, 0)
                                                 : SA::Span(0, length_doc);
    pos_find = FindInTarget(find_target, range_all, false);
    if (pos_find >= 0) {
      WarnUser(warnFindWrapped);
    }
  }
  if (pos_find < 0) {
    havefound = false;
    failedfind = true;
  } else {
    havefound = true;
    failedfind = false;
    const SA::Span range_target = wEditor.TargetSpan();
    EnsureRangeVisible(wEditor, range_target);
    wEditor.ScrollRange(range_target.start, range_target.end);
    SetSelection(range_target.start, range_target.end);
  }
  return pos_find;
}

SciteStatus SciTEHostImpl::find_text(const SciteFindParams *params,
                                     bool *out_found) {
  if (!params || !params->find_text || params->find_text[0] == '\0' ||
      !out_found) {
    set_last_error("params, non-empty find_text, and out_found are required");
    return SCITE_ERR_INVALID_ARG;
  }
  *out_found = false;
  apply_find_params(*params);
  const SA::Position pos = params->word_start
                               ? find_next_word_start(params->search_up)
                               : FindNext(params->search_up, false);
  *out_found = (pos >= 0);
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::replace_text(const SciteFindParams *params,
                                        int32_t *out_count) {
  if (!params || !params->find_text || params->find_text[0] == '\0') {
    set_last_error("params and non-empty find_text are required");
    return SCITE_ERR_INVALID_ARG;
  }
  if (params->word_start) {
    set_last_error("word_start is not supported for replace_text");
    return SCITE_ERR_UNSUPPORTED;
  }
  if (out_count) {
    *out_count = 0;
  }
  apply_find_params(*params);
  if (params->replace_all) {
    const intptr_t replaced = ReplaceAll(params->in_selection);
    if (replaced == -1) {
      set_last_error("find_text must not be empty");
      return SCITE_ERR_INVALID_ARG;
    }
    if (out_count) {
      const intptr_t clamped = std::min<intptr_t>(
          replaced > 0 ? replaced : 0, std::numeric_limits<int32_t>::max());
      *out_count = static_cast<int32_t>(clamped);
    }
    return SCITE_OK;
  }

  if (params->in_selection && !params->replace_all) {
    set_last_error("in_selection is only supported when replace_all is true");
    return SCITE_ERR_UNSUPPORTED;
  }

  // Single replace via upstream SciTEBase::ReplaceOnce.
  // Always re-verify the match against the supplied params so a stale
  // selection/havefound from an earlier search cannot be overwritten.
  havefound = false;
  const SA::Span range_sel = wEditor.SelectionSpan();
  const SA::Position collapse_pos =
      params->search_up ? range_sel.end : range_sel.start;
  SetSelection(collapse_pos, collapse_pos);
  const SA::Position pos = FindNext(params->search_up, false);
  if (pos >= 0 && havefound) {
    ReplaceOnce(false);
    if (out_count) {
      *out_count = 1;
    }
  }
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::goto_line(int64_t line_1based) {
  if (line_1based < 1) {
    set_last_error("line_1based must be >= 1");
    return SCITE_ERR_INVALID_ARG;
  }
  const SA::Line max_line =
      wEditor.CanCall() ? std::max<SA::Line>(1, wEditor.LineCount()) : 1;
  const SA::Line target_1based =
      line_1based > static_cast<int64_t>(max_line)
          ? max_line
          : static_cast<SA::Line>(line_1based);
  GotoLineEnsureVisible(target_1based - 1);
  maybe_emit_cursor_status();
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::set_tab_size(int32_t tab_width, bool use_tabs) {
  return set_indentation(tab_width, tab_width, use_tabs);
}

SciteStatus SciTEHostImpl::set_indentation(int32_t tab_width,
                                           int32_t indent_size,
                                           bool use_tabs) {
  if (tab_width < kMinTabWidth || tab_width > kMaxTabWidth) {
    set_last_error("tab_width must be between 1 and 64");
    return SCITE_ERR_INVALID_ARG;
  }
  if (indent_size < kMinTabWidth || indent_size > kMaxTabWidth) {
    set_last_error("indent_size must be between 1 and 64");
    return SCITE_ERR_INVALID_ARG;
  }
  wEditor.SetTabWidth(tab_width);
  wEditor.SetIndent(indent_size);
  wEditor.SetUseTabs(use_tabs);
  propsUser.Set("tabsize", std::to_string(tab_width));
  propsUser.Set("indent.size", std::to_string(indent_size));
  propsUser.Set("use.tabs", use_tabs ? "1" : "0");
  record_pref_int("tabsize", tab_width);
  record_pref_int("indent.size", indent_size);
  record_pref_int("use.tabs", use_tabs ? 1 : 0);
  save_persisted_prefs();
  emit_active_buffer_changed();
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::set_output_size(bool vertical_split,
                                           int32_t size_px) {
  if (size_px < kMinOutputSizePx || size_px > kMaxOutputSizePx) {
    set_last_error("output size must be between 40 and 65536");
    return SCITE_ERR_INVALID_ARG;
  }
  // Upstream SciTEProps.cxx maps output.vertical.size -> bottom split height
  // and output.horizontal.size -> right split width.
  if (vertical_split) {
    saved_output_width_ = size_px;
    propsUser.Set("output.horizontal.size", std::to_string(size_px));
    record_pref_int("output.horizontal.size", size_px);
  } else {
    saved_output_height_ = size_px;
    propsUser.Set("output.vertical.size", std::to_string(size_px));
    record_pref_int("output.vertical.size", size_px);
  }
  if (vertical_split == splitVertical) {
    previousHeightOutput = size_px;
    if (heightOutput > 0) {
      heightOutput = size_px;
    }
  }
  save_persisted_prefs();
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::get_ui_prefs(SciteUiPrefs *out_prefs) {
  if (!out_prefs) {
    set_last_error("out_prefs must not be null");
    return SCITE_ERR_INVALID_ARG;
  }
  const int32_t raw_tab = wEditor.CanCall() ? wEditor.TabWidth() : props.GetInt("tabsize", 8);
  const int32_t raw_indent = wEditor.CanCall() ? wEditor.Indent() : props.GetInt("indent.size", raw_tab);
  const int32_t eff_indent = raw_indent > 0 ? raw_indent : raw_tab;
  out_prefs->tab_width = std::clamp(raw_tab, kMinTabWidth, kMaxTabWidth);
  out_prefs->indent_size = std::clamp(eff_indent, kMinTabWidth, kMaxTabWidth);
  out_prefs->use_tabs = wEditor.CanCall() ? wEditor.UseTabs() : (props.GetInt("use.tabs", 1) != 0);
  out_prefs->split_vertical = splitVertical;
  out_prefs->show_output = heightOutput > 0;
  out_prefs->output_height = saved_output_height_;
  out_prefs->output_width = saved_output_width_;
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::adjust_zoom(int32_t delta) {
  const bool target_output = wOutput.CanCall() && wOutput.Focus();
  GUI::ScintillaWindow &pane = target_output ? wOutput : wEditor;
  if (!pane.CanCall()) {
    return SCITE_OK;
  }
  const int32_t next =
      delta == 0
          ? 0
          : std::clamp<int32_t>(pane.Zoom() + (delta > 0 ? 1 : -1),
                                kMinZoomLevel, kMaxZoomLevel);
  pane.SetZoom(next);
  const char *key = target_output ? "output.magnification" : "magnification";
  const std::string zs = std::to_string(next);
  saved_prefs_[key] = zs;
  propsUser.Set(key, zs);
  save_persisted_prefs();
  return SCITE_OK;
}

void SciTEHostImpl::load_saved_prefs_into_props() {
  if (resolved_user_home_.empty()) {
    return;
  }
  const std::filesystem::path prefs_path =
      std::filesystem::path(resolved_user_home_) / kSavedPrefsFilename;
  std::error_code ec;
  if (!std::filesystem::is_regular_file(prefs_path, ec) || ec) {
    return;
  }
  PropSetFile file_props;
  const FilePath fp(GUI::StringFromUTF8(prefs_path.string()));
  file_props.Read(fp, fp.Directory(), filter, nullptr, 0);

  const char *key = nullptr;
  const char *val = nullptr;
  bool more = file_props.GetFirst(key, val);
  while (more) {
    if (key && val && is_allowed_pref_key(key)) {
      const std::string_view key_sv(key);
      const bool is_zoom_key =
          key_sv == "magnification" || key_sv == "output.magnification";
      int32_t num = 0;
      if (parse_strict_int(val, num, is_zoom_key)) {
        bool valid = true;
        if (is_zoom_key) {
          valid = (num >= kMinZoomLevel && num <= kMaxZoomLevel);
        } else if (key_sv == "tabsize" || key_sv == "indent.size") {
          valid = (num >= kMinTabWidth && num <= kMaxTabWidth);
        } else if (key_sv == "output.vertical.size" ||
                   key_sv == "output.horizontal.size") {
          valid = (num >= kMinOutputSizePx && num <= kMaxOutputSizePx);
        } else if (key_sv == "margin.width" ||
                   key_sv == "fold.margin.width") {
          valid = (num >= 0 && num <= 200);
        } else {
          valid = (num == 0 || num == 1);
        }
        if (valid) {
          const std::string normalized = std::to_string(num);
          saved_prefs_[key] = normalized;
          propsUser.Set(key, normalized);
          if (std::string_view(key) == "output.vertical.size") {
            saved_output_height_ = num;
          } else if (std::string_view(key) == "output.horizontal.size") {
            saved_output_width_ = num;
          }
        }
      }
    }
    more = file_props.GetNext(key, val);
  }
  if (saved_output_height_ == 0) {
    const int32_t v = props.GetInt("output.vertical.size", 0);
    if (v >= kMinOutputSizePx && v <= kMaxOutputSizePx) {
      saved_output_height_ = v;
    }
  }
  if (saved_output_width_ == 0) {
    const int32_t h = props.GetInt("output.horizontal.size", 0);
    if (h >= kMinOutputSizePx && h <= kMaxOutputSizePx) {
      saved_output_width_ = h;
    }
  }
}

void SciTEHostImpl::record_pref_int(const char *key, int32_t value) {
  if (!key || !is_allowed_pref_key(key)) {
    return;
  }
  saved_prefs_[key] = std::to_string(value);
}

void SciTEHostImpl::save_persisted_prefs() {
  if (resolved_user_home_.empty() || saved_prefs_.empty()) {
    return;
  }
  try {
    const std::filesystem::path dir(resolved_user_home_);
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    if (ec) {
      set_last_error("failed to create user settings directory");
      return;
    }
    const std::filesystem::path target = dir / kSavedPrefsFilename;
    const std::filesystem::path tmp =
        dir / (std::string(kSavedPrefsFilename) + ".tmp");
    FILE *fp = std::fopen(tmp.string().c_str(), "wb");
    if (!fp) {
      set_last_error("failed to write user settings file");
      return;
    }
    std::fputs("# Managed by SciTE++ — interactive UI preferences\n", fp);
    for (const auto &[key, val] : saved_prefs_) {
      if (is_allowed_pref_key(key)) {
        std::fprintf(fp, "%s=%s\n", key.c_str(), val.c_str());
      }
    }
    const int flush_rc = std::fflush(fp);
    const int close_rc = std::fclose(fp);
    if (flush_rc != 0 || close_rc != 0) {
      std::filesystem::remove(tmp, ec);
      set_last_error("failed to flush user settings file");
      return;
    }
#if !defined(_WIN32)
    ::chmod(tmp.string().c_str(), 0600);
#endif
    std::filesystem::rename(tmp, target, ec);
    if (ec) {
      std::error_code rm_ec;
      std::filesystem::remove(tmp, rm_ec);
      set_last_error("failed to finalize user settings file");
    }
  } catch (...) {
  }
}

void SciTEHostImpl::persist_pref_after_command(int32_t idm_cmd_id) {
  switch (idm_cmd_id) {
  case IDM_LINENUMBERMARGIN:
    record_pref_int("line.margin.visible", lineNumbers ? 1 : 0);
    propsUser.Set("line.margin.visible", lineNumbers ? "1" : "0");
    save_persisted_prefs();
    break;
  case IDM_VIEWSPACE: {
    const bool on = wEditor.CanCall() &&
                    wEditor.ViewWS() != SA::WhiteSpace::Invisible;
    record_pref_int("view.whitespace", on ? 1 : 0);
    propsUser.Set("view.whitespace", on ? "1" : "0");
    save_persisted_prefs();
    break;
  }
  case IDM_VIEWEOL: {
    const bool on = wEditor.CanCall() && wEditor.ViewEOL();
    record_pref_int("view.eol", on ? 1 : 0);
    propsUser.Set("view.eol", on ? "1" : "0");
    save_persisted_prefs();
    break;
  }
  case IDM_VIEWGUIDES: {
    const bool on = wEditor.CanCall() &&
                    wEditor.IndentationGuides() != SA::IndentView::None;
    record_pref_int("view.indentation.guides", on ? 1 : 0);
    propsUser.Set("view.indentation.guides", on ? "1" : "0");
    save_persisted_prefs();
    break;
  }
  case IDM_SELMARGIN: {
    const int32_t w = margin ? (marginWidth > 0 ? marginWidth : 16) : 0;
    record_pref_int("margin.width", w);
    propsUser.Set("margin.width", std::to_string(w));
    save_persisted_prefs();
    break;
  }
  case IDM_FOLDMARGIN: {
    const int32_t w =
        foldMargin ? (foldMarginWidth > 0 ? foldMarginWidth : foldMarginWidthDefault) : 0;
    record_pref_int("fold.margin.width", w);
    propsUser.Set("fold.margin.width", std::to_string(w));
    save_persisted_prefs();
    break;
  }
  case IDM_WRAP:
    record_pref_int("wrap", wrap ? 1 : 0);
    propsUser.Set("wrap", wrap ? "1" : "0");
    save_persisted_prefs();
    break;
  case IDM_WRAPOUTPUT:
    record_pref_int("output.wrap", wrapOutput ? 1 : 0);
    propsUser.Set("output.wrap", wrapOutput ? "1" : "0");
    save_persisted_prefs();
    break;
  case IDM_SPLITVERTICAL:
    record_pref_int("split.vertical", splitVertical ? 1 : 0);
    propsUser.Set("split.vertical", splitVertical ? "1" : "0");
    save_persisted_prefs();
    break;
  case IDM_TOGGLEOUTPUT: {
    const bool hidden = heightOutput <= 0;
    record_pref_int("output.initial.hide", hidden ? 1 : 0);
    propsUser.Set("output.initial.hide", hidden ? "1" : "0");
    save_persisted_prefs();
    break;
  }
  default:
    break;
  }
}

SciteStatus SciTEHostImpl::set_parameters(const SciteKeyValue *pairs,
                                          size_t count) {
  if (count > kMaxParameterPairs) {
    set_last_error("parameter pair count exceeds maximum limit");
    return SCITE_ERR_INVALID_ARG;
  }
  if (count > 0 && !pairs) {
    set_last_error("pairs must not be null when count > 0");
    return SCITE_ERR_INVALID_ARG;
  }
  for (size_t i = 0; i < count; ++i) {
    if (!pairs[i].key || pairs[i].key[0] == '\0') {
      continue;
    }
    const char *val = pairs[i].value ? pairs[i].value : "";
    props.Set(pairs[i].key, val);
  }
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::save_session(const char *path_utf8) {
  if (!path_utf8 || path_utf8[0] == '\0') {
    set_last_error("path_utf8 must not be empty");
    return SCITE_ERR_INVALID_ARG;
  }
  const FilePath session_path(GUI::StringFromUTF8(path_utf8));
  const FilePath parent = session_path.Directory();
  if (!parent.IsUntitled() && parent.IsSet() && !parent.Exists()) {
    set_last_error(std::string("session directory does not exist: ") +
                   parent.AsUTF8());
    return SCITE_ERR_IO;
  }
  if (session_path.Exists()) {
    FILE *probe = std::fopen(path_utf8, "r+b");
    if (!probe) {
      set_last_error(std::string("session file is not writable: ") + path_utf8);
      return SCITE_ERR_IO;
    }
    std::fclose(probe);
  }
  SaveSessionFile(session_path.AsInternal());
  if (!session_path.Exists()) {
    set_last_error(std::string("failed to save session: ") + path_utf8);
    return SCITE_ERR_IO;
  }
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::load_session(const char *path_utf8) {
  if (!path_utf8 || path_utf8[0] == '\0') {
    set_last_error("path_utf8 must not be empty");
    return SCITE_ERR_INVALID_ARG;
  }
  const FilePath session_path(GUI::StringFromUTF8(path_utf8));
  if (!session_path.Exists()) {
    set_last_error(std::string("session file does not exist: ") + path_utf8);
    return SCITE_ERR_IO;
  }
  LoadSessionFile(session_path.AsInternal());
  RestoreSession();
  CheckMenus();
  sync_extra_menu_states();
  emit_tab_list_changed();
  emit_active_buffer_changed();
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::request_quit(bool *out_allow_quit) {
  if (!out_allow_quit) {
    set_last_error("out_allow_quit must not be null");
    return SCITE_ERR_INVALID_ARG;
  }
  bool has_dirty = false;
  const BufferIndex raw_count =
      buffers.lengthVisible > 0 ? buffers.lengthVisible : 0;
  const size_t count =
      std::min(static_cast<size_t>(raw_count), buffers.buffers.size());
  for (size_t i = 0; i < count; ++i) {
    if (buffers.buffers[i].isDirty) {
      has_dirty = true;
      break;
    }
  }
  *out_allow_quit = !has_dirty;
  return SCITE_OK;
}

// ---------------------------------------------------------------------------
// SciTEBase pure-virtual hooks
// ---------------------------------------------------------------------------

void SciTEHostImpl::TabInsert(int, const GUI::gui_char *) {}

void SciTEHostImpl::TabSelect(int) {}

void SciTEHostImpl::RemoveAllTabs() {}

void SciTEHostImpl::WarnUser(int) {}

void SciTEHostImpl::GetWindowPosition(int *left, int *top, int *width,
                                      int *height, int *maximize) {
  if (left) *left = 0;
  if (top) *top = 0;
  if (width) *width = 1024;
  if (height) *height = 768;
  if (maximize) *maximize = 0;
}

bool SciTEHostImpl::OpenDialog(const FilePath &, const GUI::gui_string &) {
  return backend_ && backend_->open_dialog(this) == SCITE_OK;
}

bool SciTEHostImpl::SaveAsDialog() {
  if (!backend_) {
    return false;
  }
  if (!saving_synchronously_) {
    return backend_->save_dialog(this) == SCITE_OK;
  }
  const std::string suggested =
      filePath.IsUntitled() ? "Untitled" : filePath.Name().AsUTF8();
  std::string selected_path;
  if (!backend_->save_path_dialog_modal(this, suggested, selected_path) ||
      selected_path.empty()) {
    return false;
  }
  const SciteStatus st = save_as_path(selected_path.c_str());
  if (st != SCITE_OK) {
    emit_error(st, last_error());
    return false;
  }
  return true;
}
void SciTEHostImpl::export_via_dialog(int32_t format, const char *ext) {
  if (!backend_) {
    return;
  }
  std::string suggested = filePath.IsUntitled() ? "Untitled" : filePath.BaseName().AsUTF8();
  suggested += ext;
  const SciteStatus st = backend_->save_path_dialog(
      this, suggested, [this, format](const char *path_utf8) {
        if (!path_utf8 || path_utf8[0] == '\0') {
          return;
        }
        const SciteStatus ex_st = export_as(format, path_utf8);
        if (ex_st != SCITE_OK) {
          emit_error(ex_st, last_error());
        }
      });
  if (st != SCITE_OK && st != SCITE_ERR_UNSUPPORTED) {
    emit_error(st, last_error());
  }
}

void SciTEHostImpl::SaveACopy() {
  if (!backend_) {
    return;
  }
  const std::string suggested =
      filePath.IsUntitled() ? "Untitled-copy.txt" : filePath.Name().AsUTF8();
  const SciteStatus st = backend_->save_path_dialog(
      this, suggested, [this](const char *path_utf8) {
        if (!path_utf8 || path_utf8[0] == '\0') {
          return;
        }
        const SciteStatus copy_st = save_copy(path_utf8);
        if (copy_st != SCITE_OK) {
          emit_error(copy_st, last_error());
        }
      });
  if (st != SCITE_OK && st != SCITE_ERR_UNSUPPORTED) {
    emit_error(st, last_error());
  }
}
void SciTEHostImpl::SaveAsHTML() { export_via_dialog(SCITE_EXPORT_HTML, ".html"); }
void SciTEHostImpl::SaveAsRTF() { export_via_dialog(SCITE_EXPORT_RTF, ".rtf"); }
void SciTEHostImpl::SaveAsPDF() { export_via_dialog(SCITE_EXPORT_PDF, ".pdf"); }
void SciTEHostImpl::SaveAsTEX() { export_via_dialog(SCITE_EXPORT_TEX, ".tex"); }
void SciTEHostImpl::SaveAsXML() { export_via_dialog(SCITE_EXPORT_XML, ".xml"); }

FilePath SciTEHostImpl::GetDefaultDirectory() {
  return FilePath(GUI::StringFromUTF8(resolved_default_home_));
}

FilePath SciTEHostImpl::GetSciteDefaultHome() {
  refresh_homes();
  return FilePath(GUI::StringFromUTF8(resolved_default_home_));
}

FilePath SciTEHostImpl::GetSciteUserHome() {
  refresh_homes();
  return FilePath(GUI::StringFromUTF8(resolved_user_home_));
}

void SciTEHostImpl::Find() {}

SciTEBase::MessageBoxChoice SciTEHostImpl::WindowMessageBox(
    GUI::Window &, const GUI::gui_string &msg, MessageBoxStyle style) {
  if (capturing_save_failure_) {
    save_failed_ = true;
    return MessageBoxChoice::ok;
  }
  if (!backend_) {
    return MessageBoxChoice::ok;
  }
  const MessageBoxChoiceKind choice =
      backend_->message_box(GUI::UTF8FromString(msg), style);
  switch (choice) {
  case MessageBoxChoiceKind::cancel:
    return MessageBoxChoice::cancel;
  case MessageBoxChoiceKind::yes:
    return MessageBoxChoice::yes;
  case MessageBoxChoiceKind::no:
    return MessageBoxChoice::no;
  case MessageBoxChoiceKind::ok:
  default:
    return MessageBoxChoice::ok;
  }
}

void SciTEHostImpl::FindMessageBox(const std::string &, const std::string *) {}
void SciTEHostImpl::FindIncrement() {}
void SciTEHostImpl::Filter() {}
void SciTEHostImpl::FindInFiles() {}
void SciTEHostImpl::Replace() {}
void SciTEHostImpl::DestroyFindReplace() noexcept {}
void SciTEHostImpl::GoLineDialog() {}
void SciTEHostImpl::AbbrevDialog() {}
void SciTEHostImpl::TabSizeDialog() {
  SciteEvent ev = make_event(SCITE_EV_OPEN_CHILD_DIALOG);
  ev.data.dialog = SCITE_DIALOG_TAB_SIZE;
  emit_event(ev);
}
bool SciTEHostImpl::ParametersOpen() { return false; }
void SciTEHostImpl::ParamGrab() {}
bool SciTEHostImpl::ParametersDialog(bool) { return false; }
void SciTEHostImpl::FindReplace(bool) {}
void SciTEHostImpl::post_task(std::function<void()> fn) {
  if (!backend_ || !job_alive_) {
    return;
  }
  std::shared_ptr<std::atomic<bool>> alive = job_alive_;
  backend_->post_main_thread_task(
      [alive, fn = std::move(fn)]() mutable {
        if (!alive->load(std::memory_order_acquire)) {
          return;
        }
        try {
          fn();
        } catch (...) {
        }
      });
}

void SciTEHostImpl::ensure_output_errorlist_lexer() {
  if (!wOutput.CanCall()) {
    return;
  }
  if (wOutput.LexerLanguage() != "errorlist") {
    if (Scintilla::ILexer5 *lexer = Lexilla::MakeLexer("errorlist")) {
      wOutput.SetILexer(lexer);
      SetStyleFor(wOutput, "errorlist");
    }
  }
}

void SciTEHostImpl::colourise_output_from(SA::Position prev_len) {
  if (!wOutput.CanCall()) {
    return;
  }
  const SA::Position new_len = wOutput.Length();
  if (new_len <= 0) {
    return;
  }
  SA::Position start = 0;
  if (prev_len > 0) {
    const SA::Line start_line =
        wOutput.LineFromPosition(std::min(prev_len, new_len));
    start = wOutput.LineStart(start_line);
  }
  if (new_len > start) {
    wOutput.Colourise(start, new_len);
  }
}

void SciTEHostImpl::finish_job_execution(bool cancelled) {
  const std::string label = current_job_label_;
  current_job_label_.clear();
  pending_after_success_.reset();
  if (cancelled) {
    jobQueue.isBuilding = false;
  }
  job_output_pane_bytes_ = 0;
  job_output_truncated_ = false;
  jobQueue.ClearJobs();
  jobQueue.SetExecuting(false);
  icmd_ = 0;
  CheckMenus();
  emit_job_state_changed(false, label.c_str());
}

void SciTEHostImpl::handle_job_exit(uint64_t job_id, const JobExitInfo &info) {
  if (job_id != active_job_id_) {
    return;
  }

  std::string exit_msg = ">Exit code: ";
  if (info.exited) {
    exit_msg += StdStringFromInteger(info.exit_code);
  } else if (info.signaled) {
    exit_msg += StdStringFromInteger(128 + info.term_signal);
    exit_msg += " Signal: ";
    exit_msg += StdStringFromInteger(info.term_signal);
  } else {
    exit_msg += "-1";
  }
  if (jobQueue.TimeCommands()) {
    exit_msg += "    Time: ";
    exit_msg += StdStringFromDouble(info.duration_sec, 3);
  }
  exit_msg.push_back('\n');

  const bool success =
      !info.cancelled && !jobQueue.Cancelled() && info.exited && info.exit_code == 0;

  if ((last_job_flags_ & jobRepSelYes) ||
      ((last_job_flags_ & jobRepSelAuto) && success)) {
    const SA::Position cp_min = wEditor.SelectionStart();
    wEditor.ReplaceSel(last_job_output_.c_str());
    wEditor.SetSel(cp_min, cp_min + static_cast<SA::Position>(last_job_output_.size()));
  }
  last_job_output_.clear();

  const SA::Position prev_len = wOutput.CanCall() ? wOutput.Length() : 0;
  OutputAppendString(exit_msg);
  if (wOutput.CanCall()) {
    colourise_output_from(prev_len);
    if (scrollOutput == 1 && original_output_end_ >= 0) {
      wOutput.GotoPos(original_output_end_);
    }
  }

  if (!success) {
    jobQueue.isBuilding = false;
    jobQueue.isBuilt = false;
    finish_job_execution(info.cancelled || jobQueue.Cancelled());
    return;
  }

  if (jobQueue.isBuilding) {
    jobQueue.isBuilt = true;
    jobQueue.isBuilding = false;
  }

  ++icmd_;
  if (icmd_ < jobQueue.commandCurrent && icmd_ < JobQueue::commandMax &&
      !jobQueue.jobQueue[icmd_].command.empty()) {
    start_current_job();
    return;
  }

  if (pending_after_success_.has_value()) {
    Job next = std::move(*pending_after_success_);
    pending_after_success_.reset();
    jobQueue.ClearJobs();
    icmd_ = 0;
    jobQueue.AddCommand(next.command, next.directory, next.jobType, next.input,
                        next.flags);
    Execute();
    return;
  }

  finish_job_execution(false);
}

void SciTEHostImpl::start_current_job() {
  if (icmd_ >= jobQueue.commandCurrent || icmd_ >= JobQueue::commandMax) {
    finish_job_execution(false);
    return;
  }
  if (job_runner_ && job_runner_->is_running()) {
    set_last_error("a command is already executing");
    emit_error(SCITE_ERR_INVALID_ARG, last_error());
    return;
  }

  const Job &job = jobQueue.jobQueue[icmd_];
  last_job_output_.clear();
  job_output_pane_bytes_ = 0;
  job_output_truncated_ = false;
  last_job_flags_ = job.flags;
  current_job_label_ = job.command;

  if (job.jobType == JobSubsystem::extension) {
    if (extender) {
      extender->OnExecute(job.command.c_str());
    }
    ++icmd_;
    if (icmd_ < jobQueue.commandCurrent && icmd_ < JobQueue::commandMax) {
      start_current_job();
    } else if (pending_after_success_.has_value()) {
      Job next = std::move(*pending_after_success_);
      pending_after_success_.reset();
      jobQueue.ClearJobs();
      icmd_ = 0;
      jobQueue.AddCommand(next.command, next.directory, next.jobType, next.input,
                          next.flags);
      Execute();
    } else {
      finish_job_execution(false);
    }
    return;
  }

  if (job.jobType == JobSubsystem::grep) {
    finish_job_execution(false);
    return;
  }

  ensure_output_errorlist_lexer();
  if (scrollOutput && wOutput.CanCall()) {
    wOutput.Send(SCI_GOTOPOS, wOutput.Send(SCI_GETTEXTLENGTH));
  }
  original_output_end_ = wOutput.CanCall() ? wOutput.Send(SCI_GETCURRENTPOS) : -1;

  if (!(job.flags & jobQuiet)) {
    std::string echo = ">";
    echo += job.command;
    echo.push_back('\n');
    OutputAppendString(echo);
  }

  JobSpec spec{};
  spec.command = job.command;
  if (job.directory.IsSet()) {
    spec.working_dir = job.directory.AsUTF8();
  }
  if (job.flags & jobHasInput) {
    spec.stdin_data = job.input;
  }
  spec.merge_stderr = true;

  const uint64_t job_id = ++active_job_id_;
  const int flags = job.flags;
  const bool capture_output =
      (flags & (jobRepSelYes | jobRepSelAuto)) != 0;
  JobCallbacks callbacks{};
  callbacks.on_output = [this, job_id, flags, capture_output](std::string chunk) {
    post_task([this, job_id, flags, capture_output,
               chunk = std::move(chunk)]() mutable {
      if (job_id != active_job_id_) {
        return;
      }
      if (!(flags & jobQuiet) && !job_output_truncated_) {
        const size_t remaining =
            job_output_pane_bytes_ < kMaxJobOutputPaneBytes
                ? (kMaxJobOutputPaneBytes - job_output_pane_bytes_)
                : 0;
        const SA::Position prev_len = wOutput.CanCall() ? wOutput.Length() : 0;
        if (chunk.size() <= remaining) {
          OutputAppendString(chunk);
          job_output_pane_bytes_ += chunk.size();
        } else {
          if (remaining > 0) {
            OutputAppendString(std::string_view(chunk.data(), remaining));
            job_output_pane_bytes_ += remaining;
          }
          OutputAppendString(kJobOutputTruncatedMsg);
          job_output_truncated_ = true;
        }
        colourise_output_from(prev_len);
      }
      if (capture_output && last_job_output_.size() < kMaxLastJobOutputBytes) {
        const size_t room = kMaxLastJobOutputBytes - last_job_output_.size();
        last_job_output_.append(chunk.data(), std::min(chunk.size(), room));
      }
    });
  };
  callbacks.on_exit = [this, job_id](const JobExitInfo &info) {
    post_task([this, job_id, info]() { handle_job_exit(job_id, info); });
  };

  emit_job_state_changed(true, current_job_label_.c_str());

  std::string spawn_err;
  if (!job_runner_ || !job_runner_->start(spec, std::move(callbacks), &spawn_err)) {
    std::string msg = ">Spawn failed: ";
    msg += spawn_err;
    msg.push_back('\n');
    OutputAppendString(msg);
    set_last_error(spawn_err);
    jobQueue.isBuilding = false;
    jobQueue.isBuilt = false;
    finish_job_execution(true);
  }
}

void SciTEHostImpl::Execute() {
  if (buffers.SavingInBackground()) {
    return;
  }
  SciTEBase::Execute();
  if (!jobQueue.HasCommandToRun()) {
    if (jobQueue.IsExecuting() && !(job_runner_ && job_runner_->is_running())) {
      finish_job_execution(false);
    }
    return;
  }
  icmd_ = 0;
  start_current_job();
}

void SciTEHostImpl::StopExecute() {
  if (find_worker_) {
    cancel_find_in_files(true);
    return;
  }
  const bool was_running =
      jobQueue.IsExecuting() || (job_runner_ && job_runner_->is_running());
  const std::string label = current_job_label_;
  ++active_job_id_;
  pending_after_success_.reset();
  jobQueue.SetCancelFlag(true);
  if (job_runner_) {
    job_runner_->stop();
  }
  jobQueue.ClearJobs();
  jobQueue.isBuilding = false;
  jobQueue.SetExecuting(false);
  current_job_label_.clear();
  last_job_output_.clear();
  icmd_ = 0;
  CheckMenus();
  if (was_running) {
    const SA::Position prev_len = wOutput.CanCall() ? wOutput.Length() : 0;
    OutputAppendString(">Stopped\n");
    colourise_output_from(prev_len);
    emit_job_state_changed(false, label.c_str());
  }
}

void SciTEHostImpl::run_find_in_files_internal(FindInFilesWorker *worker) {
  if (!worker) {
    return;
  }
  SA::Position original_end = 0;
  InternalGrep(worker->flags, worker->directory, worker->file_types,
               worker->excluded_types, worker->search_text, original_end);
}

bool SciTEHostImpl::GrepIntoDirectory(const FilePath &directory) {
  if (!grep_recurse_subdirs_.load(std::memory_order_acquire)) {
    return false;
  }
  return SciTEBase::GrepIntoDirectory(directory);
}

void SciTEHostImpl::OutputAppendStringSynchronised(std::string_view s) {
  if (g_active_grep_worker != nullptr && g_active_grep_worker->owner == this) {
    g_active_grep_worker->enqueue_output(s);
    return;
  }
  if (backend_ && backend_->is_main_thread()) {
    SciTEBase::OutputAppendStringSynchronised(s);
    return;
  }
  std::string copy(s);
  post_task([this, copy = std::move(copy)]() {
    if (wOutput.CanCall()) {
      SciTEBase::OutputAppendStringSynchronised(copy);
    }
  });
}

void SciTEHostImpl::ShowOutputOnMainThread() {
  if (g_active_grep_worker != nullptr && g_active_grep_worker->owner == this) {
    if (!g_active_grep_worker->cancel_requested.load(std::memory_order_acquire)) {
      g_active_grep_worker->post_cmd(kWorkFindInFilesShowOutput);
    }
    return;
  }
  if (backend_ && backend_->is_main_thread()) {
    SetOutputVisibility(true);
    return;
  }
  post_task([this]() { SetOutputVisibility(true); });
}

void SciTEHostImpl::append_grep_output_chunk(std::string_view chunk) {
  if (!wOutput.CanCall() || chunk.empty() || grep_output_truncated_) {
    return;
  }
  const size_t remaining =
      grep_output_pane_bytes_ < kMaxJobOutputPaneBytes
          ? (kMaxJobOutputPaneBytes - grep_output_pane_bytes_)
          : 0;
  const SA::Position prev_len = wOutput.Length();
  if (chunk.size() <= remaining) {
    OutputAppendString(chunk);
    grep_output_pane_bytes_ += chunk.size();
  } else {
    if (remaining > 0) {
      OutputAppendString(chunk.substr(0, remaining));
      grep_output_pane_bytes_ += remaining;
    }
    OutputAppendString(kJobOutputTruncatedMsg);
    grep_output_truncated_ = true;
  }
  colourise_output_from(prev_len);
}

void SciTEHostImpl::cancel_find_in_files(bool emit_event) {
  if (!find_worker_) {
    return;
  }
  std::unique_ptr<FindInFilesWorker> worker = std::move(find_worker_);
  const std::string label = current_grep_label_;
  current_grep_label_.clear();
  current_grep_seq_ = 0;

  jobQueue.SetCancelFlag(true);
  worker->Cancel();

  const std::vector<std::string> trailing = worker->take_chunks();
  const size_t matches = worker->match_count.load(std::memory_order_acquire);
  const double duration_sec =
      worker->duration_sec.load(std::memory_order_acquire);

  if (emit_event && wOutput.CanCall()) {
    ensure_output_errorlist_lexer();
    for (const std::string &chunk : trailing) {
      append_grep_output_chunk(chunk);
    }
    const SA::Position prev_len = wOutput.Length();
    OutputAppendString(format_find_summary(true, matches, duration_sec));
    colourise_output_from(prev_len);
    wOutput.GotoPos(0);
  }

  grep_output_pane_bytes_ = 0;
  grep_output_truncated_ = false;
  if (emit_event) {
    jobQueue.SetExecuting(false);
    CheckMenus();
    emit_job_state_changed(false, label.c_str());
  }
}

void SciTEHostImpl::handle_find_in_files_worker_cmd(int kind, uint32_t seq,
                                                    Worker *pWorker) {
  if (!find_worker_ || seq != current_grep_seq_ ||
      pWorker != find_worker_.get()) {
    return;
  }
  if (kind == kWorkFindInFilesShowOutput) {
    SetOutputVisibility(true);
    return;
  }
  if (kind == kWorkFindInFilesOutput) {
    const std::vector<std::string> chunks = find_worker_->take_chunks();
    ensure_output_errorlist_lexer();
    for (const std::string &chunk : chunks) {
      append_grep_output_chunk(chunk);
    }
    return;
  }
  if (kind == kWorkFindInFilesDone) {
    std::unique_ptr<FindInFilesWorker> worker = std::move(find_worker_);
    const std::string label = current_grep_label_;
    current_grep_label_.clear();
    current_grep_seq_ = 0;

    worker->join_if_needed();
    const std::vector<std::string> chunks = worker->take_chunks();
    const bool cancelled =
        worker->cancel_requested.load(std::memory_order_acquire) ||
        jobQueue.Cancelled();
    const size_t matches = worker->match_count.load(std::memory_order_acquire);
    const double duration_sec =
        worker->duration_sec.load(std::memory_order_acquire);

    if (wOutput.CanCall()) {
      ensure_output_errorlist_lexer();
      for (const std::string &chunk : chunks) {
        append_grep_output_chunk(chunk);
      }
      const SA::Position prev_len = wOutput.Length();
      OutputAppendString(format_find_summary(cancelled, matches, duration_sec));
      colourise_output_from(prev_len);
      wOutput.GotoPos(0);
    }

    grep_output_pane_bytes_ = 0;
    grep_output_truncated_ = false;
    jobQueue.SetExecuting(false);
    CheckMenus();
    emit_job_state_changed(false, label.c_str());
  }
}

void SciTEHostImpl::WorkerCommand(int cmd, Worker *pWorker) {
  const int kind = cmd & kWorkFindInFilesMask;
  if (kind == kWorkFindInFilesOutput || kind == kWorkFindInFilesShowOutput ||
      kind == kWorkFindInFilesDone) {
    const uint32_t seq = static_cast<uint32_t>(cmd) & kWorkFindInFilesSeqMask;
    handle_find_in_files_worker_cmd(kind, seq, pWorker);
    return;
  }
  SciTEBase::WorkerCommand(cmd, pWorker);
}

SciteStatus SciTEHostImpl::find_in_files(const SciteFindInFilesParams *params) {
  if (!params || !params->find_text || params->find_text[0] == '\0' ||
      !params->directory || params->directory[0] == '\0') {
    set_last_error("params, non-empty find_text, and directory are required");
    return SCITE_ERR_INVALID_ARG;
  }
  std::error_code ec;
  const std::filesystem::path dir_path(params->directory);
  if (!std::filesystem::is_directory(dir_path, ec) || ec) {
    set_last_error(std::string("directory does not exist: ") +
                   params->directory);
    return SCITE_ERR_IO;
  }
  if (find_worker_ || jobQueue.IsExecuting() ||
      (job_runner_ && job_runner_->is_running())) {
    set_last_error("a command or search is already executing");
    return SCITE_ERR_INTERNAL;
  }

  // Snapshot all upstream properties on the main thread before spawning worker.
  const std::string normalized_filter =
      params->file_filter ? normalize_file_patterns(params->file_filter) : "";
  const std::string normalized_exclude =
      normalize_file_patterns(props.GetNewExpandString("find.exclude"));
  const bool include_dot =
      params->recurse_subdirs && (props.GetInt("find.in.dot") != 0);
  const bool include_binary = props.GetInt("find.in.binary") != 0;

  GrepFlags gf = GrepFlags::none;
  if (params->match_case) {
    gf = gf | GrepFlags::matchCase;
  }
  if (params->whole_word) {
    gf = gf | GrepFlags::wholeWord;
  }
  if (include_dot) {
    gf = gf | GrepFlags::dot;
  }
  if (include_binary) {
    gf = gf | GrepFlags::binary;
  }

  // Advance nonzero 28-bit generation token for ABA-free WorkerCommand routing.
  next_grep_seq_ = (next_grep_seq_ + 1u) & kWorkFindInFilesSeqMask;
  if (next_grep_seq_ == 0u) {
    next_grep_seq_ = 1u;
  }

  auto worker = std::make_unique<FindInFilesWorker>();
  worker->owner = this;
  worker->seq = next_grep_seq_;
  worker->flags = gf;
  worker->directory = FilePath(GUI::StringFromUTF8(params->directory));
  worker->file_types = GUI::StringFromUTF8(normalized_filter);
  worker->excluded_types = GUI::StringFromUTF8(normalized_exclude);
  worker->search_text = params->find_text;
  worker->label = std::string("Find in Files: ") + params->find_text;

  if (wOutput.CanCall()) {
    ensure_output_errorlist_lexer();
    wOutput.ClearAll();
    wOutput.MarkerDeleteAll(-1);
  }
  if (wEditor.CanCall()) {
    wEditor.MarkerDeleteAll(0);
  }
  SetOutputVisibility(true);

  grep_output_pane_bytes_ = 0;
  grep_output_truncated_ = false;
  grep_recurse_subdirs_.store(params->recurse_subdirs,
                              std::memory_order_release);
  jobQueue.SetCancelFlag(false);
  jobQueue.SetExecuting(true);
  current_grep_seq_ = worker->seq;
  current_grep_label_ = worker->label;

  CheckMenus();
  emit_job_state_changed(true, current_grep_label_.c_str());

  FindInFilesWorker *raw_worker = worker.get();
  try {
    worker->thread = std::thread([raw_worker]() { raw_worker->Execute(); });
  } catch (const std::exception &ex) {
    const std::string label = current_grep_label_;
    current_grep_label_.clear();
    current_grep_seq_ = 0;
    jobQueue.SetExecuting(false);
    CheckMenus();
    emit_job_state_changed(false, label.c_str());
    set_last_error(std::string("failed to start Find-in-Files worker: ") +
                   ex.what());
    return SCITE_ERR_INTERNAL;
  }

  find_worker_ = std::move(worker);
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::run_tool_index(int32_t tool_index) {
  if (tool_index < 0 || tool_index >= toolMax) {
    set_last_error("tool index out of range");
    return SCITE_ERR_INVALID_ARG;
  }
  const std::string item_suffix = StdStringFromInteger(tool_index) + ".";
  const std::string cmd(
      props.GetWild(std::string("command.") + item_suffix, FileNameExt().AsUTF8()));
  if (cmd.empty()) {
    set_last_error("tool command is not configured for index " +
                   std::to_string(tool_index));
    return SCITE_ERR_INVALID_ARG;
  }
  if (find_worker_ || (job_runner_ && job_runner_->is_running())) {
    set_last_error("a command or search is already executing");
    return SCITE_ERR_INVALID_ARG;
  }
  const JobMode job_mode(props, tool_index, FileNameExt().AsUTF8());
  if (job_mode.jobType != JobSubsystem::immediate && jobQueue.IsExecuting()) {
    set_last_error("a command is already executing");
    return SCITE_ERR_INTERNAL;
  }
  ToolsMenu(tool_index);
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::stop_execute() {
  StopExecute();
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::compile_and_run() {
  if (find_worker_ || jobQueue.IsExecuting() ||
      (job_runner_ && job_runner_->is_running())) {
    set_last_error("a command or search is already executing");
    return SCITE_ERR_INTERNAL;
  }
  const std::string ext = FileNameExt().AsUTF8();
  const std::string compile_cmd(props.GetWild("command.compile.", ext));
  const std::string go_cmd(props.GetWild("command.go.", ext));
  if (compile_cmd.empty()) {
    if (filePath.IsUntitled()) {
      set_last_error("Save this file first (Cmd+S) before compiling or running.");
    } else {
      set_last_error("No compile command configured for this file type (check Options → Open User Properties).");
    }
    return SCITE_ERR_INVALID_ARG;
  }
  if (go_cmd.empty()) {
    if (filePath.IsUntitled()) {
      set_last_error("Save this file first (Cmd+S) before running.");
    } else {
      set_last_error("No run command configured for this file type (check Options → Open User Properties).");
    }
    return SCITE_ERR_INVALID_ARG;
  }
  {
    ScopedBoolFlag sync_save(saving_synchronously_);
    if (SaveIfUnsureForBuilt() == SaveResult::cancelled) {
      return SCITE_OK;
    }
  }
  SelectionIntoProperties();
  const JobSubsystem compile_sub = SubsystemType("command.compile.subsystem.");
  const JobSubsystem go_sub = SubsystemType("command.go.subsystem.");
  pending_after_success_ = Job(go_cmd, filePath.Directory(), go_sub, "", 0);
  AddCommand(compile_cmd, "", compile_sub);
  if (!jobQueue.HasCommandToRun()) {
    pending_after_success_.reset();
    set_last_error("failed to enqueue compile command");
    return SCITE_ERR_INTERNAL;
  }
  jobQueue.isBuilding = true;
  Execute();
  return SCITE_OK;
}

void SciTEHostImpl::SetFileProperties(PropSetFile &) {}

void SciTEHostImpl::AboutDialog() {}

void SciTEHostImpl::QuitProgram() {}

void SciTEHostImpl::SetStatusBarText(const char *s) {
  SciteEvent ev = make_event(SCITE_EV_STATUS_TEXT);
  ev.data.status_text = s ? s : "";
  emit_event(ev);
}

void SciTEHostImpl::ShowToolBar() { emit_chrome_visibility(); }
void SciTEHostImpl::ShowTabBar() { emit_chrome_visibility(); }
void SciTEHostImpl::ShowStatusBar() { emit_chrome_visibility(); }
void SciTEHostImpl::ActivateWindow(const char *) {}
void SciTEHostImpl::SizeContentWindows() {
  const bool output_visible = heightOutput > 0;
  if (output_visible != last_output_visible_) {
    last_output_visible_ = output_visible;
    emit_chrome_visibility();
  }
}
void SciTEHostImpl::SizeSubWindows() {
  const bool output_visible = heightOutput > 0;
  if (output_visible != last_output_visible_) {
    last_output_visible_ = output_visible;
    emit_chrome_visibility();
  }
}

void SciTEHostImpl::SetMenuItem(int, int, int, const GUI::gui_char *,
                                const GUI::gui_char *) {}

void SciTEHostImpl::emit_menu_state(int itemID,
                                    const MenuItemState &state) noexcept {
  SciteEvent ev = make_event(SCITE_EV_MENU_STATE_CHANGED);
  ev.data.menu_state.menu_id = itemID;
  ev.data.menu_state.checked = state.checked;
  ev.data.menu_state.enabled = state.enabled;
  ev.data.menu_state.removed = state.removed;
  emit_event(ev);
}

void SciTEHostImpl::DestroyMenuItem(int, int itemID) noexcept {
  try {
    auto it = menu_states_.find(itemID);
    if (it == menu_states_.end() || it->second.removed) {
      return;
    }
    it->second = MenuItemState{false, false, true};
    emit_menu_state(itemID, it->second);
  } catch (...) {
  }
}

void SciTEHostImpl::CheckAMenuItem(int wIDCheckItem, bool val) {
  auto it = menu_states_.find(wIDCheckItem);
  if (it == menu_states_.end()) {
    const MenuItemState state{val, true, false};
    menu_states_.emplace(wIDCheckItem, state);
    emit_menu_state(wIDCheckItem, state);
    return;
  }
  const MenuItemState next{val, it->second.enabled, false};
  if (next != it->second) {
    it->second = next;
    emit_menu_state(wIDCheckItem, next);
  }
}

void SciTEHostImpl::EnableAMenuItem(int wIDCheckItem, bool val) {
  auto it = menu_states_.find(wIDCheckItem);
  if (it == menu_states_.end()) {
    const MenuItemState state{false, val, false};
    menu_states_.emplace(wIDCheckItem, state);
    emit_menu_state(wIDCheckItem, state);
    return;
  }
  const MenuItemState next{it->second.checked, val, false};
  if (next != it->second) {
    it->second = next;
    emit_menu_state(wIDCheckItem, next);
  }
}

void SciTEHostImpl::AddToPopUp(const char *, int, bool) {}

void SciTEHostImpl::PostOnMainThread(int cmd, Worker *pWorker) {
  if (backend_) {
    backend_->post_on_main_thread(cmd, pWorker, this);
  }
}

} // namespace scite_host

// ---------------------------------------------------------------------------
// C ABI entry points (no exceptions ever cross this boundary)
// ---------------------------------------------------------------------------
extern "C" {

SciteStatus scite_host_create(const SciteHostConfig *config,
                              SciteHost **out_host) {
  if (!config || !out_host) {
    return SCITE_ERR_INVALID_ARG;
  }
  *out_host = nullptr;
  if (config->abi_version != SCITE_HOST_ABI_VERSION ||
      config->struct_size != sizeof(SciteHostConfig)) {
    return SCITE_ERR_ABI_MISMATCH;
  }
  try {
    auto backend = scite_host::create_platform_backend();
    if (!backend) {
      return SCITE_ERR_INTERNAL;
    }
    if (!backend->is_main_thread()) {
      return SCITE_ERR_WRONG_THREAD;
    }
    scite_host::LuaOwnerGuard lua_guard(
        scite_host::try_acquire_lua_extension());
    Extension *ext = lua_guard.owns ? &LuaExtension::Instance() : nullptr;
    auto host = std::make_unique<SciteHost>();
    host->impl = std::make_unique<scite_host::SciTEHostImpl>(
        *config, std::move(backend), ext);
    if (lua_guard.owns) {
      host->impl->take_lua_ownership();
      lua_guard.release();
    }
    if (!host->impl->initialise()) {
      return SCITE_ERR_INTERNAL;
    }
    *out_host = host.release();
    return SCITE_OK;
  } catch (...) {
    return SCITE_ERR_INTERNAL;
  }
}

SciteStatus scite_host_attach(SciteHost *host,
                              const ScitePlatformWindow *window) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    if (!window) {
      impl.set_last_error("window must not be null");
      return SCITE_ERR_INVALID_ARG;
    }
    const SciteStatus st = impl.backend().attach(window);
    if (st == SCITE_OK) {
      impl.replay_initial_state();
    }
    return st;
  });
}

SciteStatus scite_host_detach(SciteHost *host) {
  return scite_host::guarded_call(host, [](scite_host::SciTEHostImpl &impl) {
    return impl.backend().detach();
  });
}

void scite_host_destroy(SciteHost *host) {
  if (!host) {
    return;
  }
  if (host->impl && !host->impl->backend().is_main_thread()) {
    return;
  }
  try {
    delete host;
  } catch (...) {
  }
}

SciteStatus scite_host_set_pane_rect(SciteHost *host, ScitePane pane,
                                     const SciteRect *rect, bool visible) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.backend().set_pane_rect(pane, rect, visible);
  });
}

SciteStatus scite_host_focus_pane(SciteHost *host, ScitePane pane) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.backend().focus_pane(pane);
  });
}

SciteStatus scite_host_new_buffer(SciteHost *host) {
  return scite_host::guarded_call(host, [](scite_host::SciTEHostImpl &impl) {
    return impl.new_buffer();
  });
}

SciteStatus scite_host_open_path(SciteHost *host, const char *path_utf8) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.open_path(path_utf8);
  });
}

SciteStatus scite_host_open_dialog(SciteHost *host) {
  return scite_host::guarded_call(host, [](scite_host::SciTEHostImpl &impl) {
    return impl.backend().open_dialog(&impl);
  });
}

SciteStatus scite_host_save(SciteHost *host) {
  return scite_host::guarded_call(host, [](scite_host::SciTEHostImpl &impl) {
    return impl.save();
  });
}

SciteStatus scite_host_save_as_path(SciteHost *host, const char *path_utf8) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.save_as_path(path_utf8);
  });
}

SciteStatus scite_host_save_dialog(SciteHost *host) {
  return scite_host::guarded_call(host, [](scite_host::SciTEHostImpl &impl) {
    return impl.backend().save_dialog(&impl);
  });
}

SciteStatus scite_host_save_copy(SciteHost *host, const char *path_utf8) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.save_copy(path_utf8);
  });
}

SciteStatus scite_host_export_as(SciteHost *host, SciteExportFormat format,
                                 const char *path_utf8) {
  int32_t raw_format = 0;
  static_assert(sizeof(raw_format) == sizeof(format));
  std::memcpy(&raw_format, &format, sizeof(raw_format));
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.export_as(raw_format, path_utf8);
  });
}

SciteStatus scite_host_close_buffer(SciteHost *host, int32_t index) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.close_buffer(index);
  });
}

SciteStatus scite_host_activate_buffer(SciteHost *host, int32_t index) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.activate_buffer(index);
  });
}

SciteStatus scite_host_execute_command_id(SciteHost *host, int32_t idm_cmd_id) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.execute_command_id(idm_cmd_id);
  });
}

SciteStatus scite_host_run_tool_index(SciteHost *host, int32_t tool_index) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.run_tool_index(tool_index);
  });
}

SciteStatus scite_host_stop_execute(SciteHost *host) {
  return scite_host::guarded_call(host, [](scite_host::SciTEHostImpl &impl) {
    return impl.stop_execute();
  });
}

SciteStatus scite_host_compile_and_run(SciteHost *host) {
  return scite_host::guarded_call(host, [](scite_host::SciTEHostImpl &impl) {
    return impl.compile_and_run();
  });
}

SciteStatus scite_host_set_language(SciteHost *host,
                                    const char *language_name) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.set_language(language_name);
  });
}

SciteStatus scite_host_send_message(SciteHost *host, ScitePane pane,
                                    uint32_t msg, uintptr_t wparam,
                                    intptr_t lparam, intptr_t *out_result) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.send_message(pane, msg, wparam, lparam, out_result);
  });
}

SciteStatus scite_host_find_text(SciteHost *host, const SciteFindParams *params,
                                 bool *out_found) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.find_text(params, out_found);
  });
}

SciteStatus scite_host_replace_text(SciteHost *host,
                                    const SciteFindParams *params,
                                    int32_t *out_count) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.replace_text(params, out_count);
  });
}

SciteStatus scite_host_find_in_files(SciteHost *host,
                                     const SciteFindInFilesParams *params) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.find_in_files(params);
  });
}

SciteStatus scite_host_goto_line(SciteHost *host, int64_t line_1based) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.goto_line(line_1based);
  });
}

SciteStatus scite_host_set_tab_size(SciteHost *host, int32_t tab_width,
                                    bool use_tabs) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.set_tab_size(tab_width, use_tabs);
  });
}

SciteStatus scite_host_set_indentation(SciteHost *host, int32_t tab_width,
                                       int32_t indent_size, bool use_tabs) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.set_indentation(tab_width, indent_size, use_tabs);
  });
}

SciteStatus scite_host_set_output_size(SciteHost *host, bool vertical_split,
                                       int32_t size_px) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.set_output_size(vertical_split, size_px);
  });
}

SciteStatus scite_host_get_ui_prefs(SciteHost *host, SciteUiPrefs *out_prefs) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.get_ui_prefs(out_prefs);
  });
}

SciteStatus scite_host_adjust_zoom(SciteHost *host, int32_t delta) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.adjust_zoom(delta);
  });
}

SciteStatus scite_host_set_parameters(SciteHost *host,
                                      const SciteKeyValue *pairs,
                                      size_t count) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.set_parameters(pairs, count);
  });
}

SciteStatus scite_host_reload_properties(SciteHost *host) {
  return scite_host::guarded_call(host, [](scite_host::SciTEHostImpl &impl) {
    return impl.reload_properties();
  });
}

SciteStatus scite_host_get_property(SciteHost *host, const char *key_utf8,
                                    char *out_buf, size_t cap,
                                    size_t *out_needed) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.get_property(key_utf8, out_buf, cap, out_needed);
  });
}

SciteStatus scite_host_localize_string(SciteHost *host, const char *key_utf8,
                                       char *out_buf, size_t cap,
                                       size_t *out_needed) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.localize_string(key_utf8, out_buf, cap, out_needed);
  });
}

SciteStatus scite_host_save_session(SciteHost *host, const char *path_utf8) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.save_session(path_utf8);
  });
}

SciteStatus scite_host_load_session(SciteHost *host, const char *path_utf8) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.load_session(path_utf8);
  });
}

SciteStatus scite_host_request_quit(SciteHost *host, bool *out_allow_quit) {
  return scite_host::guarded_call(host, [&](scite_host::SciTEHostImpl &impl) {
    return impl.request_quit(out_allow_quit);
  });
}

const char *scite_host_last_error(const SciteHost *host) {
  if (!host || !host->impl) {
    return "";
  }
  if (!host->impl->backend().is_main_thread()) {
    return "wrong thread";
  }
  try {
    return host->impl->last_error();
  } catch (...) {
    return "";
  }
}

} // extern "C"
