#include "posix_job_runner.h"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>

extern char **environ;

namespace scite_host {

namespace {

class UniqueFd {
public:
  explicit UniqueFd(int fd = -1) noexcept : fd_(fd) {}
  ~UniqueFd() { reset(); }

  UniqueFd(const UniqueFd &) = delete;
  UniqueFd &operator=(const UniqueFd &) = delete;

  UniqueFd(UniqueFd &&other) noexcept : fd_(other.release()) {}
  UniqueFd &operator=(UniqueFd &&other) noexcept {
    if (this != &other) {
      reset(other.release());
    }
    return *this;
  }

  int get() const noexcept { return fd_; }
  explicit operator bool() const noexcept { return fd_ >= 0; }

  int release() noexcept {
    const int fd = fd_;
    fd_ = -1;
    return fd;
  }

  void reset(int fd = -1) noexcept {
    if (fd_ >= 0) {
      ::close(fd_);
    }
    fd_ = fd;
  }

private:
  int fd_ = -1;
};

bool set_cloexec(int fd) noexcept {
  const int flags = ::fcntl(fd, F_GETFD);
  if (flags < 0) {
    return false;
  }
  return ::fcntl(fd, F_SETFD, flags | FD_CLOEXEC) == 0;
}

bool set_nonblock(int fd) noexcept {
  const int flags = ::fcntl(fd, F_GETFL);
  if (flags < 0) {
    return false;
  }
  return ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == 0;
}

bool make_cloexec_pipe(UniqueFd &read_end, UniqueFd &write_end) noexcept {
  int fds[2]{-1, -1};
  if (::pipe(fds) != 0) {
    return false;
  }
  UniqueFd r(fds[0]);
  UniqueFd w(fds[1]);
  if (!set_cloexec(r.get()) || !set_cloexec(w.get())) {
    return false;
  }
  read_end = std::move(r);
  write_end = std::move(w);
  return true;
}

class SpawnFileActionsGuard {
public:
  SpawnFileActionsGuard() noexcept {
    valid_ = (::posix_spawn_file_actions_init(&actions_) == 0);
  }
  ~SpawnFileActionsGuard() {
    if (valid_) {
      ::posix_spawn_file_actions_destroy(&actions_);
    }
  }
  SpawnFileActionsGuard(const SpawnFileActionsGuard &) = delete;
  SpawnFileActionsGuard &operator=(const SpawnFileActionsGuard &) = delete;

  bool valid() const noexcept { return valid_; }
  posix_spawn_file_actions_t *get() noexcept { return &actions_; }

private:
  posix_spawn_file_actions_t actions_{};
  bool valid_ = false;
};

class SpawnAttrGuard {
public:
  SpawnAttrGuard() noexcept { valid_ = (::posix_spawnattr_init(&attr_) == 0); }
  ~SpawnAttrGuard() {
    if (valid_) {
      ::posix_spawnattr_destroy(&attr_);
    }
  }
  SpawnAttrGuard(const SpawnAttrGuard &) = delete;
  SpawnAttrGuard &operator=(const SpawnAttrGuard &) = delete;

