#ifndef SCITE_PROTOTYPE_HOST_SHIM_H
#define SCITE_PROTOTYPE_HOST_SHIM_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct HostStateEvent {
  const char *file_path;     /* UTF-8, empty string if untitled */
  const char *lexer_name;    /* UTF-8 */
  bool dirty;
  bool editor_focused;
  int64_t byte_length;
  int64_t line_count;
  double appkit_x;
  double appkit_y;
  double appkit_w;
  double appkit_h;
  bool content_flipped;
  const char *last_error;    /* UTF-8, empty if none */
} HostStateEvent;

typedef void (*HostStateCallback)(const HostStateEvent *event, void *user_data);

/* All functions must be called on the macOS main thread. */
bool host_attach(void *ns_window, void *wk_webview, HostStateCallback cb, void *user_data);
void host_detach(void);

/* React sends logical CSS rect relative to the WebView viewport (top-left origin). */
void host_set_container_rect(double x, double y, double width, double height,
                             double viewport_w, double viewport_h);

void host_set_lexer(const char *lexer_name);
void host_focus_editor(void);
void host_find_next(const char *query);
void host_open_dialog(void);
void host_save_dialog(void);
void host_save_current(void);

#ifdef __cplusplus
}
#endif

#endif
