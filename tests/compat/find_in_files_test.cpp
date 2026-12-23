// Headless Compatibility Suite test for cancellable Find-in-Files worker (#25).
// Exercises scite_host_find_in_files strictly through the C ABI (plus the
// errorlist F4/Shift+F4 navigation via IDM_NEXTMSG / IDM_PREVMSG).

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "Scintilla.h"
#include "SciTE.h"
#include "editor_api.h"

namespace fs = std::filesystem;

namespace {

int g_failures = 0;

void check_impl(bool cond, const char *expr, int line) {
  if (!cond) {
    std::cerr << "FAIL line " << line << ": " << expr << "\n";
    ++g_failures;
  }
}

#define CHECK(expr) check_impl((expr), #expr, __LINE__)

struct EventRecorder {
  std::vector<std::pair<bool, std::string>> job_states;
  std::string active_file_path;
  int finish_count = 0;
  int start_count = 0;

  void reset_jobs() {
    job_states.clear();
    finish_count = 0;
    start_count = 0;
  }

  static void cb(const SciteEvent *ev, void *ctx) {
    auto *self = static_cast<EventRecorder *>(ctx);
    if (!ev || !self) {
      return;
    }
    if (ev->kind == SCITE_EV_JOB_STATE_CHANGED) {
      self->job_states.emplace_back(
          ev->data.job_state.running,
          ev->data.job_state.command_label ? ev->data.job_state.command_label
                                           : "");
      if (ev->data.job_state.running) {
        ++self->start_count;
      } else {
        ++self->finish_count;
      }
    } else if (ev->kind == SCITE_EV_ACTIVE_BUFFER_CHANGED) {
      self->active_file_path = ev->data.active_buffer.file_path
                                   ? ev->data.active_buffer.file_path
                                   : "";
    }
  }
};

void write_file(const fs::path &p, const std::string &content) {
  fs::create_directories(p.parent_path());
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out.write(content.data(), static_cast<std::streamsize>(content.size()));
}

intptr_t send_sci(SciteHost *host, ScitePane pane, uint32_t msg,
                  uintptr_t wparam = 0, intptr_t lparam = 0) {
  intptr_t res = 0;
  const SciteStatus st =
      scite_host_send_message(host, pane, msg, wparam, lparam, &res);
  CHECK(st == SCITE_OK);
  return res;
}

std::string get_pane_text(SciteHost *host, ScitePane pane) {
  const intptr_t len = send_sci(host, pane, SCI_GETLENGTH);
  std::string buf(static_cast<size_t>(len) + 1, '\0');
  send_sci(host, pane, SCI_GETTEXT, static_cast<uintptr_t>(buf.size()),
           reinterpret_cast<intptr_t>(buf.data()));
  buf.resize(static_cast<size_t>(len));
  return buf;
}

void pump_until_finished(SciteHost *host, EventRecorder &rec,
                         int expected_finishes, int timeout_ms = 5000) {
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  while (rec.finish_count < expected_finishes &&
         std::chrono::steady_clock::now() < deadline) {
    // Calling a lightweight C ABI function drains queued main-thread tasks on
    // headless backend without exposing internal headers.
    intptr_t dummy = 0;
    scite_host_send_message(host, SCITE_PANE_OUTPUT, SCI_GETLENGTH, 0, 0,
                            &dummy);
    if (rec.finish_count >= expected_finishes) {
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
}

SciteHost *create_host(const char *default_home, const fs::path &user_home,
                       EventRecorder &rec) {
  SciteHostConfig cfg{};
  cfg.abi_version = SCITE_HOST_ABI_VERSION;
  cfg.struct_size = sizeof(SciteHostConfig);
  cfg.default_home_utf8 = default_home;
  const std::string user_str = user_home.string();
  cfg.user_home_utf8 = user_str.c_str();
  cfg.on_event = &EventRecorder::cb;
  cfg.user_data = &rec;
  SciteHost *host = nullptr;
  CHECK(scite_host_create(&cfg, &host) == SCITE_OK);
  return host;
}

size_t count_occurrences(const std::string &haystack,
                         const std::string &needle) {
  size_t count = 0;
  size_t pos = 0;
  while ((pos = haystack.find(needle, pos)) != std::string::npos) {
    ++count;
    pos += needle.size();
  }
  return count;
}

} // namespace

int main(int argc, char **argv) {
  if (argc < 2) {
    std::cerr << "Usage: " << argv[0] << " <scite_src_props_dir>\n";
    return 2;
  }
  const char *scite_props_dir = argv[1];

  const fs::path tmp =
      fs::temp_directory_path() /
      ("scitepp-fif-" +
       std::to_string(
           std::chrono::steady_clock::now().time_since_epoch().count()));
  fs::remove_all(tmp);

  const fs::path tree = tmp / "tree";
  const fs::path user_home = tmp / "user";
  fs::create_directories(tree);
  fs::create_directories(user_home);

  // Build fixture directory tree:
  //   alpha.cpp      -> line 2: needle (lower), line 4: NEEDLE (upper), line 6: superneedle
  //   beta.h         -> line 1: needle_header, line 3: needle
  //   gamma.py       -> line 1: needle in python
  //   skip.bak       -> excluded by find.exclude
  //   binary.dat     -> contains NUL byte, skipped unless find.in.binary=1
  //   sub/deep.cpp   -> line 2: needle in sub
  //   ignored_dir/x.cpp -> excluded by find.exclude
  //   .hidden/secret.cpp -> skipped unless find.in.dot=1
  const fs::path alpha = tree / "alpha.cpp";
  write_file(alpha,
             "int a = 0;\n"
             "int needle = 1;\n"
             "int b = 2;\n"
             "int NEEDLE = 3;\n"
             "int c = 4;\n"
             "int superneedle = 5;\n");

  const fs::path beta = tree / "beta.h";
  write_file(beta,
             "// needle_header\n"
             "struct S {};\n"
             "// standalone needle here\n");

  const fs::path gamma = tree / "gamma.py";
  write_file(gamma, "# needle in python\n");

  write_file(tree / "skip.bak", "needle in backup file\n");

  std::string bin_content("needle");
  bin_content.push_back('\0');
  bin_content.append("after nul\n");
  write_file(tree / "binary.dat", bin_content);

  const fs::path deep = tree / "sub" / "deep.cpp";
  write_file(deep,
             "// header\n"
             "const char *s = \"needle in sub\";\n");

  write_file(tree / "ignored_dir" / "x.cpp", "needle in ignored dir\n");
  write_file(tree / ".hidden" / "secret.cpp", "needle in dot dir\n");

  write_file(user_home / "SciTEUser.properties",
             "find.exclude=*.bak ignored_dir\n");

  EventRecorder rec;
  SciteHost *host = create_host(scite_props_dir, user_home, rec);
  const std::string tree_str = tree.string();

  // 1. Invalid argument & I/O validation
  CHECK(scite_host_find_in_files(host, nullptr) == SCITE_ERR_INVALID_ARG);
  {
    SciteFindInFilesParams p{"", tree_str.c_str(), "*.cpp", false, false, true};
    CHECK(scite_host_find_in_files(host, &p) == SCITE_ERR_INVALID_ARG);
  }
  {
    SciteFindInFilesParams p{"needle", "", "*.cpp", false, false, true};
    CHECK(scite_host_find_in_files(host, &p) == SCITE_ERR_INVALID_ARG);
  }
  {
    const fs::path missing = tmp / "does-not-exist";
    const std::string missing_str = missing.string();
    SciteFindInFilesParams p{"needle", missing_str.c_str(), "", false, false,
                             true};
    CHECK(scite_host_find_in_files(host, &p) == SCITE_ERR_IO);
  }
  {
    const std::string alpha_str = alpha.string();
    SciteFindInFilesParams p{"needle", alpha_str.c_str(), "", false, false,
                             true};
    CHECK(scite_host_find_in_files(host, &p) == SCITE_ERR_IO);
  }

  // 2. Basic recursive search with semicolon-separated file filter + exclusions
  rec.reset_jobs();
  {
    SciteFindInFilesParams p{"needle", tree_str.c_str(), "*.cpp;*.h", false,
                             false, true};
    CHECK(scite_host_find_in_files(host, &p) == SCITE_OK);
  }
  pump_until_finished(host, rec, 1);
  CHECK(rec.start_count == 1);
  CHECK(rec.finish_count == 1);
  CHECK(!rec.job_states.empty());
  if (!rec.job_states.empty()) {
    CHECK(rec.job_states.front().first == true);
    CHECK(rec.job_states.back().first == false);
  }

  std::string out = get_pane_text(host, SCITE_PANE_OUTPUT);
  CHECK(out.find("alpha.cpp:2:int needle = 1;") != std::string::npos);
  CHECK(out.find("alpha.cpp:4:int NEEDLE = 3;") != std::string::npos);
  CHECK(out.find("alpha.cpp:6:int superneedle = 5;") != std::string::npos);
  CHECK(out.find("beta.h:1:// needle_header") != std::string::npos);
  CHECK(out.find("beta.h:3:// standalone needle here") != std::string::npos);
  CHECK(out.find("deep.cpp:2:const char *s = \"needle in sub\";") !=
        std::string::npos);
  CHECK(out.find("gamma.py") == std::string::npos);
  CHECK(out.find("skip.bak") == std::string::npos);
  CHECK(out.find("ignored_dir") == std::string::npos);
  CHECK(out.find(".hidden") == std::string::npos);
  CHECK(out.find("binary.dat") == std::string::npos);
  CHECK(out.find("Found 6 matches") != std::string::npos);
  CHECK(out.find("Time:") != std::string::npos);

  // Check errorlist lexer styling & F4 / Shift+F4 jump navigation
  intptr_t style_len = send_sci(host, SCITE_PANE_OUTPUT, SCI_GETLENGTH);
  bool saw_nonzero_style = false;
  for (intptr_t i = 0; i < style_len; ++i) {
    if (send_sci(host, SCITE_PANE_OUTPUT, SCI_GETSTYLEAT,
                 static_cast<uintptr_t>(i)) != 0) {
      saw_nonzero_style = true;
      break;
    }
  }
  CHECK(saw_nonzero_style);

  // First F4 -> jumps to alpha.cpp line 2 (0-based line 1)
  CHECK(scite_host_execute_command_id(host, IDM_NEXTMSG) == SCITE_OK);
  intptr_t cur_pos = send_sci(host, SCITE_PANE_EDITOR, SCI_GETCURRENTPOS);
  intptr_t cur_line = send_sci(host, SCITE_PANE_EDITOR, SCI_LINEFROMPOSITION,
                               static_cast<uintptr_t>(cur_pos));
  CHECK(rec.active_file_path.find("alpha.cpp") != std::string::npos);
  CHECK(cur_line == 1);

  // Second F4 -> jumps to alpha.cpp line 4 (0-based line 3)
  CHECK(scite_host_execute_command_id(host, IDM_NEXTMSG) == SCITE_OK);
  cur_pos = send_sci(host, SCITE_PANE_EDITOR, SCI_GETCURRENTPOS);
  cur_line = send_sci(host, SCITE_PANE_EDITOR, SCI_LINEFROMPOSITION,
                      static_cast<uintptr_t>(cur_pos));
  CHECK(cur_line == 3);

  // Shift+F4 -> jumps back to alpha.cpp line 2 (0-based line 1)
  CHECK(scite_host_execute_command_id(host, IDM_PREVMSG) == SCITE_OK);
  cur_pos = send_sci(host, SCITE_PANE_EDITOR, SCI_GETCURRENTPOS);
  cur_line = send_sci(host, SCITE_PANE_EDITOR, SCI_LINEFROMPOSITION,
                      static_cast<uintptr_t>(cur_pos));
  CHECK(cur_line == 1);

  // 3. match_case = true, whole_word = true, recurse_subdirs = false
  rec.reset_jobs();
  {
    SciteFindInFilesParams p{"needle", tree_str.c_str(), "*.cpp;*.h", true,
                             true, false};
    CHECK(scite_host_find_in_files(host, &p) == SCITE_OK);
  }
  pump_until_finished(host, rec, 1);
  CHECK(rec.finish_count == 1);
  out = get_pane_text(host, SCITE_PANE_OUTPUT);
  CHECK(out.find("alpha.cpp:2:int needle = 1;") != std::string::npos);
  CHECK(out.find("beta.h:3:// standalone needle here") != std::string::npos);
  CHECK(out.find("NEEDLE") == std::string::npos);
  CHECK(out.find("superneedle") == std::string::npos);
  CHECK(out.find("needle_header") == std::string::npos);
  CHECK(out.find("deep.cpp") == std::string::npos);
  CHECK(out.find("Found 2 matches") != std::string::npos);

  // 4. Empty filter matches all non-excluded text files (including gamma.py),
  //    still excludes skip.bak, ignored_dir, .hidden, binary.dat
  rec.reset_jobs();
  {
    SciteFindInFilesParams p{"needle", tree_str.c_str(), nullptr, false, false,
                             true};
    CHECK(scite_host_find_in_files(host, &p) == SCITE_OK);
  }
  pump_until_finished(host, rec, 1);
  CHECK(rec.finish_count == 1);
  out = get_pane_text(host, SCITE_PANE_OUTPUT);
  CHECK(out.find("gamma.py:1:# needle in python") != std::string::npos);
  CHECK(out.find("skip.bak") == std::string::npos);
  CHECK(out.find("ignored_dir") == std::string::npos);
  CHECK(out.find(".hidden") == std::string::npos);
  CHECK(out.find("binary.dat") == std::string::npos);
  CHECK(out.find("Found 7 matches") != std::string::npos);

  // 5. Upstream find.in.dot=1 and find.in.binary=1 properties honored
  write_file(user_home / "SciTEUser.properties",
             "find.exclude=*.bak ignored_dir\n"
             "find.in.dot=1\n"
             "find.in.binary=1\n");
  CHECK(scite_host_reload_properties(host) == SCITE_OK);
  rec.reset_jobs();
  {
    SciteFindInFilesParams p{"needle", tree_str.c_str(), "", false, false,
                             true};
    CHECK(scite_host_find_in_files(host, &p) == SCITE_OK);
  }
  pump_until_finished(host, rec, 1);
  CHECK(rec.finish_count == 1);
  out = get_pane_text(host, SCITE_PANE_OUTPUT);
  CHECK(out.find("secret.cpp:1:needle in dot dir") != std::string::npos);
  CHECK(out.find("binary.dat:1:") != std::string::npos);
  CHECK(out.find("skip.bak") == std::string::npos);
  CHECK(out.find("ignored_dir") == std::string::npos);

  // Even when find.in.dot=1, recurse_subdirs=false MUST NOT recurse
  rec.reset_jobs();
  {
    SciteFindInFilesParams p{"needle", tree_str.c_str(), "*.cpp", false, false,
                             false};
    CHECK(scite_host_find_in_files(host, &p) == SCITE_OK);
  }
  pump_until_finished(host, rec, 1);
  CHECK(rec.finish_count == 1);
  out = get_pane_text(host, SCITE_PANE_OUTPUT);
  CHECK(out.find("secret.cpp") == std::string::npos);
  CHECK(out.find("deep.cpp") == std::string::npos);
  CHECK(out.find("alpha.cpp:2:") != std::string::npos);

  // 6. Zero matches -> "No matches found" + elapsed time
  rec.reset_jobs();
  {
    SciteFindInFilesParams p{"definitely_not_present_xyz_9876",
                             tree_str.c_str(), "*.cpp;*.h", true, true, true};
    CHECK(scite_host_find_in_files(host, &p) == SCITE_OK);
  }
  pump_until_finished(host, rec, 1);
  CHECK(rec.start_count == 1);
  CHECK(rec.finish_count == 1);
  out = get_pane_text(host, SCITE_PANE_OUTPUT);
  CHECK(out.find("No matches found") != std::string::npos);
  CHECK(out.find("Time:") != std::string::npos);

  // 7. Build a larger directory tree for cooperative cancellation & teardown
  const fs::path big = tmp / "big";
  const std::string filler(2000, 'x');
  std::ostringstream big_body;
  for (int l = 0; l < 60; ++l) {
    big_body << "line " << l << " " << filler << "\n";
  }
  big_body << "hit_token here\n";
  const std::string big_text = big_body.str();
  for (int d = 0; d < 20; ++d) {
    for (int f = 0; f < 25; ++f) {
      write_file(big / ("dir_" + std::to_string(d)) /
                     ("file_" + std::to_string(f) + ".txt"),
                 big_text);
    }
  }
  const std::string big_str = big.string();

  rec.reset_jobs();
  {
    SciteFindInFilesParams p{"hit_token", big_str.c_str(), "*.txt", false,
                             false, true};
    CHECK(scite_host_find_in_files(host, &p) == SCITE_OK);
  }
  // Concurrent search while running must be rejected (if still active).
  {
    SciteFindInFilesParams p{"hit_token", big_str.c_str(), "*.txt", false,
                             false, true};
    const SciteStatus st2 = scite_host_find_in_files(host, &p);
    // Allow OK only if the first search already completed instantaneously.
    if (rec.finish_count == 0) {
      CHECK(st2 != SCITE_OK);
    }
  }
  const auto cancel_start = std::chrono::steady_clock::now();
  CHECK(scite_host_stop_execute(host) == SCITE_OK);
  const auto cancel_elapsed = std::chrono::steady_clock::now() - cancel_start;
  CHECK(cancel_elapsed < std::chrono::seconds(5));
  pump_until_finished(host, rec, 1);
  CHECK(rec.finish_count >= 1);
  CHECK(!rec.job_states.empty() && rec.job_states.back().first == false);
  CHECK(count_occurrences(get_pane_text(host, SCITE_PANE_OUTPUT),
                          "hit_token") <= 500);

  // Follow-up search after cancellation works cleanly
  rec.reset_jobs();
  {
    SciteFindInFilesParams p{"needle", tree_str.c_str(), "*.h", true, true,
                             false};
    CHECK(scite_host_find_in_files(host, &p) == SCITE_OK);
  }
  pump_until_finished(host, rec, 1);
  CHECK(rec.finish_count == 1);
  out = get_pane_text(host, SCITE_PANE_OUTPUT);
  CHECK(out.find("beta.h:3:// standalone needle here") != std::string::npos);
  CHECK(out.find("Found 1 match") != std::string::npos);

  // 8. Destroy host while a Find-in-Files worker is actively running
  {
    SciteFindInFilesParams p{"hit_token", big_str.c_str(), "*.txt", false,
                             false, true};
    CHECK(scite_host_find_in_files(host, &p) == SCITE_OK);
  }
  scite_host_destroy(host);
  host = nullptr;

  fs::remove_all(tmp);

  if (g_failures > 0) {
    std::cerr << g_failures << " check(s) failed\n";
    return 1;
  }
  std::cout << "find_in_files_test: ALL CHECKS PASSED\n";
  return 0;
}
