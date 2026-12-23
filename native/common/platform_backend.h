#ifndef SCITE_COMMON_PLATFORM_BACKEND_H
#define SCITE_COMMON_PLATFORM_BACKEND_H

#include <cstdint>
#include <functional>
#include <memory>
#include <string>

#include "editor_api.h"

struct SCNotification;
struct Worker;
class SciTEBase;

namespace GUI {
class ScintillaWindow;
}

namespace scite_host {

using NotifyFn = void (*)(void *ctx, SCNotification *notification);
using FocusChangedFn = void (*)(void *ctx, ScitePane pane);

enum class MessageBoxChoiceKind : int {
  ok = 0,
  cancel = 1,
  yes = 2,
  no = 3,
};

/**
 * Compile-time platform backend seam between SciTEHost (native/common/)
 * and concrete hosts:
 *   - native/headless/ (Ticket #11, SCITE_HOST_BACKEND=headless)
 *   - native/macos/    (Ticket #13, SCITE_HOST_BACKEND=macos)
 *
 * Strictly free of Objective-C, AppKit, Win32, and GTK types/headers.
 */
class PlatformBackend {
public:
  virtual ~PlatformBackend() = default;

  /** Create and bind the dual editor/output Scintilla views. */
  virtual bool create_views(NotifyFn notify, void *ctx,
                            GUI::ScintillaWindow &wEditor,
                            GUI::ScintillaWindow &wOutput) = 0;

  /** Tear down view resources before SciTEBase destruction completes. */
  virtual void destroy_views() noexcept = 0;

  /** Attach native host views into a platform window handle. */
  virtual SciteStatus attach(const ScitePlatformWindow *window) = 0;

  /** Detach native host views (unregister observers before removing views). */
  virtual SciteStatus detach() = 0;

  /** Position/show/hide editor or output pane within host viewport. */
  virtual SciteStatus set_pane_rect(ScitePane pane, const SciteRect *rect,
                                    bool visible) = 0;

  /** Move native keyboard focus to the requested pane. */
  virtual SciteStatus focus_pane(ScitePane pane) = 0;

  /** Marshal a background Worker completion back to the main thread. */
  virtual void post_on_main_thread(int cmd, Worker *pWorker,
                                   SciTEBase *owner) = 0;

  /** Marshal an arbitrary callback onto the main thread.
   *  Implementations must swallow exceptions and guard against teardown. */
  virtual void post_main_thread_task(std::function<void()> task) {
    (void)task;
  }

  /** Drain queued main-thread tasks on backends without an OS event loop.
   *  Returns true if at least one task was executed. */
  virtual bool drain_main_thread_tasks(int timeout_ms = 0) {
    (void)timeout_ms;
    return false;
  }

  /** Return true if the current thread is allowed to call C ABI functions. */
  virtual bool is_main_thread() const noexcept = 0;

  /** Default SciTE++-owned data directory (never org.scintilla.SciTE). */
  virtual std::string default_app_data_dir() const = 0;

  /** Optional callback for native keyboard focus transitions between panes. */
  virtual void set_focus_callback(FocusChangedFn fn, void *ctx) {
    (void)fn;
    (void)ctx;
  }

  /** Optional native open/save dialogs (Ticket #13 overrides on macOS). */
  virtual SciteStatus open_dialog(SciTEBase *owner) {
    (void)owner;
    return SCITE_ERR_UNSUPPORTED;
  }

  virtual SciteStatus save_dialog(SciTEBase *owner) {
    (void)owner;
    return SCITE_ERR_UNSUPPORTED;
  }

  /** Optional native save panel that passes the selected UTF-8 path to on_selected.
   *  Used for Save a Copy and Export (HTML/RTF/PDF/TeX/XML). */
  virtual SciteStatus
  save_path_dialog(SciTEBase *owner, const std::string &suggested_name,
                   std::function<void(const char *path_utf8)> on_selected) {
    (void)owner;
    (void)suggested_name;
    (void)on_selected;
    return SCITE_ERR_UNSUPPORTED;
  }

  /** Optional synchronous modal save panel for close/quit/build save prompts.
   *  Returns true with a non-empty file path only when the user confirms save. */
  virtual bool save_path_dialog_modal(SciTEBase *owner,
                                      const std::string &suggested_name,
                                      std::string &out_path_utf8) {
    (void)owner;
    (void)suggested_name;
    out_path_utf8.clear();
    return false;
  }

  /** Optional native alert dialog (style uses SciTEBase mbs* bitflags).
   *  Headless backends return MessageBoxChoiceKind::ok by default. */
  virtual MessageBoxChoiceKind message_box(const std::string &message_utf8,
                                           int style) {
    (void)message_utf8;
    (void)style;
    return MessageBoxChoiceKind::ok;
  }
};

/** Provided by the selected backend library (headless, macos, etc.). */
std::unique_ptr<PlatformBackend> create_platform_backend();

} // namespace scite_host

#endif
