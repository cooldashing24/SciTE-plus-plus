#include "editor_api.h"

#ifdef __cplusplus
static_assert(SCITE_HOST_ABI_VERSION == 1u, "ABI version must be 1u");
#else
_Static_assert(SCITE_HOST_ABI_VERSION == 1u, "ABI version must be 1u");
#endif

/* Ensure key enums and tagged union types match docs/architecture/c-abi-seam.md */
static void check_contract_types(void) {
  SciteStatus status = SCITE_OK;
  (void)status;
  status = SCITE_ERR_WRONG_THREAD;
  status = SCITE_ERR_INVALID_ARG;
  status = SCITE_ERR_IO;
  status = SCITE_ERR_UNSUPPORTED;
  status = SCITE_ERR_INTERNAL;
  status = SCITE_ERR_ABI_MISMATCH;

  ScitePane pane = SCITE_PANE_NONE;
  (void)pane;
  pane = SCITE_PANE_EDITOR;
  pane = SCITE_PANE_OUTPUT;

  ScitePlatformWindow win;
  win.kind = SCITE_PLATFORM_MACOS;
  win.handle.macos.ns_window = NULL;
  win.handle.macos.wk_webview = NULL;
  win.kind = SCITE_PLATFORM_WINDOWS;
  win.handle.windows.hwnd = NULL;
  win.kind = SCITE_PLATFORM_LINUX;
  win.handle.linux_gtk.gtk_window = NULL;
  win.handle.linux_gtk.gtk_container = NULL;

  SciteEventCallback cb = NULL;
  SciteHostConfig cfg;
  cfg.abi_version = SCITE_HOST_ABI_VERSION;
  cfg.struct_size = (uint32_t)sizeof(cfg);
  cfg.default_home_utf8 = NULL;
  cfg.user_home_utf8 = NULL;
  cfg.on_event = cb;
  cfg.user_data = NULL;

  SciteEvent ev;
  ev.struct_size = (uint32_t)sizeof(ev);
  ev.kind = SCITE_EV_STATUS_TEXT;
  ev.data.status_text = "";

  /* Verify critical entry-point signatures match the locked ABI seam. */
  SciteStatus (*fn_create)(const SciteHostConfig *, SciteHost **) = scite_host_create;
  SciteStatus (*fn_attach)(SciteHost *, const ScitePlatformWindow *) = scite_host_attach;
  SciteStatus (*fn_detach)(SciteHost *) = scite_host_detach;
  void (*fn_destroy)(SciteHost *) = scite_host_destroy;
  SciteStatus (*fn_set_rect)(SciteHost *, ScitePane, const SciteRect *, bool) = scite_host_set_pane_rect;
  SciteStatus (*fn_focus)(SciteHost *, ScitePane) = scite_host_focus_pane;
  SciteStatus (*fn_send)(SciteHost *, ScitePane, uint32_t, uintptr_t, intptr_t, intptr_t *) = scite_host_send_message;
  SciteStatus (*fn_run_tool)(SciteHost *, int32_t) = scite_host_run_tool_index;
  SciteStatus (*fn_stop_exec)(SciteHost *) = scite_host_stop_execute;
  SciteStatus (*fn_compile_run)(SciteHost *) = scite_host_compile_and_run;
  SciteStatus (*fn_find)(SciteHost *, const SciteFindParams *, bool *) = scite_host_find_text;
  SciteStatus (*fn_replace)(SciteHost *, const SciteFindParams *, int32_t *) = scite_host_replace_text;
  SciteStatus (*fn_prop)(SciteHost *, const char *, char *, size_t, size_t *) = scite_host_get_property;
  SciteStatus (*fn_save_session)(SciteHost *, const char *) = scite_host_save_session;
  SciteStatus (*fn_load_session)(SciteHost *, const char *) = scite_host_load_session;
  SciteStatus (*fn_set_indent)(SciteHost *, int32_t, int32_t, bool) = scite_host_set_indentation;
  SciteStatus (*fn_set_out_size)(SciteHost *, bool, int32_t) = scite_host_set_output_size;
  SciteStatus (*fn_get_prefs)(SciteHost *, SciteUiPrefs *) = scite_host_get_ui_prefs;
  SciteStatus (*fn_zoom)(SciteHost *, int32_t) = scite_host_adjust_zoom;
  const char *(*fn_last_err)(const SciteHost *) = scite_host_last_error;

  (void)fn_create;
  (void)fn_attach;
  (void)fn_detach;
  (void)fn_destroy;
  (void)fn_set_rect;
  (void)fn_focus;
  (void)fn_send;
  (void)fn_run_tool;
  (void)fn_stop_exec;
  (void)fn_compile_run;
  (void)fn_find;
  (void)fn_replace;
  (void)fn_prop;
  (void)fn_save_session;
  (void)fn_load_session;
  (void)fn_set_indent;
  (void)fn_set_out_size;
  (void)fn_get_prefs;
  (void)fn_zoom;
  (void)fn_last_err;
}

int main(void) {
  check_contract_types();
  return 0;
}
