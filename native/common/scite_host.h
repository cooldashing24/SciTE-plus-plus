#ifndef SCITE_COMMON_SCITE_HOST_H
#define SCITE_COMMON_SCITE_HOST_H

#include <atomic>
#include <chrono>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "editor_api.h"
#include "platform_backend.h"
#include "posix_job_runner.h"

#include "ScintillaTypes.h"
#include "ScintillaMessages.h"
#include "ScintillaCall.h"
#include "Scintilla.h"
#include "ILexer.h"

#include "GUI.h"
#include "ScintillaWindow.h"
#include "StringList.h"
#include "StringHelpers.h"
#include "FilePath.h"
#include "StyleDefinition.h"
#include "PropSetFile.h"
#include "StyleWriter.h"
#include "Extender.h"
#include "SciTE.h"
#include "JobQueue.h"
#include "Cookie.h"
#include "Worker.h"
#include "MatchMarker.h"
#include "EditorConfig.h"
#include "Searcher.h"
#include "SciTEBase.h"

namespace scite_host {

struct FindInFilesWorker;

/**
 * Concrete SciTE++ application host subclassing upstream SciTE 5.7.0 SciTEBase.
 * Strictly free of Objective-C, AppKit, Win32, and GTK headers.
 */
class SciTEHostImpl final : public SciTEBase {
  friend struct FindInFilesWorker;

public:
  SciTEHostImpl(const SciteHostConfig &config,
                std::unique_ptr<PlatformBackend> backend,
                Extension *ext = nullptr);
  ~SciTEHostImpl() override;

  SciTEHostImpl(const SciTEHostImpl &) = delete;
  SciTEHostImpl &operator=(const SciTEHostImpl &) = delete;

  bool initialise();
  void take_lua_ownership() noexcept { owns_lua_extension_ = true; }
  void set_last_error(const std::string &msg) noexcept;
  const char *last_error() const noexcept { return last_error_.c_str(); }
  PlatformBackend &backend() noexcept { return *backend_; }
  const PlatformBackend &backend() const noexcept { return *backend_; }

  // Public wrappers for C ABI operations (invoked on main thread only)
  SciteStatus new_buffer();
  SciteStatus open_path(const char *path_utf8);
  SciteStatus save();
  SciteStatus save_as_path(const char *path_utf8);
  SciteStatus save_copy(const char *path_utf8);
  SciteStatus export_as(int32_t raw_format, const char *path_utf8);
  SciteStatus close_buffer(int32_t index);
  SciteStatus activate_buffer(int32_t index);
  SciteStatus execute_command_id(int32_t idm_cmd_id);
  SciteStatus reload_properties();
  SciteStatus get_property(const char *key_utf8, char *out_buf, size_t cap,
                           size_t *out_needed);
  SciteStatus localize_string(const char *key_utf8, char *out_buf, size_t cap,
                              size_t *out_needed);
  SciteStatus set_language(const char *language_name);
  SciteStatus send_message(ScitePane pane, uint32_t msg, uintptr_t wparam,
                           intptr_t lparam, intptr_t *out_result);
  SciteStatus find_text(const SciteFindParams *params, bool *out_found);
  SciteStatus replace_text(const SciteFindParams *params, int32_t *out_count);
  SciteStatus find_in_files(const SciteFindInFilesParams *params);
  SciteStatus goto_line(int64_t line_1based);
  SciteStatus set_tab_size(int32_t tab_width, bool use_tabs);
  SciteStatus set_indentation(int32_t tab_width, int32_t indent_size,
                              bool use_tabs);
  SciteStatus set_output_size(bool vertical_split, int32_t size_px);
  SciteStatus get_ui_prefs(SciteUiPrefs *out_prefs);
  SciteStatus adjust_zoom(int32_t delta);
  SciteStatus set_parameters(const SciteKeyValue *pairs, size_t count);
  SciteStatus save_session(const char *path_utf8);
  SciteStatus load_session(const char *path_utf8);
  SciteStatus request_quit(bool *out_allow_quit);
  SciteStatus run_tool_index(int32_t tool_index);
  SciteStatus stop_execute();
  SciteStatus compile_and_run();
  void go_message(int dir) { GoMessage(dir); }

