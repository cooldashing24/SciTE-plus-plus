# Narrow C ABI Seam Specification (`native/common/`)

Contract between the Tauri 2 Rust host and the **Native Editor Host** (`native/macos/`, later `native/windows/` and `native/linux/`), ready to transcribe into `native/common/editor_api.h` and `native/common/editor_events.h` during Sprint 1 scaffolding.

Informed by [0001-native-scintilla-host-in-tauri.md](../adr/0001-native-scintilla-host-in-tauri.md), [0003-scitebase-adapter-and-dual-scintilla.md](../adr/0003-scitebase-adapter-and-dual-scintilla.md), the Tauri 2 `NSView` research (`research/tauri-macos-nsview`), and the validated prototype (`prototype/tauri-cocoa-scintilla`, `2e732cd`).

## Core Invariants

1. **Zero keystroke / buffer IPC:** Scintilla owns both the editor (`wEditor`) and output pane (`wOutput`) document buffers. No raw keystrokes, `SCN_CHARADDED`, or bulk document text cross React/Rust IPC.
2. **Strict main-thread discipline:** Every `scite_host_*` call executes on the OS main/UI thread (returning `SCITE_ERR_WRONG_THREAD` otherwise). Rust `async` commands hop via `run_on_main_thread` / `with_webview`.
3. **Synchronous, borrowed events:** Native worker threads (build jobs, Find-in-Files) coalesce output and marshal to the main thread before touching Scintilla or calling `SciteEventCallback`. All pointers inside `SciteEvent` are borrowed for the duration of the callback only; Rust copies into owned types immediately.
4. **No exceptions across FFI:** Neither C++ exceptions nor Objective-C `NSException`s cross the C boundary. Every call returns `SciteStatus` (or writes through an out-param).
5. **Opaque, multi-window-safe handle:** `SciteHost*` replaces the prototype's global singleton. Each handle owns one `SciTEHost : SciTEBase` plus both native Scintilla views.
6. **Compile-time platform isolation:** `native/common/*.h` contains zero Objective-C, AppKit, Win32, or GTK headers/types. Platform backends live in `native/{macos,windows,linux}/` and are selected at CMake configure time.

## `native/common/editor_events.h`

