#ifndef SCITE_COMMON_POSIX_JOB_RUNNER_H
#define SCITE_COMMON_POSIX_JOB_RUNNER_H

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

#include <sys/types.h>

namespace scite_host {

/**
 * Specification for a command executed by PosixJobRunner.
 * Per EXC-001, commands run through `/bin/sh -c <command>` inside a dedicated
 * process group so cancellation kills the full child/grandchild subtree.
 */
struct JobSpec {
  std::string command;
  std::string working_dir;
  std::string stdin_data;
  bool merge_stderr = true;
};

struct JobExitInfo {
  int exit_code = -1;
  int term_signal = 0;
  bool exited = false;
  bool signaled = false;
  bool cancelled = false;
  bool spawn_failed = false;
  int spawn_errno = 0;
  double duration_sec = 0.0;
  pid_t child_pid = -1;
};

struct JobCallbacks {
  // Invoked from the background reader thread; callers marshal to the UI thread.
  std::function<void(std::string chunk)> on_output;
  std::function<void(const JobExitInfo &info)> on_exit;
};

/**
 * Pure C++20 + POSIX subprocess runner (zero AppKit/Win32/GTK dependencies).
 *
 * Guarantees:
 * - Separate process group (pgid == pid) via posix_spawnattr_setpgroup.
 * - FD_CLOEXEC on parent pipe ends; child closes unused pipe ends.
 * - stdin redirected from /dev/null when stdin_data is empty.
 * - Coalesced pipe draining on a background reader thread (~32 KB / ~24 ms).
 * - Bounded cancellation: SIGTERM -> grace -> SIGKILL to -pgid (only if pgid > 0).
 * - Single-owner waitpid reaping (zero zombies, zero PID-reuse signals).
 * - Clean reader-thread join before stop() or destructor returns (zero UAF).
 */
class PosixJobRunner {
public:
  static constexpr size_t kCoalesceMaxBytes = 32 * 1024;
  static constexpr int kCoalesceMaxMs = 24;
  static constexpr int kStopGraceMs = 500;

  PosixJobRunner() = default;
  ~PosixJobRunner();

  PosixJobRunner(const PosixJobRunner &) = delete;
  PosixJobRunner &operator=(const PosixJobRunner &) = delete;

  bool start(const JobSpec &spec, JobCallbacks callbacks,
             std::string *out_error = nullptr);

  void stop(int grace_ms = kStopGraceMs) noexcept;

  bool is_running() const noexcept {
    return running_.load(std::memory_order_acquire);
  }

  pid_t current_pid() const noexcept {
    return pid_.load(std::memory_order_acquire);
  }

  pid_t last_pid() const noexcept {
    return last_pid_.load(std::memory_order_acquire);
  }

private:
  void reader_loop(int read_fd, int stdin_write_fd, pid_t pid,
                   std::string stdin_data, JobCallbacks callbacks,
                   std::chrono::steady_clock::time_point start_time);
  void signal_process_group_locked(pid_t pid, int sig) noexcept;

  std::mutex state_mutex_;
  std::condition_variable done_cv_;
  std::thread reader_thread_;
  bool reaped_ = true;
  std::atomic<bool> running_{false};
  std::atomic<bool> cancel_requested_{false};
  std::atomic<pid_t> pid_{-1};
  std::atomic<pid_t> last_pid_{-1};
};

} // namespace scite_host

#endif