  bool valid() const noexcept { return valid_; }
  posix_spawnattr_t *get() noexcept { return &attr_; }

private:
  posix_spawnattr_t attr_{};
  bool valid_ = false;
};

std::string errno_message(const char *prefix, int err) {
  std::string msg(prefix);
  msg += ": ";
  msg += std::strerror(err);
  return msg;
}

void decode_wait_status(int status, JobExitInfo &info) noexcept {
  if (WIFEXITED(status)) {
    info.exited = true;
    info.exit_code = WEXITSTATUS(status);
  } else if (WIFSIGNALED(status)) {
    info.signaled = true;
    info.term_signal = WTERMSIG(status);
    info.exit_code = -1;
  }
}

void safe_invoke_output(const JobCallbacks &callbacks, std::string &buf) {
  if (buf.empty()) {
    return;
  }
  std::string chunk;
  chunk.swap(buf);
  if (callbacks.on_output) {
    try {
      callbacks.on_output(std::move(chunk));
    } catch (...) {
    }
  }
}

void safe_invoke_exit(const JobCallbacks &callbacks, const JobExitInfo &info) {
  if (callbacks.on_exit) {
    try {
      callbacks.on_exit(info);
    } catch (...) {
    }
  }
}

} // namespace

PosixJobRunner::~PosixJobRunner() {
  stop(kStopGraceMs);
}

void PosixJobRunner::signal_process_group_locked(pid_t pid, int sig) noexcept {
  // Never call kill(0, ...) or kill(-1, ...); only signal a valid pgid leader.
  if (!reaped_ && pid > 0) {
    ::kill(-pid, sig);
  }
}

bool PosixJobRunner::start(const JobSpec &spec, JobCallbacks callbacks,
                           std::string *out_error) {
  if (spec.command.empty()) {
    if (out_error) {
      *out_error = "command must not be empty";
    }
    return false;
  }

  std::thread stale_thread;
  {
    std::lock_guard<std::mutex> lock(state_mutex_);
    if (running_.load(std::memory_order_acquire)) {
      if (out_error) {
        *out_error = "a job is already running";
      }
      return false;
    }
    if (reader_thread_.joinable()) {
      stale_thread = std::move(reader_thread_);
    }
  }
  if (stale_thread.joinable()) {
    stale_thread.join();
  }

  UniqueFd out_read;
  UniqueFd out_write;
  if (!make_cloexec_pipe(out_read, out_write)) {
    const int err = errno;
    if (out_error) {
      *out_error = errno_message("failed to create output pipe", err);
    }
    return false;
  }

  UniqueFd in_read;
  UniqueFd in_write;
  const bool has_stdin_data = !spec.stdin_data.empty();
  if (has_stdin_data) {
    if (!make_cloexec_pipe(in_read, in_write)) {
      const int err = errno;
      if (out_error) {
        *out_error = errno_message("failed to create stdin pipe", err);
      }
      return false;
    }
#ifdef F_SETNOSIGPIPE
    ::fcntl(in_write.get(), F_SETNOSIGPIPE, 1);
#endif
  }

  SpawnFileActionsGuard actions;
  SpawnAttrGuard attr;
  if (!actions.valid() || !attr.valid()) {
    if (out_error) {
      *out_error = "failed to initialize posix_spawn attributes";
    }
    return false;
  }

  int rc = ::posix_spawnattr_setflags(attr.get(), POSIX_SPAWN_SETPGROUP);
  if (rc == 0) {
    rc = ::posix_spawnattr_setpgroup(attr.get(), 0);
  }
  if (rc != 0) {
    if (out_error) {
      *out_error = errno_message("failed to configure child process group", rc);
    }
    return false;
  }

  // Redirect stdin from /dev/null when no input is provided so non-interactive
  // tools never block waiting for a controlling terminal.
  if (has_stdin_data) {
    rc = ::posix_spawn_file_actions_adddup2(actions.get(), in_read.get(),
                                            STDIN_FILENO);
    if (rc == 0) {
      rc = ::posix_spawn_file_actions_addclose(actions.get(), in_read.get());
    }
    if (rc == 0) {
      rc = ::posix_spawn_file_actions_addclose(actions.get(), in_write.get());
    }
  } else {
    rc = ::posix_spawn_file_actions_addopen(actions.get(), STDIN_FILENO,
                                            "/dev/null", O_RDONLY, 0);
  }
  if (rc != 0) {
    if (out_error) {
      *out_error = errno_message("failed to configure child stdin", rc);
    }
    return false;
  }

  rc = ::posix_spawn_file_actions_adddup2(actions.get(), out_write.get(),
                                          STDOUT_FILENO);
  if (rc == 0 && spec.merge_stderr) {
    rc = ::posix_spawn_file_actions_adddup2(actions.get(), out_write.get(),
                                            STDERR_FILENO);
  }
  if (rc == 0) {
    rc = ::posix_spawn_file_actions_addclose(actions.get(), out_read.get());
  }
  if (rc == 0) {
    rc = ::posix_spawn_file_actions_addclose(actions.get(), out_write.get());
  }
  if (rc != 0) {
    if (out_error) {
      *out_error = errno_message("failed to configure child stdout/stderr", rc);
    }
    return false;
  }

  if (!spec.working_dir.empty()) {
#if defined(__APPLE__) || defined(__GLIBC__)
    rc = ::posix_spawn_file_actions_addchdir_np(actions.get(),
                                                spec.working_dir.c_str());
    if (rc != 0) {
      if (out_error) {
        *out_error = errno_message("failed to set working directory", rc);
      }
      return false;
    }
#endif
  }

  char sh_path[] = "/bin/sh";
  char sh_flag[] = "-c";
  std::string cmd_copy = spec.command;
  char *argv[] = {sh_path, sh_flag, cmd_copy.data(), nullptr};

  pid_t child_pid = -1;
  const auto start_time = std::chrono::steady_clock::now();
  rc = ::posix_spawn(&child_pid, "/bin/sh", actions.get(), attr.get(), argv,
                     environ);
  if (rc != 0 || child_pid <= 0) {
    if (out_error) {
      *out_error = errno_message("posix_spawn failed", rc ? rc : ECHILD);
    }
    return false;
  }

  // Close child-side ends immediately so EOF is observed promptly.
  out_write.reset();
  in_read.reset();

  if (!set_nonblock(out_read.get())) {
    const int err = errno;
    ::kill(-child_pid, SIGKILL);
    int status = 0;
    while (::waitpid(child_pid, &status, 0) < 0 && errno == EINTR) {
    }
    if (out_error) {
      *out_error = errno_message("failed to set output pipe non-blocking", err);
    }
    return false;
  }
  if (in_write) {
    set_nonblock(in_write.get());
  }

  const int read_fd = out_read.release();
  const int stdin_fd = in_write.release();

  {
    std::lock_guard<std::mutex> lock(state_mutex_);
    cancel_requested_.store(false, std::memory_order_release);
    reaped_ = false;
    pid_.store(child_pid, std::memory_order_release);
    last_pid_.store(child_pid, std::memory_order_release);
    running_.store(true, std::memory_order_release);
    try {
      reader_thread_ = std::thread(
          &PosixJobRunner::reader_loop, this, read_fd, stdin_fd, child_pid,
          spec.stdin_data, std::move(callbacks), start_time);
    } catch (...) {
      // Failed to spawn reader thread: clean up FDs and reap child immediately.
      running_.store(false, std::memory_order_release);
      pid_.store(-1, std::memory_order_release);
      reaped_ = true;
      ::close(read_fd);
      if (stdin_fd >= 0) {
        ::close(stdin_fd);
      }
      ::kill(-child_pid, SIGKILL);
      int status = 0;
      while (::waitpid(child_pid, &status, 0) < 0 && errno == EINTR) {
      }
      if (out_error) {
        *out_error = "failed to start job reader thread";
      }
      return false;
    }
  }
  return true;
}

void PosixJobRunner::stop(int grace_ms) noexcept {
  std::thread thread_to_join;
  {
    std::unique_lock<std::mutex> lock(state_mutex_);
    cancel_requested_.store(true, std::memory_order_release);
    const pid_t p = pid_.load(std::memory_order_acquire);

    if (!reaped_ && p > 0) {
      signal_process_group_locked(p, SIGTERM);
      const auto deadline = std::chrono::steady_clock::now() +
                            std::chrono::milliseconds(std::max(0, grace_ms));
      done_cv_.wait_until(lock, deadline, [this]() { return reaped_; });
      if (!reaped_ && pid_.load(std::memory_order_acquire) == p) {
        signal_process_group_locked(p, SIGKILL);
      }
    }

    if (reader_thread_.joinable()) {
      thread_to_join = std::move(reader_thread_);
    }
  }

  if (thread_to_join.joinable()) {
    try {
      thread_to_join.join();
    } catch (...) {
    }
  }
}

void PosixJobRunner::reader_loop(
    int read_fd, int stdin_write_fd, pid_t pid, std::string stdin_data,
    JobCallbacks callbacks,
    std::chrono::steady_clock::time_point start_time) {
  UniqueFd out_fd(read_fd);
  UniqueFd in_fd(stdin_write_fd);
  JobExitInfo info{};
  info.child_pid = pid;

  try {
    size_t stdin_offset = 0;
    std::string pending;
    pending.reserve(kCoalesceMaxBytes);
    bool has_pending_since = false;
    auto pending_since = std::chrono::steady_clock::now();

    char scratch[8192];
    bool pipe_eof = false;
    bool child_reaped = false;
    auto reaped_while_cancelled_at = std::chrono::steady_clock::time_point{};
    bool has_reaped_cancelled_time = false;

    auto try_reap_locked = [&]() noexcept {
      if (child_reaped) {
        return;
      }
      int status = 0;
      pid_t wr = -1;
      bool notify = false;
      {
        // Guard waitpid(WNOHANG) and reaped_=true with state_mutex_ so stop()
        // can never kill(-pid, ...) after this thread reaps the child.
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (reaped_) {
          child_reaped = true;
          return;
        }
        do {
          wr = ::waitpid(pid, &status, WNOHANG);
        } while (wr < 0 && errno == EINTR);
        if (wr == pid) {
          decode_wait_status(status, info);
          reaped_ = true;
          pid_.store(-1, std::memory_order_release);
          child_reaped = true;
          notify = true;
        } else if (wr < 0 && errno == ECHILD) {
          reaped_ = true;
          pid_.store(-1, std::memory_order_release);
          child_reaped = true;
          notify = true;
        }
      }
      if (notify) {
        done_cv_.notify_all();
      }
    };

    while (!pipe_eof || !child_reaped) {
      struct pollfd pfds[2]{};
      nfds_t nfds = 0;
      const int out_idx = pipe_eof ? -1 : static_cast<int>(nfds);
      if (!pipe_eof) {
        pfds[nfds].fd = out_fd.get();
        pfds[nfds].events = POLLIN | POLLHUP | POLLERR;
        ++nfds;
      }
      int in_idx = -1;
      if (in_fd && stdin_offset < stdin_data.size()) {
        in_idx = static_cast<int>(nfds);
        pfds[nfds].fd = in_fd.get();
        pfds[nfds].events = POLLOUT | POLLHUP | POLLERR;
        ++nfds;
      } else if (in_fd) {
        in_fd.reset();
      }

      if (nfds > 0) {
        const int prc = ::poll(pfds, nfds, kCoalesceMaxMs);
        if (prc < 0 && errno != EINTR) {
          pipe_eof = true;
        }
        if (prc > 0 && in_idx >= 0 &&
            (pfds[in_idx].revents & (POLLOUT | POLLHUP | POLLERR | POLLNVAL))) {
          if (pfds[in_idx].revents & (POLLHUP | POLLERR | POLLNVAL)) {
            in_fd.reset();
          } else {
            const size_t remaining = stdin_data.size() - stdin_offset;
            const ssize_t wrote = ::write(in_fd.get(), stdin_data.data() + stdin_offset, remaining);
            if (wrote > 0) {
              stdin_offset += static_cast<size_t>(wrote);
              if (stdin_offset >= stdin_data.size()) {
                in_fd.reset();
              }
            } else if (wrote < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
              in_fd.reset();
            }
          }
        }
        if (prc > 0 && out_idx >= 0 &&
            (pfds[out_idx].revents & (POLLIN | POLLHUP | POLLERR | POLLNVAL))) {
          if (pfds[out_idx].revents & POLLNVAL) {
            pipe_eof = true;
          } else {
            for (;;) {
              const ssize_t n = ::read(out_fd.get(), scratch, sizeof(scratch));
              if (n > 0) {
                if (!has_pending_since) {
                  has_pending_since = true;
                  pending_since = std::chrono::steady_clock::now();
                }
                pending.append(scratch, static_cast<size_t>(n));
                if (pending.size() >= kCoalesceMaxBytes) {
                  safe_invoke_output(callbacks, pending);
                  has_pending_since = false;
                }
              } else if (n == 0) {
                pipe_eof = true;
                break;
              } else {
                if (errno == EAGAIN || errno == EWOULDBLOCK) {
                  break;
                }
                if (errno == EINTR) {
                  continue;
                }
                pipe_eof = true;
                break;
              }
            }
          }
        }
      }

      if (has_pending_since) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - pending_since);
        if (elapsed.count() >= kCoalesceMaxMs || pipe_eof) {
          safe_invoke_output(callbacks, pending);
          has_pending_since = false;
        }
      }

      try_reap_locked();

      // If cancelled and the direct child is already reaped, do not hang
      // indefinitely on an escaped setsid() descendant keeping stdout open.
      if (child_reaped && !pipe_eof &&
          cancel_requested_.load(std::memory_order_acquire)) {
        const auto now = std::chrono::steady_clock::now();
        if (!has_reaped_cancelled_time) {
          has_reaped_cancelled_time = true;
          reaped_while_cancelled_at = now;
        } else if (std::chrono::duration_cast<std::chrono::milliseconds>(
                       now - reaped_while_cancelled_at)
                       .count() >= 200) {
          pipe_eof = true;
        }
      }

      if (pipe_eof && !child_reaped) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        continue;
      }
      if (nfds == 0 && !child_reaped) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
    }

    if (!pending.empty()) {
      safe_invoke_output(callbacks, pending);
    }
  } catch (...) {
    // Never let an exception terminate the process from the reader thread.
  }

  in_fd.reset();
  out_fd.reset();

  // Safety net: guarantee child is reaped under state_mutex_ if we exited early.
  if (pid > 0) {
    bool is_reaped = false;
    while (!is_reaped) {
      bool notify = false;
      {
        std::lock_guard<std::mutex> lock(state_mutex_);
        if (reaped_) {
          is_reaped = true;
        } else {
          int status = 0;
          pid_t wr = -1;
          do {
            wr = ::waitpid(pid, &status, WNOHANG);
          } while (wr < 0 && errno == EINTR);
          if (wr == pid) {
            decode_wait_status(status, info);
            reaped_ = true;
            pid_.store(-1, std::memory_order_release);
            is_reaped = true;
            notify = true;
          } else if (wr < 0 && errno == ECHILD) {
            reaped_ = true;
            pid_.store(-1, std::memory_order_release);
            is_reaped = true;
            notify = true;
          }
        }
      }
      if (notify) {
        done_cv_.notify_all();
      }
      if (!is_reaped) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
      }
    }
  }

  info.cancelled = cancel_requested_.load(std::memory_order_acquire);
  info.duration_sec =
      std::chrono::duration<double>(std::chrono::steady_clock::now() - start_time)
          .count();

  {
    std::lock_guard<std::mutex> lock(state_mutex_);
    reaped_ = true;
    pid_.store(-1, std::memory_order_release);
    running_.store(false, std::memory_order_release);
  }
  done_cv_.notify_all();

  safe_invoke_exit(callbacks, info);
}

} // namespace scite_host
