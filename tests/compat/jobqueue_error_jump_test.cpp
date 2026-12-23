// Internal verification of errorlist F4/Shift+F4 (GoMessage) navigation
// after a real POSIX JobQueue command emits compiler diagnostics.
// (Runs separately from compat_driver so compat_driver stays strictly C ABI
// without conflicting with Ticket #17's scite_host_execute_command_id work.)

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

#include "scite_host.h"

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

struct JobEvents {
  std::vector<std::pair<bool, std::string>> states;
  bool finished = false;
  static void cb(const SciteEvent *ev, void *ctx) {
    auto *self = static_cast<JobEvents *>(ctx);
    if (ev->kind == SCITE_EV_JOB_STATE_CHANGED) {
      self->states.emplace_back(
          ev->data.job_state.running,
          ev->data.job_state.command_label ? ev->data.job_state.command_label
                                           : "");
      if (!ev->data.job_state.running) {
        self->finished = true;
      }
    }
  }
};

void write_file(const fs::path &p, const std::string &content) {
  fs::create_directories(p.parent_path());
  std::ofstream out(p, std::ios::binary | std::ios::trunc);
  out << content;
}

} // namespace

int main(int argc, char **argv) {
  if (argc < 2) {
    std::cerr << "Usage: " << argv[0] << " <scite_src_props_dir>\n";
    return 2;
  }
  const char *scite_props_dir = argv[1];

  static std::atomic<uint64_t> temp_counter{0};
  const fs::path tmp =
      fs::temp_directory_path() /
      ("scitepp-errjump-" + std::to_string(static_cast<long>(::getpid())) +
       "-" + std::to_string(++temp_counter));
  fs::remove_all(tmp);
  fs::create_directories(tmp);

  const fs::path src = tmp / "sample.cpp";
  std::ostringstream body;
  for (int i = 1; i <= 25; ++i) {
    body << "int line_" << i << " = " << i << ";\n";
  }
  write_file(src, body.str());

  const fs::path user_home = tmp / "user";
  write_file(user_home / "SciTEUser.properties",
             "command.name.0.*=Emit Errors\n"
             "command.0.*=sh -c \"printf 'sample.cpp:12: error: boom\\nsample.cpp:20: warning: warn\\n'\"\n"
             "command.subsystem.0.*=0\n"
             "command.save.before.0.*=2\n");

  JobEvents events;
  SciteHostConfig cfg{};
  cfg.abi_version = SCITE_HOST_ABI_VERSION;
  cfg.struct_size = sizeof(SciteHostConfig);
  cfg.default_home_utf8 = scite_props_dir;
  cfg.user_home_utf8 = user_home.c_str();
  cfg.on_event = &JobEvents::cb;
  cfg.user_data = &events;

  SciteHost *host = nullptr;
  CHECK(scite_host_create(&cfg, &host) == SCITE_OK);
  CHECK(scite_host_open_path(host, src.c_str()) == SCITE_OK);

  CHECK(scite_host_run_tool_index(host, 0) == SCITE_OK);

  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(5);
  while (!events.finished && std::chrono::steady_clock::now() < deadline) {
    host->impl->backend().drain_main_thread_tasks(10);
  }
  CHECK(events.finished);
  CHECK(events.states.size() >= 2);
  if (events.states.size() >= 2) {
    CHECK(events.states.front().first == true);
    CHECK(events.states.back().first == false);
  }

  // Trigger F4 (GoMessage(1)) -> should jump to 1-based line 12 (0-based 11)
  host->impl->go_message(1);
  intptr_t pos = 0;
  CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, SCI_GETCURRENTPOS, 0,
                                0, &pos) == SCITE_OK);
  intptr_t line = 0;
  CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, SCI_LINEFROMPOSITION,
                                static_cast<uintptr_t>(pos), 0,
                                &line) == SCITE_OK);
  CHECK(line == 11);

  // Second F4 -> jumps to 1-based line 20 (0-based 19)
  host->impl->go_message(1);
  CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, SCI_GETCURRENTPOS, 0,
                                0, &pos) == SCITE_OK);
  CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, SCI_LINEFROMPOSITION,
                                static_cast<uintptr_t>(pos), 0,
                                &line) == SCITE_OK);
  CHECK(line == 19);

  // Shift+F4 (GoMessage(-1)) -> jumps back to 1-based line 12 (0-based 11)
  host->impl->go_message(-1);
  CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, SCI_GETCURRENTPOS, 0,
                                0, &pos) == SCITE_OK);
  CHECK(scite_host_send_message(host, SCITE_PANE_EDITOR, SCI_LINEFROMPOSITION,
                                static_cast<uintptr_t>(pos), 0,
                                &line) == SCITE_OK);
  CHECK(line == 11);

  scite_host_destroy(host);
  fs::remove_all(tmp);

  if (g_failures > 0) {
    std::cerr << g_failures << " check(s) failed\n";
    return 1;
  }
  std::cout << "jobqueue_error_jump: ALL CHECKS PASSED\n";
  return 0;
}
