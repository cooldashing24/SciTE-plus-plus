#include "scite_host.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <exception>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "ILexer.h"
#include "Lexilla.h"
#include "LexillaAccess.h"

#include "home_paths.h"

// Required upstream SciTE global (SciTEBase.h).
const GUI::gui_char appName[] = GUI_TEXT("SciTE++");

namespace scite_host {

namespace {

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

SciTEHostImpl::SciTEHostImpl(const SciteHostConfig &config,
                             std::unique_ptr<PlatformBackend> backend,
                             Extension *ext)
    : SciTEBase(ext),
      backend_(std::move(backend)),
      on_event_(config.on_event),
      user_data_(config.user_data),
      config_default_home_(config.default_home_utf8 ? config.default_home_utf8
                                                    : ""),
      config_user_home_(config.user_home_utf8 ? config.user_home_utf8 : "") {
  refresh_homes();
}

SciTEHostImpl::~SciTEHostImpl() {
  for (auto &buf : buffers.buffers) {
    buf.CancelLoad();
  }
  try {
    Finalise();
  } catch (...) {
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
  SciteEvent ev = make_event(SCITE_EV_CHROME_VISIBILITY);
  ev.data.chrome_visibility.show_toolbar = tbVisible;
  ev.data.chrome_visibility.show_tabbar = tabVisible;
  ev.data.chrome_visibility.show_statusbar = sbVisible;
  ev.data.chrome_visibility.show_output = heightOutput > 0;
  ev.data.chrome_visibility.output_split_vertical = splitVertical;
  emit_event(ev);
}

void SciTEHostImpl::emit_tab_list_changed() {
  std::vector<std::string> titles;
  std::vector<std::string> paths;
  std::vector<SciteTabInfo> items;

  const BufferIndex count = buffers.lengthVisible > 0 ? buffers.lengthVisible : 0;
  titles.reserve(static_cast<size_t>(count));
  paths.reserve(static_cast<size_t>(count));
  items.reserve(static_cast<size_t>(count));

  for (BufferIndex i = 0; i < count; ++i) {
    const Buffer &buf = buffers.buffers[static_cast<size_t>(i)];
    if (buf.file.IsUntitled()) {
      titles.push_back("Untitled");
      paths.emplace_back();
    } else {
      titles.push_back(buf.file.Name().AsUTF8());
      paths.push_back(buf.file.AsUTF8());
    }
    SciteTabInfo info{};
    info.index = i;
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
  ReadEnvironment();
  ReadGlobalPropFile();
  CreateBuffers();
  ReadAbbrevPropFile();
  ReadPropertiesInitial();
  InitialiseBuffers();
  ReadProperties();
  UIAvailable();

  // Note: SciTEBase::SciTEBase(ext) already ran; ensure buffers[0] is marked opened.
  if (Buffer *buf = CurrentBuffer()) {
    buf->CompleteLoading();
  }
  initialised_ = true;
  emit_tab_list_changed();
  emit_active_buffer_changed();
  return true;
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
}

// ---------------------------------------------------------------------------
// Public C ABI operations
// ---------------------------------------------------------------------------

SciteStatus SciTEHostImpl::new_buffer() {
  New();
  emit_tab_list_changed();
  emit_active_buffer_changed();
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::open_path(const char *path_utf8) {
  if (!path_utf8 || path_utf8[0] == '\0') {
    set_last_error("path_utf8 must not be empty");
    return SCITE_ERR_INVALID_ARG;
  }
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
  emit_tab_list_changed();
  emit_active_buffer_changed();
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::close_buffer(int32_t index) {
  if (index < 0 || index >= buffers.lengthVisible) {
    set_last_error("buffer index out of range");
    return SCITE_ERR_INVALID_ARG;
  }
  CloseTab(index);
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
  emit_tab_list_changed();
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
  ReadAbbrevPropFile();
  ReadPropertiesInitial();
  ReadLocalPropFile();
  ReadDirectoryPropFile();
  ReadProperties();
  wEditor.ColouriseAll();
  emit_active_buffer_changed();
  return SCITE_OK;
}

SciteStatus SciTEHostImpl::get_property(const char *key_utf8, char *out_buf,
                                        size_t cap, size_t *out_needed) {
  if (!key_utf8 || !out_needed) {
    set_last_error("key_utf8 and out_needed must not be null");
    return SCITE_ERR_INVALID_ARG;
  }
  const std::string val = props.GetExpandedString(key_utf8);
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
    set_last_error("output buffer too small for property value");
    return SCITE_ERR_INVALID_ARG;
  }
  std::memcpy(out_buf, val.data(), val.size());
  out_buf[val.size()] = '\0';
  return SCITE_OK;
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
  if (!language_name || language_name[0] == '\0') {
    set_last_error("language_name must not be empty");
    return SCITE_ERR_INVALID_ARG;
  }
  if (!apply_language_override(language_name)) {
    set_last_error(std::string("unknown language: ") + language_name);
    return SCITE_ERR_INVALID_ARG;
  }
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
  emit_tab_list_changed();
  emit_active_buffer_changed();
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
  return backend_ && backend_->save_dialog(this) == SCITE_OK;
}
void SciTEHostImpl::SaveACopy() {}
void SciTEHostImpl::SaveAsHTML() {}
void SciTEHostImpl::SaveAsRTF() {}
void SciTEHostImpl::SaveAsPDF() {}
void SciTEHostImpl::SaveAsTEX() {}
void SciTEHostImpl::SaveAsXML() {}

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
    GUI::Window &, const GUI::gui_string &, MessageBoxStyle) {
  return MessageBoxChoice::ok;
}

void SciTEHostImpl::FindMessageBox(const std::string &, const std::string *) {}
void SciTEHostImpl::FindIncrement() {}
void SciTEHostImpl::Filter() {}
void SciTEHostImpl::FindInFiles() {}
void SciTEHostImpl::Replace() {}
void SciTEHostImpl::DestroyFindReplace() noexcept {}
void SciTEHostImpl::GoLineDialog() {}
void SciTEHostImpl::AbbrevDialog() {}
void SciTEHostImpl::TabSizeDialog() {}
bool SciTEHostImpl::ParametersOpen() { return false; }
void SciTEHostImpl::ParamGrab() {}
bool SciTEHostImpl::ParametersDialog(bool) { return false; }
void SciTEHostImpl::FindReplace(bool) {}
void SciTEHostImpl::StopExecute() {}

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
void SciTEHostImpl::SizeContentWindows() {}
void SciTEHostImpl::SizeSubWindows() {}

void SciTEHostImpl::SetMenuItem(int, int, int, const GUI::gui_char *,
                                const GUI::gui_char *) {}

void SciTEHostImpl::DestroyMenuItem(int, int itemID) noexcept {
  SciteEvent ev = make_event(SCITE_EV_MENU_STATE_CHANGED);
  ev.data.menu_state.menu_id = itemID;
  ev.data.menu_state.checked = false;
  ev.data.menu_state.enabled = false;
  ev.data.menu_state.removed = true;
  emit_event(ev);
}

void SciTEHostImpl::CheckAMenuItem(int wIDCheckItem, bool val) {
  SciteEvent ev = make_event(SCITE_EV_MENU_STATE_CHANGED);
  ev.data.menu_state.menu_id = wIDCheckItem;
  ev.data.menu_state.checked = val;
  ev.data.menu_state.enabled = true;
  ev.data.menu_state.removed = false;
  emit_event(ev);
}

void SciTEHostImpl::EnableAMenuItem(int wIDCheckItem, bool val) {
  SciteEvent ev = make_event(SCITE_EV_MENU_STATE_CHANGED);
  ev.data.menu_state.menu_id = wIDCheckItem;
  ev.data.menu_state.checked = false;
  ev.data.menu_state.enabled = val;
  ev.data.menu_state.removed = false;
  emit_event(ev);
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
    auto host = std::make_unique<SciteHost>();
    host->impl = std::make_unique<scite_host::SciTEHostImpl>(
        *config, std::move(backend), nullptr);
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
    return impl.backend().attach(window);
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

SciteStatus scite_host_save_copy(SciteHost *host, const char *) {
  return scite_host::guarded_call(host, [](scite_host::SciTEHostImpl &) {
    return SCITE_ERR_UNSUPPORTED;
  });
}

SciteStatus scite_host_export_as(SciteHost *host, SciteExportFormat,
                                 const char *) {
  return scite_host::guarded_call(host, [](scite_host::SciTEHostImpl &) {
    return SCITE_ERR_UNSUPPORTED;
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

SciteStatus scite_host_execute_command_id(SciteHost *host, int32_t) {
  return scite_host::guarded_call(host, [](scite_host::SciTEHostImpl &) {
    return SCITE_ERR_UNSUPPORTED;
  });
}

SciteStatus scite_host_run_tool_index(SciteHost *host, int32_t) {
  return scite_host::guarded_call(host, [](scite_host::SciTEHostImpl &) {
    return SCITE_ERR_UNSUPPORTED;
  });
}

SciteStatus scite_host_stop_execute(SciteHost *host) {
  return scite_host::guarded_call(host, [](scite_host::SciTEHostImpl &) {
    return SCITE_ERR_UNSUPPORTED;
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
                                     const SciteFindInFilesParams *) {
  return scite_host::guarded_call(host, [](scite_host::SciTEHostImpl &) {
    return SCITE_ERR_UNSUPPORTED;
  });
}

SciteStatus scite_host_goto_line(SciteHost *host, int64_t) {
  return scite_host::guarded_call(host, [](scite_host::SciTEHostImpl &) {
    return SCITE_ERR_UNSUPPORTED;
  });
}

SciteStatus scite_host_set_tab_size(SciteHost *host, int32_t, bool) {
  return scite_host::guarded_call(host, [](scite_host::SciTEHostImpl &) {
    return SCITE_ERR_UNSUPPORTED;
  });
}

SciteStatus scite_host_set_parameters(SciteHost *host, const SciteKeyValue *,
                                      size_t) {
  return scite_host::guarded_call(host, [](scite_host::SciTEHostImpl &) {
    return SCITE_ERR_UNSUPPORTED;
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

SciteStatus scite_host_localize_string(SciteHost *host, const char *, char *,
                                       size_t, size_t *) {
  return scite_host::guarded_call(host, [](scite_host::SciTEHostImpl &) {
    return SCITE_ERR_UNSUPPORTED;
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

SciteStatus scite_host_request_quit(SciteHost *host, bool *) {
  return scite_host::guarded_call(host, [](scite_host::SciTEHostImpl &) {
    return SCITE_ERR_UNSUPPORTED;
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
