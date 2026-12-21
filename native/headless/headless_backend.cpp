#include "platform_backend.h"

#include <atomic>
#include <chrono>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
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
  HeadlessPlatformBackend() : creator_thread_(std::this_thread::get_id()) {}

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
    if (owner) {
      owner->WorkerCommand(cmd, pWorker);
    }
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
  std::unique_ptr<HeadlessScintilla> editor_;
  std::unique_ptr<HeadlessScintilla> output_;
};

} // namespace

std::unique_ptr<PlatformBackend> create_platform_backend() {
  return std::make_unique<HeadlessPlatformBackend>();
}

} // namespace scite_host
