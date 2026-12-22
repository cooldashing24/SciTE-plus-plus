#ifndef SCITE_HEADLESS_SCINTILLA_H
#define SCITE_HEADLESS_SCINTILLA_H

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>
#include <map>
#include <set>
#include <optional>
#include <algorithm>
#include <cassert>
#include <compare>

#include "ScintillaTypes.h"
#include "ScintillaMessages.h"
#include "ScintillaStructures.h"
#include "ILoader.h"
#include "ILexer.h"

#include "Debugging.h"
#include "Geometry.h"
#include "Platform.h"

#include "CharacterCategoryMap.h"
#include "Position.h"
#include "UniqueString.h"
#include "SplitVector.h"
#include "Partitioning.h"
#include "RunStyles.h"
#include "ContractionState.h"
#include "CellBuffer.h"
#include "CallTip.h"
#include "KeyMap.h"
#include "Indicator.h"
#include "LineMarker.h"
#include "Style.h"
#include "ViewStyle.h"
#include "CharClassify.h"
#include "Decoration.h"
#include "CaseFolder.h"
#include "Document.h"
#include "Selection.h"
#include "PositionCache.h"
#include "EditModel.h"
#include "MarginView.h"
#include "EditView.h"
#include "Editor.h"
#include "AutoComplete.h"
#include "ScintillaBase.h"

#include "platform_backend.h"

struct SCNotification;

namespace scite_host {

/**
 * Minimal real ScintillaBase subclass for headless execution.
 * Runs real Document, LexState, ILexer5 lexing/folding, undo/redo,
 * Find/Replace, markers, and styles without any OS window/font system.
 */
class HeadlessScintilla final : public Scintilla::Internal::ScintillaBase {
public:
  HeadlessScintilla(NotifyFn notify, void *ctx, int ctrl_id);
  ~HeadlessScintilla() override;

  HeadlessScintilla(const HeadlessScintilla &) = delete;
  HeadlessScintilla &operator=(const HeadlessScintilla &) = delete;

  Scintilla::sptr_t WndProc(Scintilla::Message iMessage,
                            Scintilla::uptr_t wParam,
                            Scintilla::sptr_t lParam) override;

  void set_bounds(Scintilla::Internal::PRectangle rc) noexcept;
  Scintilla::Internal::PRectangle bounds() const noexcept { return client_rect_; }
  void set_focused(bool focused) noexcept { has_focus_ = focused; }
  bool focused() const noexcept { return has_focus_; }
  void set_visible(bool visible) noexcept { visible_ = visible; }
  bool visible() const noexcept { return visible_; }

  static Scintilla::sptr_t DirectFunction(Scintilla::sptr_t ptr,
                                          unsigned int iMessage,
                                          Scintilla::uptr_t wParam,
                                          Scintilla::sptr_t lParam);
  static Scintilla::sptr_t DirectStatusFunction(Scintilla::sptr_t ptr,
                                                unsigned int iMessage,
                                                Scintilla::uptr_t wParam,
                                                Scintilla::sptr_t lParam,
                                                int *pStatus);

protected:
  void Initialise() override;
  void SetHorizontalScrollPos() override;
  bool ModifyScrollBars(Sci::Line nMax, Sci::Line nPage) override;
  void Copy() override;
  void Paste() override;
  void ClaimSelection() override;
  void NotifyChange() override;
  void NotifyParent(Scintilla::NotificationData scn) override;
  void CopyToClipboard(
      const Scintilla::Internal::SelectionText &selectedText) override;
  void SetMouseCapture(bool on) override;
  bool HaveMouseCapture() override;
  bool FineTickerRunning(TickReason reason) override;
  void FineTickerStart(TickReason reason, int millis, int tolerance) override;
  void FineTickerCancel(TickReason reason) override;
  std::string UTF8FromEncoded(std::string_view encoded) const override;
  std::string EncodedFromUTF8(std::string_view utf8) const override;
  Scintilla::sptr_t DefWndProc(Scintilla::Message iMessage,
                               Scintilla::uptr_t wParam,
                               Scintilla::sptr_t lParam) override;
  void CreateCallTipWindow(Scintilla::Internal::PRectangle rc) override;
  void AddToPopUp(const char *label, int cmd, bool enabled) override;

private:
  NotifyFn notify_ = nullptr;
  void *notify_ctx_ = nullptr;
  int ctrl_id_ = 0;
  bool mouse_capture_ = false;
  bool has_focus_ = false;
  bool visible_ = true;
  bool in_update_ui_ = false;
  std::string clipboard_;
  Scintilla::Internal::PRectangle client_rect_{0.0, 0.0, 800.0, 600.0};
};

} // namespace scite_host

#endif
