#include "platform_backend.h"

#include <atomic>
#include <chrono>
#include <compare>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <queue>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <vector>

#include "ScintillaTypes.h"
#include "ScintillaMessages.h"
#include "ScintillaCall.h"
#include "GUI.h"
#include "ScintillaWindow.h"
#include "StringList.h"
#include "StringHelpers.h"
#include "FilePath.h"
#include "StyleDefinition.h"
#include "PropSetFile.h"
#include "StyleWriter.h"
#include "Extender.h"
#include "SciTE.h"
#include "JobQueue.h"
#include "Cookie.h"
#include "Worker.h"
#include "MatchMarker.h"
#include "EditorConfig.h"
#include "Searcher.h"
#include "SciTEBase.h"

#include "headless_scintilla.h"
#include "home_paths.h"

namespace scite_host {

namespace {

class HeadlessPlatformBackend final : public PlatformBackend {
public:
  HeadlessPlatformBackend()
      : creator_thread_(std::this_thread::get_id()),
        alive_(std::make_shared<std::atomic<bool>>(true)) {}

  bool create_views(NotifyFn notify, void *ctx,
                    GUI::ScintillaWindow &wEditor,
                    GUI::ScintillaWindow &wOutput) override {
    editor_ = std::make_unique<HeadlessScintilla>(notify, ctx, IDM_SRCWIN);
    output_ = std::make_unique<HeadlessScintilla>(notify, ctx, IDM_RUNWIN);
    wEditor.SetScintilla(editor_.get());
    wOutput.SetScintilla(output_.get());
    return wEditor.CanCall() && wOutput.CanCall();
  }

  void destroy_views() noexcept override {
    alive_->store(false, std::memory_order_release);
    {
      std::lock_guard<std::mutex> lock(task_mutex_);
      std::queue<std::function<void()>> empty;
      task_queue_.swap(empty);
    }
    output_.reset();
    editor_.reset();
  }

  SciteStatus attach(const ScitePlatformWindow *) override {
    return SCITE_ERR_UNSUPPORTED;
  }

  SciteStatus detach() override {
    return SCITE_OK;
  }

  SciteStatus set_pane_rect(ScitePane pane, const SciteRect *rect,
                            bool visible) override {
    if (!rect) {
      return SCITE_ERR_INVALID_ARG;
    }
    HeadlessScintilla *target = pane_ptr(pane);
    if (!target) {
      return SCITE_ERR_INVALID_ARG;
    }
    target->set_bounds(Scintilla::Internal::PRectangle(
        rect->x, rect->y, rect->x + rect->width, rect->y + rect->height));
    target->set_visible(visible);
    return SCITE_OK;
  }

  SciteStatus focus_pane(ScitePane pane) override {
    if (pane != SCITE_PANE_EDITOR && pane != SCITE_PANE_OUTPUT) {
      return SCITE_ERR_INVALID_ARG;
    }
    if (editor_) {
      editor_->set_focused(pane == SCITE_PANE_EDITOR);
    }
    if (output_) {
      output_->set_focused(pane == SCITE_PANE_OUTPUT);
    }
    return SCITE_OK;
  }

  void post_on_main_thread(int cmd, Worker *pWorker,
                           SciTEBase *owner) override {
    if (!owner || !alive_->load(std::memory_order_acquire)) {
      return;
    }
    std::shared_ptr<std::atomic<bool>> alive = alive_;
    post_main_thread_task([alive, cmd, pWorker, owner]() {
      if (!alive->load(std::memory_order_acquire)) {
        return;
      }
      owner->WorkerCommand(cmd, pWorker);
    });
  }

  void post_main_thread_task(std::function<void()> task) override {
    if (!task || !alive_->load(std::memory_order_acquire)) {
      return;
    }
    {
      std::lock_guard<std::mutex> lock(task_mutex_);
      if (!alive_->load(std::memory_order_acquire)) {
        return;
      }
      task_queue_.push(std::move(task));
    }
    task_cv_.notify_one();
  }

  bool drain_main_thread_tasks(int timeout_ms = 0) override {
    if (!is_main_thread()) {
      return false;
    }
    std::vector<std::function<void()>> batch;
    {
      std::unique_lock<std::mutex> lock(task_mutex_);
      if (task_queue_.empty() && timeout_ms > 0) {
        task_cv_.wait_for(lock, std::chrono::milliseconds(timeout_ms),
                          [this]() { return !task_queue_.empty(); });
      }
      while (!task_queue_.empty()) {
        batch.push_back(std::move(task_queue_.front()));
        task_queue_.pop();
      }
    }
    for (auto &fn : batch) {
      if (!alive_->load(std::memory_order_acquire)) {
        break;
      }
      try {
        fn();
      } catch (...) {
      }
    }
    return !batch.empty();
  }

  bool is_main_thread() const noexcept override {
    return std::this_thread::get_id() == creator_thread_;
  }

  std::string default_app_data_dir() const override {
    return platform_default_scite_app_dir();
  }

private:
  HeadlessScintilla *pane_ptr(ScitePane pane) const noexcept {
    if (pane == SCITE_PANE_EDITOR) {
      return editor_.get();
    }
    if (pane == SCITE_PANE_OUTPUT) {
      return output_.get();
    }
    return nullptr;
  }

  std::thread::id creator_thread_;
  std::shared_ptr<std::atomic<bool>> alive_;
  std::mutex task_mutex_;
  std::condition_variable task_cv_;
  std::queue<std::function<void()>> task_queue_;
  std::unique_ptr<HeadlessScintilla> editor_;
  std::unique_ptr<HeadlessScintilla> output_;
};

} // namespace

std::unique_ptr<PlatformBackend> create_platform_backend() {
  return std::make_unique<HeadlessPlatformBackend>();
}

} // namespace scite_host
