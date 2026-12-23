#pragma once

#include <thread>

namespace scite_host {

/**
 * Join a thread safely from noexcept contexts or destructors so a
 * std::system_error cannot trigger std::terminate().
 */
inline void safe_join(std::thread &thread) noexcept {
  if (thread.joinable() && std::this_thread::get_id() != thread.get_id()) {
    try {
      thread.join();
    } catch (...) {
    }
  }
}

} // namespace scite_host