```c
#ifndef SCITE_COMMON_EDITOR_EVENTS_H
#define SCITE_COMMON_EDITOR_EVENTS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum SciteStatus {
  SCITE_OK = 0,
  SCITE_ERR_WRONG_THREAD = 1,
  SCITE_ERR_INVALID_ARG = 2,
  SCITE_ERR_IO = 3,
  SCITE_ERR_UNSUPPORTED = 4,
  SCITE_ERR_INTERNAL = 5,
  SCITE_ERR_ABI_MISMATCH = 6,
} SciteStatus;

typedef enum ScitePane {
  SCITE_PANE_NONE = 0,
  SCITE_PANE_EDITOR = 1,
  SCITE_PANE_OUTPUT = 2,
} ScitePane;

typedef enum SciteChildDialog {
  SCITE_DIALOG_GO_LINE = 1,
  SCITE_DIALOG_TAB_SIZE = 2,
  SCITE_DIALOG_PARAMETERS = 3,
  SCITE_DIALOG_ABBREV = 4,
  SCITE_DIALOG_FIND_IN_FILES = 5,
  SCITE_DIALOG_FIND_REPLACE = 6,
} SciteChildDialog;
/* Note: Open/Save/Alerts/About use native OS chrome (ADR-0003). */

typedef struct SciteTabInfo {
  int32_t index;
  const char *title;     /* UTF-8, borrowed */
  const char *file_path; /* UTF-8, empty if untitled, borrowed */
  bool dirty;
  bool read_only;
} SciteTabInfo;

typedef struct SciteTabListPayload {
  const SciteTabInfo *items;
  size_t count;
  int32_t active_index;
} SciteTabListPayload;

typedef struct SciteActiveBufferPayload {
  int32_t index;
  const char *file_path; /* UTF-8, empty if untitled */
  const char *title;     /* UTF-8 */
  const char *language;  /* UTF-8 lexer/mode name */
  const char *encoding;  /* UTF-8 (e.g. "UTF-8", "UTF-16LE") */
  const char *eol_mode;  /* "LF" | "CRLF" | "CR" */
  bool read_only;
  bool dirty;
  bool overwrite_mode;
  int64_t line_count;
  int64_t byte_length;
} SciteActiveBufferPayload;

typedef struct SciteCursorStatusPayload {
  int64_t line;      /* 1-based */
  int64_t column;    /* 1-based */
  int64_t sel_chars;
  int64_t sel_lines;
} SciteCursorStatusPayload;

typedef struct SciteChromeVisibilityPayload {
  bool show_toolbar;
  bool show_tabbar;
  bool show_statusbar;
  bool show_output;
  bool output_split_vertical;
} SciteChromeVisibilityPayload;

typedef struct SciteMenuStatePayload {
  int32_t menu_id; /* SciTE IDM_* command ID */
  bool checked;
  bool enabled;
  bool removed;
} SciteMenuStatePayload;

typedef struct SciteJobStatePayload {
  bool running;
  const char *command_label; /* UTF-8 */
} SciteJobStatePayload;

typedef struct SciteErrorPayload {
  SciteStatus code;
  const char *message; /* UTF-8 */
} SciteErrorPayload;

typedef enum SciteEventKind {
  SCITE_EV_TAB_LIST_CHANGED = 1,
  SCITE_EV_ACTIVE_BUFFER_CHANGED = 2,
  SCITE_EV_DIRTY_CHANGED = 3,
  SCITE_EV_STATUS_TEXT = 4,
  SCITE_EV_CURSOR_STATUS = 5, /* Coalesced ~60 ms, skipped if unchanged */
  SCITE_EV_FOCUS_CHANGED = 6,
  SCITE_EV_CHROME_VISIBILITY = 7,
  SCITE_EV_MENU_STATE_CHANGED = 8,
  SCITE_EV_OPEN_CHILD_DIALOG = 9,
  SCITE_EV_JOB_STATE_CHANGED = 10,
  SCITE_EV_ERROR = 11,
} SciteEventKind;

typedef struct SciteEvent {
  uint32_t struct_size;
  SciteEventKind kind;
  union {
    SciteTabListPayload tab_list;
    SciteActiveBufferPayload active_buffer;
    struct {
      int32_t index;
      bool dirty;
    } dirty_changed;
    const char *status_text;
    SciteCursorStatusPayload cursor_status;
    ScitePane focused_pane;
    SciteChromeVisibilityPayload chrome_visibility;
    SciteMenuStatePayload menu_state;
    SciteChildDialog dialog;
    SciteJobStatePayload job_state;
    SciteErrorPayload error;
  } data;
} SciteEvent;

typedef void (*SciteEventCallback)(const SciteEvent *event, void *user_data);

#ifdef __cplusplus
}
#endif

#endif
```

## `native/common/editor_api.h`

```c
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
```

## Prototype-Verified macOS Implementation Notes (`native/macos/`)

- Include `#import "ILexer.h"` **before** `#import "Lexilla.h"` when calling `CreateLexer()`.
- Set `scintillaView.clipsToBounds = YES;` explicitly (macOS 14+ SDK default is `NO`).
- Flip Y coordinates when `![contentView isFlipped]` (`y_appkit = bounds.height - top - height`).
- Recompute frames inside `NSViewFrameDidChangeNotification` wrapped in `[CATransaction begin]; [CATransaction setDisableActions:YES]; ... [CATransaction commit];`.
- Stage multi-rep `.tiff` cursor assets (`mac_cursor_busy.tiff`, `mac_cursor_flipped.tiff`, `info_bar_bg.tiff`) generated from `scintilla/cocoa/res/*.png` via `tiffutil -cathidpicheck` into `.app/Contents/Resources/` (`ScintillaView.mm:1246,1255` and `InfoBar.mm:85` load `.tiff`, not `.png`) to prevent `Wait cursor is invalid.` / `Reverse arrow cursor is invalid.` warnings.
- Route Edit menu items via `muda::PredefinedMenuItem` (`nil`-targeted responder chain) so `Cmd+C/V/X/A/Z` work identically in `SCIContentView` and React `<input>` fields.
- Remove `NSNotificationCenter` and `firstResponder` KVO observers before `removeFromSuperview` during `scite_host_detach()`.
