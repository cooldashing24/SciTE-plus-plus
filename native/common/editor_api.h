#ifndef SCITE_COMMON_EDITOR_API_H
#define SCITE_COMMON_EDITOR_API_H

#include "editor_events.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SCITE_HOST_ABI_VERSION 1u

typedef struct SciteHost SciteHost;

typedef enum ScitePlatformKind {
  SCITE_PLATFORM_MACOS = 1,
  SCITE_PLATFORM_WINDOWS = 2,
  SCITE_PLATFORM_LINUX = 3,
} ScitePlatformKind;

typedef struct ScitePlatformWindow {
  ScitePlatformKind kind;
  union {
    struct {
      void *ns_window;   /* NSWindow* */
      void *wk_webview;  /* WKWebView* (WryWebView), optional for split chrome */
    } macos;
    struct {
      void *hwnd;        /* HWND */
    } windows;
    struct {
      void *gtk_window;    /* GtkWindow* */
      void *gtk_container; /* GtkWidget* */
    } linux_gtk;
  } handle;
} ScitePlatformWindow;

typedef struct SciteHostConfig {
  uint32_t abi_version;
  uint32_t struct_size;
  const char *default_home_utf8; /* Optional override; NULL uses app bundle / $SciTE_HOME */
  const char *user_home_utf8;    /* Optional override; NULL uses app data / $SciTE_USERHOME */
  SciteEventCallback on_event;
  void *user_data;
} SciteHostConfig;

/* Logical CSS rect relative to host viewport (top-left origin). */
typedef struct SciteRect {
  double x;
  double y;
  double width;
  double height;
  double viewport_w;
  double viewport_h;
} SciteRect;

typedef enum SciteExportFormat {
  SCITE_EXPORT_HTML = 1,
  SCITE_EXPORT_PDF = 2,
  SCITE_EXPORT_RTF = 3,
  SCITE_EXPORT_TEX = 4,
  SCITE_EXPORT_XML = 5,
} SciteExportFormat;

typedef struct SciteFindParams {
  const char *find_text;
  const char *replace_text; /* Used by replace operations only */
  bool match_case;
  bool whole_word;
  bool word_start;
  bool reg_exp;
  bool wrap_around;
  bool search_up;
  bool transform_backslash;
  bool replace_all;
  bool in_selection;
} SciteFindParams;

typedef struct SciteFindInFilesParams {
  const char *find_text;
  const char *directory;
  const char *file_filter; /* e.g. "*.cpp;*.h" */
  bool match_case;
  bool whole_word;
  bool recurse_subdirs;
} SciteFindInFilesParams;

typedef struct SciteKeyValue {
  const char *key;
  const char *value;
} SciteKeyValue;

typedef struct SciteUiPrefs {
  int32_t tab_width;
  int32_t indent_size;
  bool use_tabs;
  bool split_vertical;
  bool show_output;
  int32_t output_height; /* Bottom split size (px), 0 if unset */
  int32_t output_width;  /* Right split size (px), 0 if unset */
} SciteUiPrefs;

/* 1. Lifecycle */
SciteStatus scite_host_create(const SciteHostConfig *config, SciteHost **out_host);
SciteStatus scite_host_attach(SciteHost *host, const ScitePlatformWindow *window);
SciteStatus scite_host_detach(SciteHost *host);
void scite_host_destroy(SciteHost *host);

/* 2. Layout & focus (host stores edge insets for synchronous native live resize) */
SciteStatus scite_host_set_pane_rect(SciteHost *host, ScitePane pane,
                                     const SciteRect *rect, bool visible);
SciteStatus scite_host_focus_pane(SciteHost *host, ScitePane pane);

/* 3. Document / buffer operations */
SciteStatus scite_host_new_buffer(SciteHost *host);
SciteStatus scite_host_open_path(SciteHost *host, const char *path_utf8);
SciteStatus scite_host_open_dialog(SciteHost *host);
SciteStatus scite_host_save(SciteHost *host);
SciteStatus scite_host_save_as_path(SciteHost *host, const char *path_utf8);
SciteStatus scite_host_save_dialog(SciteHost *host);
SciteStatus scite_host_save_copy(SciteHost *host, const char *path_utf8);
SciteStatus scite_host_export_as(SciteHost *host, SciteExportFormat format,
                                 const char *path_utf8);
SciteStatus scite_host_close_buffer(SciteHost *host, int32_t index);
SciteStatus scite_host_activate_buffer(SciteHost *host, int32_t index);

/* 4. SciTE commands & engine */
SciteStatus scite_host_execute_command_id(SciteHost *host, int32_t idm_cmd_id);
SciteStatus scite_host_run_tool_index(SciteHost *host, int32_t tool_index);
SciteStatus scite_host_stop_execute(SciteHost *host);
SciteStatus scite_host_compile_and_run(SciteHost *host);
SciteStatus scite_host_set_language(SciteHost *host, const char *language_name);

/* Restricted escape hatch: internal Rust / Compatibility Suite only.
 * Never expose to arbitrary React keystroke or buffer IPC. */
SciteStatus scite_host_send_message(SciteHost *host, ScitePane pane,
                                    uint32_t msg, uintptr_t wparam,
                                    intptr_t lparam, intptr_t *out_result);

/* 5. Find / Replace / Dialog submissions */
SciteStatus scite_host_find_text(SciteHost *host, const SciteFindParams *params, bool *out_found);
SciteStatus scite_host_replace_text(SciteHost *host, const SciteFindParams *params, int32_t *out_count);
SciteStatus scite_host_find_in_files(SciteHost *host, const SciteFindInFilesParams *params);
SciteStatus scite_host_goto_line(SciteHost *host, int64_t line_1based);
SciteStatus scite_host_set_tab_size(SciteHost *host, int32_t tab_width, bool use_tabs);
SciteStatus scite_host_set_indentation(SciteHost *host, int32_t tab_width,
                                       int32_t indent_size, bool use_tabs);
SciteStatus scite_host_set_output_size(SciteHost *host, bool vertical_split,
                                       int32_t size_px);
SciteStatus scite_host_get_ui_prefs(SciteHost *host, SciteUiPrefs *out_prefs);
/* delta > 0 zooms in, delta < 0 zooms out, delta == 0 resets zoom to 0. */
SciteStatus scite_host_adjust_zoom(SciteHost *host, int32_t delta);
SciteStatus scite_host_set_parameters(SciteHost *host, const SciteKeyValue *pairs, size_t count);

/* 6. Properties & localization pull (writes UTF-8 NUL-terminated; returns required size) */
SciteStatus scite_host_reload_properties(SciteHost *host);
SciteStatus scite_host_get_property(SciteHost *host, const char *key_utf8,
                                    char *out_buf, size_t cap, size_t *out_needed);
SciteStatus scite_host_localize_string(SciteHost *host, const char *key_utf8,
                                       char *out_buf, size_t cap, size_t *out_needed);

/* 7. Session & shutdown */
SciteStatus scite_host_save_session(SciteHost *host, const char *path_utf8);
SciteStatus scite_host_load_session(SciteHost *host, const char *path_utf8);
SciteStatus scite_host_request_quit(SciteHost *host, bool *out_allow_quit);

/* Diagnostic helper (valid on calling thread only) */
const char *scite_host_last_error(const SciteHost *host);

#ifdef __cplusplus
}
#endif

#endif
