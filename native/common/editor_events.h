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
