// macOS Native Editor Host smoke test (Ticket #13).
// Verifies the real Cocoa ScintillaView dual-pane host strictly through the
// C ABI plus read-only AppKit inspection of the host NSWindow hierarchy.
//
// Prototype-verified include rule: ILexer.h MUST precede Lexilla.h.
#import <Cocoa/Cocoa.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "ILexer.h"
#include "Lexilla.h"
#include "Scintilla.h"
#include "ScintillaView.h"
#include "editor_api.h"

@interface SciteFlippedTestView : NSView
@end

@implementation SciteFlippedTestView
- (BOOL)isFlipped {
  return YES;
}
@end

namespace {

namespace fs = std::filesystem;

struct EventLog {
  int tab_list_count = 0;
  int active_buffer_count = 0;
  int focus_changed_count = 0;
  int error_count = 0;
  int job_started_count = 0;
  int job_finished_count = 0;
  bool job_running = false;
  ScitePane last_focused_pane = SCITE_PANE_NONE;
  std::string last_language;
  std::string last_file_path;
  std::string last_error;
  bool last_dirty = false;
};

void on_host_event(const SciteEvent *ev, void *user_data) {
  if (!ev || !user_data) {
    return;
  }
  auto *log = static_cast<EventLog *>(user_data);
  switch (ev->kind) {
  case SCITE_EV_TAB_LIST_CHANGED:
    log->tab_list_count++;
    break;
  case SCITE_EV_ACTIVE_BUFFER_CHANGED:
    log->active_buffer_count++;
    log->last_language =
        ev->data.active_buffer.language ? ev->data.active_buffer.language : "";
    log->last_file_path = ev->data.active_buffer.file_path
                              ? ev->data.active_buffer.file_path
                              : "";
    log->last_dirty = ev->data.active_buffer.dirty;
    break;
  case SCITE_EV_DIRTY_CHANGED:
    log->last_dirty = ev->data.dirty_changed.dirty;
    break;
  case SCITE_EV_FOCUS_CHANGED:
    log->focus_changed_count++;
    log->last_focused_pane = ev->data.focused_pane;
    break;
  case SCITE_EV_JOB_STATE_CHANGED:
    log->job_running = ev->data.job_state.running;
    if (ev->data.job_state.running) {
      log->job_started_count++;
    } else {
      log->job_finished_count++;
    }
    break;
  case SCITE_EV_ERROR:
    log->error_count++;
    log->last_error = ev->data.error.message ? ev->data.error.message : "";
    break;
  default:
    break;
  }
}

SciteHostConfig make_config(EventLog *log, const std::string &default_home,
                            const std::string &user_home) {
  SciteHostConfig cfg{};
  cfg.abi_version = SCITE_HOST_ABI_VERSION;
  cfg.struct_size = sizeof(SciteHostConfig);
  cfg.default_home_utf8 = default_home.c_str();
  cfg.user_home_utf8 = user_home.c_str();
  cfg.on_event = &on_host_event;
  cfg.user_data = log;
  return cfg;
}

NSWindow *create_offscreen_window(CGFloat width, CGFloat height) {
  NSRect rect = NSMakeRect(-2000.0, -2000.0, width, height);
  NSWindow *window =
      [[NSWindow alloc] initWithContentRect:rect
                                  styleMask:(NSWindowStyleMaskTitled |
                                             NSWindowStyleMaskResizable)
                                    backing:NSBackingStoreBuffered
                                      defer:NO];
  [window setReleasedWhenClosed:NO];
  return window;
}

std::vector<ScintillaView *> collect_scintilla_views(NSView *root) {
  std::vector<ScintillaView *> found;
  for (NSView *sub in root.subviews) {
    if ([sub isKindOfClass:[ScintillaView class]]) {
      found.push_back((ScintillaView *)sub);
    }
  }
  return found;
}

bool approx_eq(double a, double b, double eps = 1.0) {
  return std::fabs(a - b) <= eps;
}

intptr_t send_sci(SciteHost *host, ScitePane pane, uint32_t msg,
                  uintptr_t wparam = 0, intptr_t lparam = 0) {
  intptr_t out = 0;
  SciteStatus st =
      scite_host_send_message(host, pane, msg, wparam, lparam, &out);
  if (st != SCITE_OK) {
    std::fprintf(stderr, "scite_host_send_message failed with status %d\n",
                 static_cast<int>(st));
    std::abort();
  }
  return out;
}

std::string get_sci_text(SciteHost *host, ScitePane pane) {
  intptr_t len = send_sci(host, pane, SCI_GETLENGTH);
  std::string buf(static_cast<size_t>(len) + 1, '\0');
  send_sci(host, pane, SCI_GETTEXT, static_cast<uintptr_t>(buf.size()),
           reinterpret_cast<intptr_t>(buf.data()));
  buf.resize(static_cast<size_t>(len));
  return buf;
}

void write_file(const fs::path &path, const std::string &content) {
  std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
  if (!ofs.is_open()) {
    std::fprintf(stderr, "Failed to open file for write: %s\n",
                 path.c_str());
    std::abort();
  }
  ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
  if (!ofs.good()) {
    std::fprintf(stderr, "Failed to write file: %s\n", path.c_str());
    std::abort();
  }
}

std::string read_file(const fs::path &path) {
  std::ifstream ifs(path, std::ios::binary);
  if (!ifs.is_open()) {
    std::fprintf(stderr, "Failed to open file for read: %s\n", path.c_str());
    std::abort();
  }
  return std::string((std::istreambuf_iterator<char>(ifs)),
                     std::istreambuf_iterator<char>());
}

#define CHECK(cond)                                                            \
  do {                                                                         \
    if (!(cond)) {                                                             \
      std::fprintf(stderr, "CHECK FAILED at line %d: %s\n", __LINE__, #cond);  \
      return 1;                                                                \
    }                                                                          \
  } while (0)

int run_tests(const std::string &scite_props_dir) {
  // Ensure AppKit is initialized (required for ScintillaCocoa NSApp.isActive).
  [NSApplication sharedApplication];

  // Confirm Lexilla CreateLexer works with ILexer.h included before Lexilla.h.
  auto *cpp_lexer = CreateLexer("cpp");
  CHECK(cpp_lexer != nullptr);
  cpp_lexer->Release();

  // Verify bundled cursor TIFF assets exist in the .app bundle resources so
  // ScintillaView +initialize loads custom cursors without NSLog warnings.
  NSBundle *mainBundle = [NSBundle mainBundle];
  NSString *busyPath =
      [mainBundle pathForResource:@"mac_cursor_busy" ofType:@"tiff"];
  NSString *flipPath =
      [mainBundle pathForResource:@"mac_cursor_flipped" ofType:@"tiff"];
  CHECK(busyPath != nil);
  CHECK(flipPath != nil);

  fs::path temp_dir =
      fs::temp_directory_path() /
      ("scite_macos_smoke_" + std::to_string(getpid()));
  fs::remove_all(temp_dir);
  fs::create_directories(temp_dir);
  const std::string user_home = temp_dir.string();
  write_file(
      temp_dir / "SciTEUser.properties",
      "command.name.0.*=GCD Output Test\n"
      "command.0.*=sh -c \"echo 'macos-gcd-line:7: error: boom'\"\n"
      "command.subsystem.0.*=0\n"
      "command.save.before.0.*=2\n"
      "command.name.1.*=Sleeper\n"
      "command.1.*=sh -c 'sleep 30 & wait'\n"
      "command.subsystem.1.*=0\n"
      "command.save.before.1.*=2\n");

  // 1. Lifecycle + dual-host ownership (no global singletons)
  EventLog log1{};
  EventLog log2{};
  SciteHostConfig cfg1 = make_config(&log1, scite_props_dir, user_home);
  SciteHostConfig cfg2 = make_config(&log2, scite_props_dir, user_home);
  SciteHost *host1 = nullptr;
  SciteHost *host2 = nullptr;

  CHECK(scite_host_create(&cfg1, &host1) == SCITE_OK);
  CHECK(host1 != nullptr);
  CHECK(scite_host_create(&cfg2, &host2) == SCITE_OK);
  CHECK(host2 != nullptr);

  // Trigger ScintillaView +initialize early and verify cursor resources loaded
  // cleanly (ctest also checks stdout/stderr via FAIL_REGULAR_EXPRESSION).
  NSWindow *win1 = create_offscreen_window(1000.0, 700.0);
  NSWindow *win2 = create_offscreen_window(800.0, 600.0);
  NSView *content1 = [win1 contentView];
  NSView *content2 = [win2 contentView];
  CHECK(content1 != nil && content2 != nil);

  // 2. Non-macOS kind & null handle rejection
  ScitePlatformWindow bad_kind{};
  bad_kind.kind = SCITE_PLATFORM_LINUX;
  CHECK(scite_host_attach(host1, &bad_kind) == SCITE_ERR_UNSUPPORTED);

  ScitePlatformWindow bad_win{};
  bad_win.kind = SCITE_PLATFORM_MACOS;
  bad_win.handle.macos.ns_window = nullptr;
  CHECK(scite_host_attach(host1, &bad_win) == SCITE_ERR_INVALID_ARG);

  // 3. Wrong-thread rejection
  std::atomic<SciteStatus> bg_attach_status{SCITE_OK};
  std::atomic<SciteStatus> bg_focus_status{SCITE_OK};
  std::atomic<SciteStatus> bg_rect_status{SCITE_OK};
  std::atomic<SciteStatus> bg_dialog_status{SCITE_OK};
  std::thread worker([&]() {
    ScitePlatformWindow w{};
    w.kind = SCITE_PLATFORM_MACOS;
    w.handle.macos.ns_window = (__bridge void *)win1;
    bg_attach_status.store(scite_host_attach(host1, &w));
    bg_focus_status.store(scite_host_focus_pane(host1, SCITE_PANE_EDITOR));
    SciteRect r{0, 0, 500, 400, 1000, 700};
    bg_rect_status.store(
        scite_host_set_pane_rect(host1, SCITE_PANE_EDITOR, &r, true));
    bg_dialog_status.store(scite_host_open_dialog(host1));
  });
  worker.join();
  CHECK(bg_attach_status.load() == SCITE_ERR_WRONG_THREAD);
  CHECK(bg_focus_status.load() == SCITE_ERR_WRONG_THREAD);
  CHECK(bg_rect_status.load() == SCITE_ERR_WRONG_THREAD);
  CHECK(bg_dialog_status.load() == SCITE_ERR_WRONG_THREAD);

  // 4. Attach both independent hosts to separate NSWindows
  ScitePlatformWindow pw1{};
  pw1.kind = SCITE_PLATFORM_MACOS;
  pw1.handle.macos.ns_window = (__bridge void *)win1;
  CHECK(scite_host_attach(host1, &pw1) == SCITE_OK);

  ScitePlatformWindow pw2{};
  pw2.kind = SCITE_PLATFORM_MACOS;
  pw2.handle.macos.ns_window = (__bridge void *)win2;
  CHECK(scite_host_attach(host2, &pw2) == SCITE_OK);

  auto views1 = collect_scintilla_views(content1);
  auto views2 = collect_scintilla_views(content2);
  CHECK(views1.size() == 2);
  CHECK(views2.size() == 2);
  CHECK(views1[0] != views1[1]);
  CHECK(views2[0] != views2[1]);
  CHECK(views1[0] != views2[0] && views1[0] != views2[1]);
  CHECK(views1[1] != views2[0] && views1[1] != views2[1]);

  // macOS 14+ SDK defaults clipsToBounds to NO; must be YES explicitly.
  for (ScintillaView *sv : views1) {
    CHECK(sv.clipsToBounds == YES);
    CHECK(sv.scrollView.scrollerStyle == NSScrollerStyleOverlay);
    CHECK(sv.scrollView.autohidesScrollers == YES);
  }
  for (ScintillaView *sv : views2) {
    CHECK(sv.clipsToBounds == YES);
    CHECK(sv.scrollView.scrollerStyle == NSScrollerStyleOverlay);
    CHECK(sv.scrollView.autohidesScrollers == YES);
  }
  if (@available(macOS 10.14, *)) {
    CHECK([win1.appearance.name isEqualToString:NSAppearanceNameAqua]);
  }

  // 5. Y-flip geometry math & live resize via NSViewFrameDidChangeNotification
  const CGFloat cw = content1.bounds.size.width;
  const CGFloat ch = content1.bounds.size.height;
  const bool flipped = [content1 isFlipped];

  // Editor pane: top Chrome = 40, bottom area (output + status) = 220
  SciteRect editor_rect{10.0, 40.0, cw - 20.0, ch - 260.0, cw, ch};
  SciteRect output_rect{10.0, ch - 210.0, cw - 20.0, 180.0, cw, ch};
  CHECK(scite_host_set_pane_rect(host1, SCITE_PANE_EDITOR, &editor_rect,
                                 true) == SCITE_OK);
  CHECK(scite_host_set_pane_rect(host1, SCITE_PANE_OUTPUT, &output_rect,
                                 true) == SCITE_OK);

  // Also reject invalid pane / null rect
  CHECK(scite_host_set_pane_rect(host1, SCITE_PANE_NONE, &editor_rect, true) ==
        SCITE_ERR_INVALID_ARG);
  CHECK(scite_host_set_pane_rect(host1, SCITE_PANE_EDITOR, nullptr, true) ==
        SCITE_ERR_INVALID_ARG);

  ScintillaView *editorView1 = views1[0];
  ScintillaView *outputView1 = views1[1];
  const double expected_editor_y =
      flipped ? 40.0 : (ch - 40.0 - (ch - 260.0));
  const double expected_output_y =
      flipped ? (ch - 210.0) : (ch - (ch - 210.0) - 180.0);
  CHECK(approx_eq(editorView1.frame.origin.x, 10.0));
  CHECK(approx_eq(editorView1.frame.origin.y, expected_editor_y));
  CHECK(approx_eq(editorView1.frame.size.width, cw - 20.0));
  CHECK(approx_eq(editorView1.frame.size.height, ch - 260.0));
  CHECK(approx_eq(outputView1.frame.origin.x, 10.0));
  CHECK(approx_eq(outputView1.frame.origin.y, expected_output_y));
  CHECK(approx_eq(outputView1.frame.size.height, 180.0));
  CHECK(!editorView1.isHidden);
  CHECK(!outputView1.isHidden);

  // Hide output pane and verify
  CHECK(scite_host_set_pane_rect(host1, SCITE_PANE_OUTPUT, &output_rect,
                                 false) == SCITE_OK);
  CHECK(outputView1.isHidden);
  CHECK(scite_host_set_pane_rect(host1, SCITE_PANE_OUTPUT, &output_rect,
                                 true) == SCITE_OK);

  // Vertical (Right) split geometry: BOTH panes must stay strictly below the
  // top toolbar inset (38) and above the bottom status bar inset (24).
  const double v_top = 38.0;
  const double v_bot = 24.0;
  const double v_h = ch - v_top - v_bot;
  const double v_out_w = 320.0;
  const double v_ed_w = cw - 5.0 - v_out_w;
  SciteRect v_editor{0.0, v_top, v_ed_w, v_h, cw, ch};
  SciteRect v_output{v_ed_w + 5.0, v_top, v_out_w, v_h, cw, ch};
  CHECK(scite_host_set_pane_rect(host1, SCITE_PANE_EDITOR, &v_editor, true) ==
        SCITE_OK);
  CHECK(scite_host_set_pane_rect(host1, SCITE_PANE_OUTPUT, &v_output, true) ==
        SCITE_OK);
  const double expected_v_y = flipped ? v_top : v_bot;
  CHECK(approx_eq(editorView1.frame.origin.y, expected_v_y));
  CHECK(approx_eq(outputView1.frame.origin.y, expected_v_y));
  CHECK(approx_eq(editorView1.frame.size.height, v_h));
  CHECK(approx_eq(outputView1.frame.size.height, v_h));
  CHECK(approx_eq(editorView1.frame.size.width, v_ed_w));
  CHECK(approx_eq(outputView1.frame.origin.x, v_ed_w + 5.0));
  CHECK(approx_eq(outputView1.frame.size.width, v_out_w));
  CHECK(!outputView1.isHidden);

  // Restore horizontal (Bottom) split layout before live-resize assertions.
  CHECK(scite_host_set_pane_rect(host1, SCITE_PANE_EDITOR, &editor_rect,
                                 true) == SCITE_OK);
  CHECK(scite_host_set_pane_rect(host1, SCITE_PANE_OUTPUT, &output_rect,
                                 true) == SCITE_OK);

  // Trigger live resize via NSWindow setContentSize: (grow)
  const CGFloat new_cw = 1240.0;
  const CGFloat new_ch = 820.0;
  [win1 setContentSize:NSMakeSize(new_cw, new_ch)];
  const CGFloat actual_cw = content1.bounds.size.width;
  const CGFloat actual_ch = content1.bounds.size.height;
  // Saved edge insets: left=10, right=10, top=40, bottom=220 for editor;
  // output bottom inset = 30, fixed height = 180 (exact 10 px splitter gap).
  const double resized_editor_h = actual_ch - 40.0 - 220.0;
  const double resized_editor_y =
      [content1 isFlipped] ? 40.0 : (actual_ch - 40.0 - resized_editor_h);
  const double resized_output_y =
      [content1 isFlipped] ? (actual_ch - 30.0 - 180.0) : 30.0;
  CHECK(approx_eq(editorView1.frame.size.width, actual_cw - 20.0));
  CHECK(approx_eq(editorView1.frame.size.height, resized_editor_h));
  CHECK(approx_eq(editorView1.frame.origin.y, resized_editor_y));
  CHECK(approx_eq(outputView1.frame.origin.y, resized_output_y));
  CHECK(approx_eq(outputView1.frame.size.height, 180.0));
  CHECK(approx_eq(editorView1.frame.size.width, outputView1.frame.size.width));
  if ([content1 isFlipped]) {
    CHECK(approx_eq(NSMinY(outputView1.frame) - NSMaxY(editorView1.frame), 10.0));
  } else {
    CHECK(approx_eq(NSMinY(editorView1.frame) - NSMaxY(outputView1.frame), 10.0));
  }

  // Trigger live resize via NSWindow setContentSize: (shrink)
  [win1 setContentSize:NSMakeSize(900.0, 500.0)];
  const CGFloat shrunk_cw = content1.bounds.size.width;
  const CGFloat shrunk_ch = content1.bounds.size.height;
  const double shrunk_editor_h = shrunk_ch - 40.0 - 220.0;
  CHECK(approx_eq(editorView1.frame.size.width, shrunk_cw - 20.0));
  CHECK(approx_eq(editorView1.frame.size.height, shrunk_editor_h));
  CHECK(approx_eq(outputView1.frame.size.height, 180.0));
  if ([content1 isFlipped]) {
    CHECK(approx_eq(NSMinY(outputView1.frame) - NSMaxY(editorView1.frame), 10.0));
  } else {
    CHECK(approx_eq(NSMinY(editorView1.frame) - NSMaxY(outputView1.frame), 10.0));
  }

  // 6. Focus switching + SCITE_EV_FOCUS_CHANGED events
  CHECK(scite_host_focus_pane(host1, SCITE_PANE_NONE) == SCITE_ERR_INVALID_ARG);
  CHECK(scite_host_focus_pane(host1, SCITE_PANE_EDITOR) == SCITE_OK);
  CHECK(win1.firstResponder == [editorView1 content]);
  CHECK(log1.last_focused_pane == SCITE_PANE_EDITOR);
  const int focus_before_output = log1.focus_changed_count;
  CHECK(scite_host_focus_pane(host1, SCITE_PANE_OUTPUT) == SCITE_OK);
  CHECK(win1.firstResponder == [outputView1 content]);
  CHECK(log1.focus_changed_count > focus_before_output);
  CHECK(log1.last_focused_pane == SCITE_PANE_OUTPUT);
  CHECK(scite_host_focus_pane(host1, SCITE_PANE_EDITOR) == SCITE_OK);
  CHECK(win1.firstResponder == [editorView1 content]);
  CHECK(log1.last_focused_pane == SCITE_PANE_EDITOR);

  // 7. Open / edit / save + Lexilla syntax styling on real Cocoa ScintillaView
  const fs::path src_file = temp_dir / "sample.cpp";
  const std::string initial_code =
      "#include <cstdio>\nint main() { return 42; }\n";
  write_file(src_file, initial_code);

  CHECK(scite_host_open_path(host1, src_file.c_str()) == SCITE_OK);
  CHECK(get_sci_text(host1, SCITE_PANE_EDITOR) == initial_code);

  // Confirm Lexilla C++ lexer is active and produced non-zero styles.
  CHECK(scite_host_set_language(host1, "cpp") == SCITE_OK);
  const intptr_t doc_len = send_sci(host1, SCITE_PANE_EDITOR, SCI_GETLENGTH);
  send_sci(host1, SCITE_PANE_EDITOR, SCI_COLOURISE, 0, doc_len);
  bool saw_nonzero_style = false;
  for (intptr_t i = 0; i < doc_len; ++i) {
    if (send_sci(host1, SCITE_PANE_EDITOR, SCI_GETSTYLEAT,
                 static_cast<uintptr_t>(i)) != 0) {
      saw_nonzero_style = true;
      break;
    }
  }
  CHECK(saw_nonzero_style);

  // Confirm host2 buffer is completely isolated from host1.
  CHECK(get_sci_text(host2, SCITE_PANE_EDITOR).empty());

  // Edit and save through C ABI; verify dirty notifications via ScintillaView
  const std::string suffix = "// edited via macOS ScintillaView\n";
  send_sci(host1, SCITE_PANE_EDITOR, SCI_APPENDTEXT, suffix.size(),
           reinterpret_cast<intptr_t>(suffix.c_str()));
  CHECK(log1.last_dirty == true);
  CHECK(scite_host_save(host1) == SCITE_OK);
  CHECK(log1.last_dirty == false);
  CHECK(read_file(src_file) == initial_code + suffix);

  // Also test output pane accepts text independently
  const std::string out_msg = "build ok\n";
  send_sci(host1, SCITE_PANE_OUTPUT, SCI_APPENDTEXT, out_msg.size(),
           reinterpret_cast<intptr_t>(out_msg.c_str()));
  CHECK(get_sci_text(host1, SCITE_PANE_OUTPUT) == out_msg);

  // 7b. Run a real POSIX JobQueue command and verify GCD marshaling into wOutput
  CHECK(scite_host_run_tool_index(host1, 0) == SCITE_OK);
  NSDate *jobDeadline = [NSDate dateWithTimeIntervalSinceNow:5.0];
  while (log1.job_finished_count < 1 &&
         [jobDeadline timeIntervalSinceNow] > 0) {
    [[NSRunLoop mainRunLoop]
           runMode:NSDefaultRunLoopMode
        beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
  }
  CHECK(log1.job_started_count >= 1);
  CHECK(log1.job_finished_count >= 1);
  CHECK(!log1.job_running);
  const std::string job_out = get_sci_text(host1, SCITE_PANE_OUTPUT);
  CHECK(job_out.find("macos-gcd-line:7: error: boom") != std::string::npos);
  CHECK(job_out.find(">Exit code: 0") != std::string::npos);

  // 7c. Run Find-in-Files on background Worker and verify GCD marshaling into
  //     errorlist-styled wOutput + F4 navigation.
  const fs::path grep_dir = temp_dir / "grep_tree";
  fs::create_directories(grep_dir / "sub");
  const fs::path grep_file = grep_dir / "sub" / "hit.cpp";
  write_file(grep_file,
             "int first = 1;\n"
             "int macos_grep_needle = 2;\n");
  const int fif_finished_before = log1.job_finished_count;
  const std::string grep_dir_str = grep_dir.string();
  SciteFindInFilesParams fif_params{"macos_grep_needle", grep_dir_str.c_str(),
                                    "*.cpp", true, true, true};
  CHECK(scite_host_find_in_files(host1, &fif_params) == SCITE_OK);
  NSDate *fifDeadline = [NSDate dateWithTimeIntervalSinceNow:5.0];
  while (log1.job_finished_count <= fif_finished_before &&
         [fifDeadline timeIntervalSinceNow] > 0) {
    [[NSRunLoop mainRunLoop]
           runMode:NSDefaultRunLoopMode
        beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
  }
  CHECK(log1.job_finished_count > fif_finished_before);
  CHECK(!log1.job_running);
  const std::string fif_out = get_sci_text(host1, SCITE_PANE_OUTPUT);
  CHECK(fif_out.find("hit.cpp:2:int macos_grep_needle = 2;") != std::string::npos);
  CHECK(fif_out.find("Found 1 match") != std::string::npos);

  const intptr_t out_lex_len =
      send_sci(host1, SCITE_PANE_OUTPUT, SCI_GETLEXERLANGUAGE, 0, 0);
  std::string out_lexer(static_cast<size_t>(out_lex_len) + 1, '\0');
  send_sci(host1, SCITE_PANE_OUTPUT, SCI_GETLEXERLANGUAGE, 0,
           reinterpret_cast<intptr_t>(out_lexer.data()));
  out_lexer.resize(std::strlen(out_lexer.c_str()));
  CHECK(out_lexer == "errorlist");

  constexpr int32_t kIdmNextMsg = 306;
  CHECK(scite_host_execute_command_id(host1, kIdmNextMsg) == SCITE_OK);
  CHECK(fs::path(log1.last_file_path).filename() == "hit.cpp");
  const intptr_t jumped_pos =
      send_sci(host1, SCITE_PANE_EDITOR, SCI_GETCURRENTPOS);
  const intptr_t jumped_line =
      send_sci(host1, SCITE_PANE_EDITOR, SCI_LINEFROMPOSITION,
               static_cast<uintptr_t>(jumped_pos));
  CHECK(jumped_line == 1);

  // Verify cooperative stop_execute on Find-in-Files works before teardown.
  const fs::path big_grep_dir = temp_dir / "big_grep";
  const std::string big_line(1024, 'a');
  std::string big_payload;
  for (int l = 0; l < 40; ++l) {
    big_payload.append(big_line);
    big_payload.push_back('\n');
  }
  big_payload.append("teardown_needle\n");
  for (int i = 0; i < 80; ++i) {
    fs::create_directories(big_grep_dir / ("d" + std::to_string(i / 10)));
    write_file(big_grep_dir / ("d" + std::to_string(i / 10)) /
                   ("f" + std::to_string(i) + ".txt"),
               big_payload);
  }
  const std::string big_grep_str = big_grep_dir.string();
  SciteFindInFilesParams big_params{"teardown_needle", big_grep_str.c_str(),
                                    "*.txt", false, false, true};
  CHECK(scite_host_find_in_files(host1, &big_params) == SCITE_OK);
  CHECK(scite_host_stop_execute(host1) == SCITE_OK);

  // 8. Detach / reattach / resize after detach (must not crash or notify!)
  CHECK(scite_host_detach(host1) == SCITE_OK);
  CHECK(collect_scintilla_views(content1).empty());
  // Triggering frame-change after detach must be completely safe.
  [win1 setContentSize:NSMakeSize(900.0, 650.0)];
  // Idempotent double detach
  CHECK(scite_host_detach(host1) == SCITE_OK);

  // Reattach to win1 with a sibling dummy webview and verify z-order above it
  NSView *fakeWebView = [[NSView alloc] initWithFrame:content1.bounds];
  [content1 addSubview:fakeWebView];
  ScitePlatformWindow pw1_web{};
  pw1_web.kind = SCITE_PLATFORM_MACOS;
  pw1_web.handle.macos.ns_window = (__bridge void *)win1;
  pw1_web.handle.macos.wk_webview = (__bridge void *)fakeWebView;
  CHECK(scite_host_attach(host1, &pw1_web) == SCITE_OK);
  auto reattached = collect_scintilla_views(content1);
  CHECK(reattached.size() == 2);
  CHECK(reattached[0].clipsToBounds == YES && reattached[1].clipsToBounds == YES);
  NSUInteger webIdx = [content1.subviews indexOfObject:fakeWebView];
  NSUInteger edIdx = [content1.subviews indexOfObject:reattached[0]];
  NSUInteger outIdx = [content1.subviews indexOfObject:reattached[1]];
  CHECK(webIdx != NSNotFound && edIdx > webIdx && outIdx > webIdx);

  // Verify flipped contentView skips Y-flip inversion
  NSWindow *flippedWin = create_offscreen_window(800.0, 600.0);
  SciteFlippedTestView *flippedContent =
      [[SciteFlippedTestView alloc] initWithFrame:NSMakeRect(0, 0, 800, 600)];
  [flippedWin setContentView:flippedContent];
  ScitePlatformWindow pwFlip{};
  pwFlip.kind = SCITE_PLATFORM_MACOS;
  pwFlip.handle.macos.ns_window = (__bridge void *)flippedWin;
  CHECK(scite_host_attach(host1, &pwFlip) == SCITE_OK);
  SciteRect flip_rect{12.0, 44.0, 776.0, 500.0, 800.0, 600.0};
  CHECK(scite_host_set_pane_rect(host1, SCITE_PANE_EDITOR, &flip_rect, true) ==
        SCITE_OK);
  auto flippedViews = collect_scintilla_views(flippedContent);
  CHECK(flippedViews.size() == 2);
  CHECK(approx_eq(flippedViews[0].frame.origin.x, 12.0));
  CHECK(approx_eq(flippedViews[0].frame.origin.y, 44.0));
  CHECK(approx_eq(flippedViews[0].frame.size.width, 776.0));
  CHECK(approx_eq(flippedViews[0].frame.size.height, 500.0));
  CHECK(scite_host_detach(host1) == SCITE_OK);
  [flippedWin close];

  // Reattach back to win1 briefly to verify teardown while attached
  CHECK(scite_host_attach(host1, &pw1) == SCITE_OK);

  // Destroy host2 while attached AND while a Find-in-Files worker is active
  // (must cancel+join worker and detach observers cleanly before teardown).
  CHECK(scite_host_find_in_files(host2, &big_params) == SCITE_OK);
  scite_host_destroy(host2);
  host2 = nullptr;
  CHECK(collect_scintilla_views(content2).empty());
  [win2 setContentSize:NSMakeSize(700.0, 500.0)];
  [[NSRunLoop mainRunLoop]
         runMode:NSDefaultRunLoopMode
      beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.05]];

  // Destroy host1 mid-job and pump the main run loop to confirm zero UAF on
  // any in-flight GCD callback after destruction.
  CHECK(scite_host_run_tool_index(host1, 1) == SCITE_OK);
  usleep(40000);
  scite_host_destroy(host1);
  host1 = nullptr;
  CHECK(collect_scintilla_views(content1).empty());
  [[NSRunLoop mainRunLoop]
         runMode:NSDefaultRunLoopMode
      beforeDate:[NSDate dateWithTimeIntervalSinceNow:0.1]];

  // Clean up windows & temp files
  [win1 close];
  [win2 close];
  fs::remove_all(temp_dir);

  std::printf("macos_host_smoke: ALL CHECKS PASSED\n");
  return 0;
}

} // namespace

int main(int argc, char **argv) {
  @autoreleasepool {
    if (argc < 2) {
      std::fprintf(stderr, "Usage: %s <scite_src_props_dir>\n", argv[0]);
      return 2;
    }
    return run_tests(argv[1]);
  }
}