  void emit_tab_list_changed();
  void emit_active_buffer_changed();
  void emit_focus_changed(ScitePane pane) noexcept;
  void emit_job_state_changed(bool running, const char *label) noexcept;
  void emit_error(SciteStatus code, const char *message) noexcept;
  void replay_initial_state();

protected:
  // SciTEBase 46 pure-virtual hooks
  void TabInsert(int index, const GUI::gui_char *title) override;
  void TabSelect(int index) override;
  void RemoveAllTabs() override;
  void WarnUser(int warnID) override;
  void GetWindowPosition(int *left, int *top, int *width, int *height,
                         int *maximize) override;
  bool OpenDialog(const FilePath &directory,
                  const GUI::gui_string &filesFilter) override;
  bool SaveAsDialog() override;
  void SaveACopy() override;
  void SaveAsHTML() override;
  void SaveAsRTF() override;
  void SaveAsPDF() override;
  void SaveAsTEX() override;
  void SaveAsXML() override;
  FilePath GetDefaultDirectory() override;
  FilePath GetSciteDefaultHome() override;
  FilePath GetSciteUserHome() override;
  void Find() override;
  MessageBoxChoice WindowMessageBox(GUI::Window &w, const GUI::gui_string &msg,
                                    MessageBoxStyle style = mbsIconWarning) override;
  void FindMessageBox(const std::string &msg,
                      const std::string *findItem = nullptr) override;
  void FindIncrement() override;
  void Filter() override;
  void FindInFiles() override;
  void Replace() override;
  void DestroyFindReplace() noexcept override;
  void GoLineDialog() override;
  void AbbrevDialog() override;
  void TabSizeDialog() override;
  bool ParametersOpen() override;
  void ParamGrab() override;
  bool ParametersDialog(bool modal) override;
  void FindReplace(bool replace) override;
  void Execute() override;
  void StopExecute() override;
  void SetFileProperties(PropSetFile &ps) override;
  void AboutDialog() override;
  void QuitProgram() override;
  void SetStatusBarText(const char *s) override;
  void ShowToolBar() override;
  void ShowTabBar() override;
  void ShowStatusBar() override;
  void ActivateWindow(const char *timestamp) override;
  void SizeContentWindows() override;
  void SizeSubWindows() override;
  void DestroyMenuItem(int menuNumber, int itemID) noexcept override;
  void CheckAMenuItem(int wIDCheckItem, bool val) override;
  void EnableAMenuItem(int wIDCheckItem, bool val) override;
  void AddToPopUp(const char *label, int cmd = 0, bool enabled = true) override;
  void PostOnMainThread(int cmd, Worker *pWorker) override;
  void WorkerCommand(int cmd, Worker *pWorker) override;
  bool GrepIntoDirectory(const FilePath &directory) override;
  void OutputAppendStringSynchronised(std::string_view s) override;
  void ShowOutputOnMainThread() override;

  void Notify(SCNotification *notification) override;
  void Trace(const char *s) override;
  void SetMenuItem(int menuNumber, int position, int itemID,
                   const GUI::gui_char *text,
                   const GUI::gui_char *mnemonic = nullptr) override;

private:
  struct MenuItemState {
    bool checked = false;
    bool enabled = true;
    bool removed = false;
    bool operator==(const MenuItemState &) const = default;
  };

  static void scintilla_notify_trampoline(void *ctx,
                                          SCNotification *notification);
  static void focus_changed_trampoline(void *ctx, ScitePane pane) noexcept;
  static SciteEvent make_event(SciteEventKind kind) noexcept;
  void emit_event(const SciteEvent &ev) noexcept;
  void emit_menu_state(int itemID, const MenuItemState &state) noexcept;
  void sync_extra_menu_states();
  void export_via_dialog(int32_t format, const char *ext);
  void maybe_emit_cursor_status() noexcept;
  void refresh_homes();
  bool is_valid_command_id(int32_t cmd_id) const noexcept;
  SciteStatus copy_utf8_result(const std::string &val, char *out_buf,
                               size_t cap, size_t *out_needed,
                               const char *too_small_msg);
  bool apply_language_override(const std::string &name);
  void apply_find_params(const SciteFindParams &params);
  SA::Position find_next_word_start(bool reverse_direction);
  void emit_chrome_visibility();
  void load_saved_prefs_into_props();
  void save_persisted_prefs();
  void record_pref_int(const char *key, int32_t value);
  void persist_pref_after_command(int32_t idm_cmd_id);
  void ensure_output_errorlist_lexer();
  void colourise_output_from(SA::Position prev_len);
  void start_current_job();
  void finish_job_execution(bool cancelled);
  void handle_job_exit(uint64_t job_id, const JobExitInfo &info);
  void post_task(std::function<void()> fn);
  void cancel_find_in_files(bool emit_event);
  void finish_find_in_files(std::unique_ptr<FindInFilesWorker> worker,
                            bool cancelled, bool emit_event);
  void handle_find_in_files_worker_cmd(int kind, uint32_t seq, Worker *pWorker);
  void append_grep_output_chunk(std::string_view chunk);
  void run_find_in_files_internal(FindInFilesWorker *worker);

  std::unique_ptr<PlatformBackend> backend_;
  std::shared_ptr<std::atomic<bool>> job_alive_;
  std::unique_ptr<PosixJobRunner> job_runner_;
  std::unique_ptr<FindInFilesWorker> find_worker_;
  std::atomic<bool> grep_recurse_subdirs_{true};
  uint32_t next_grep_seq_ = 0;
  uint32_t current_grep_seq_ = 0;
  std::string current_grep_label_;
  size_t grep_output_pane_bytes_ = 0;
  bool grep_output_truncated_ = false;
  std::optional<Job> pending_after_success_;
  size_t icmd_ = 0;
  uint64_t active_job_id_ = 0;
  std::string current_job_label_;
  SA::Position original_output_end_ = -1;
  std::string last_job_output_;
  size_t job_output_pane_bytes_ = 0;
  bool job_output_truncated_ = false;
  int last_job_flags_ = 0;
  SciteEventCallback on_event_ = nullptr;
  void *user_data_ = nullptr;
  std::string config_default_home_;
  std::string config_user_home_;
  std::string resolved_default_home_;
  std::string resolved_user_home_;
  std::string last_error_;
  std::map<int, MenuItemState> menu_states_;
  std::map<std::string, std::string> saved_prefs_;
  int32_t saved_output_height_ = 0;
  int32_t saved_output_width_ = 0;
  bool capturing_save_failure_ = false;
  bool save_failed_ = false;
  bool saving_synchronously_ = false;
  bool last_output_visible_ = false;
  bool has_last_cursor_ = false;
  SciteCursorStatusPayload last_cursor_{};
  std::chrono::steady_clock::time_point last_cursor_emit_{};
  bool owns_lua_extension_ = false;
  bool initialised_ = false;
};

} // namespace scite_host

struct SciteHost {
  std::unique_ptr<scite_host::SciTEHostImpl> impl;
};

#endif
