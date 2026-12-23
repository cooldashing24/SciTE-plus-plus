#include "headless_scintilla.h"

#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <type_traits>

#include "Scintilla.h"

namespace Scintilla::Internal {

namespace {

class HeadlessFont final : public Font {
public:
  HeadlessFont() = default;
};

class HeadlessScreenLineLayout final : public IScreenLineLayout {
public:
  explicit HeadlessScreenLineLayout(size_t len) : len_(len) {}
  size_t PositionFromX(XYPOSITION xDistance, bool) override {
    if (xDistance <= 0.0) {
      return 0;
    }
    const size_t pos = static_cast<size_t>(xDistance / 8.0);
    return pos > len_ ? len_ : pos;
  }
  XYPOSITION XFromPosition(size_t caretPosition) override {
    const size_t clamped = caretPosition > len_ ? len_ : caretPosition;
    return static_cast<XYPOSITION>(clamped * 8.0);
  }
  std::vector<Interval> FindRangeIntervals(size_t start, size_t end) override {
    return {{XFromPosition(start), XFromPosition(end)}};
  }

private:
  size_t len_;
};

class HeadlessSurface final : public Surface {
public:
  void Init(WindowID) override { initialised_ = true; }
  void Init(SurfaceID, WindowID) override { initialised_ = true; }
  std::unique_ptr<Surface> AllocatePixMap(int, int) override {
    auto s = std::make_unique<HeadlessSurface>();
    s->initialised_ = true;
    return s;
  }
  void SetMode(SurfaceMode) override {}
  void Release() noexcept override { initialised_ = false; }
  int SupportsFeature(Scintilla::Supports) noexcept override { return 0; }
  bool Initialised() override { return initialised_; }
  int LogPixelsY() override { return 96; }
  int PixelDivisions() override { return 1; }
  int DeviceHeightFont(int points) override { return points; }
  void LineDraw(Point, Point, Stroke) override {}
  void PolyLine(const Point *, size_t, Stroke) override {}
  void Polygon(const Point *, size_t, FillStroke) override {}
  void RectangleDraw(PRectangle, FillStroke) override {}
  void RectangleFrame(PRectangle, Stroke) override {}
  void FillRectangle(PRectangle, Fill) override {}
  void FillRectangleAligned(PRectangle, Fill) override {}
  void FillRectangle(PRectangle, Surface &) override {}
  void RoundedRectangle(PRectangle, FillStroke) override {}
  void AlphaRectangle(PRectangle, XYPOSITION, FillStroke) override {}
  void GradientRectangle(PRectangle, const std::vector<ColourStop> &,
                         GradientOptions) override {}
  void DrawRGBAImage(PRectangle, int, int, const unsigned char *) override {}
  void Ellipse(PRectangle, FillStroke) override {}
  void Stadium(PRectangle, FillStroke, Ends) override {}
  void Copy(PRectangle, Point, Surface &) override {}
  std::unique_ptr<IScreenLineLayout> Layout(const IScreenLine *sl) override {
    return std::make_unique<HeadlessScreenLineLayout>(sl ? sl->Length() : 0);
  }
  void DrawTextNoClip(PRectangle, const Font *, XYPOSITION, std::string_view,
                      ColourRGBA, ColourRGBA) override {}
  void DrawTextClipped(PRectangle, const Font *, XYPOSITION, std::string_view,
                       ColourRGBA, ColourRGBA) override {}
  void DrawTextTransparent(PRectangle, const Font *, XYPOSITION,
                           std::string_view, ColourRGBA) override {}
  void MeasureWidths(const Font *, std::string_view text,
                     XYPOSITION *positions) override {
    for (size_t i = 0; i < text.size(); ++i) {
      positions[i] = static_cast<XYPOSITION>((i + 1) * 8.0);
    }
  }
  XYPOSITION WidthText(const Font *, std::string_view text) override {
    return static_cast<XYPOSITION>(text.size() * 8.0);
  }
  void DrawTextNoClipUTF8(PRectangle, const Font *, XYPOSITION,
                          std::string_view, ColourRGBA, ColourRGBA) override {}
  void DrawTextClippedUTF8(PRectangle, const Font *, XYPOSITION,
                           std::string_view, ColourRGBA, ColourRGBA) override {}
  void DrawTextTransparentUTF8(PRectangle, const Font *, XYPOSITION,
                               std::string_view, ColourRGBA) override {}
  void MeasureWidthsUTF8(const Font *font, std::string_view text,
                         XYPOSITION *positions) override {
    MeasureWidths(font, text, positions);
  }
  XYPOSITION WidthTextUTF8(const Font *font, std::string_view text) override {
    return WidthText(font, text);
  }
  XYPOSITION Ascent(const Font *) override { return 12.0; }
  XYPOSITION Descent(const Font *) override { return 4.0; }
  XYPOSITION InternalLeading(const Font *) override { return 0.0; }
  XYPOSITION Height(const Font *) override { return 16.0; }
  XYPOSITION AverageCharWidth(const Font *) override { return 8.0; }
  void SetClip(PRectangle) override {}
  void PopClip() override {}
  void FlushCachedState() override {}
  void FlushDrawing() override {}

private:
  bool initialised_ = false;
};

class HeadlessListBox final : public ListBox {
public:
  void SetFont(const Font *) override {}
  void Create(Window &, int, Point, int, bool, Scintilla::Technology) override {}
  void SetAverageCharWidth(int) override {}
  void SetVisibleRows(int rows) override { visible_rows_ = rows; }
  int GetVisibleRows() const override { return visible_rows_; }
  PRectangle GetDesiredRect() override { return PRectangle(0, 0, 200, 100); }
  int CaretFromEdge() override { return 0; }
  void Clear() noexcept override { items_.clear(); }
  void Append(char *s, int) override { items_.emplace_back(s ? s : ""); }
  int Length() override { return static_cast<int>(items_.size()); }
  void Select(int n) override { selected_ = n; }
  int GetSelection() override { return selected_; }
  int Find(const char *prefix) override {
    if (!prefix) {
      return -1;
    }
    const std::string_view p(prefix);
    for (size_t i = 0; i < items_.size(); ++i) {
      if (items_[i].starts_with(p)) {
        return static_cast<int>(i);
      }
    }
    return -1;
  }
  std::string GetValue(int n) override {
    if (n < 0 || static_cast<size_t>(n) >= items_.size()) {
      return {};
    }
    return items_[static_cast<size_t>(n)];
  }
  void RegisterImage(int, const char *) override {}
  void RegisterRGBAImage(int, int, int, const unsigned char *) override {}
  void ClearRegisteredImages() override {}
  void SetDelegate(IListBoxDelegate *) override {}
  void SetList(const char *, char, char) override {}
  void SetOptions(ListOptions) override {}

private:
  std::vector<std::string> items_;
  int visible_rows_ = 5;
  int selected_ = -1;
};

} // namespace

std::shared_ptr<Font> Font::Allocate(const FontParameters &) {
  return std::make_shared<HeadlessFont>();
}

std::unique_ptr<Surface> Surface::Allocate(Scintilla::Technology) {
  return std::make_unique<HeadlessSurface>();
}

Window::~Window() noexcept = default;
void Window::Destroy() noexcept { wid = nullptr; }
PRectangle Window::GetPosition() const {
  if (auto *sci = static_cast<scite_host::HeadlessScintilla *>(wid)) {
    return sci->bounds();
  }
  return PRectangle(0.0, 0.0, 800.0, 600.0);
}
void Window::SetPosition(PRectangle rc) {
  if (auto *sci = static_cast<scite_host::HeadlessScintilla *>(wid)) {
    sci->set_bounds(rc);
  }
}
void Window::SetPositionRelative(PRectangle rc, const Window *) {
  SetPosition(rc);
}
PRectangle Window::GetClientPosition() const { return GetPosition(); }
void Window::Show(bool show) {
  if (auto *sci = static_cast<scite_host::HeadlessScintilla *>(wid)) {
    sci->set_visible(show);
  }
}
void Window::InvalidateAll() {}
void Window::InvalidateRectangle(PRectangle) {}
void Window::SetCursor(Cursor curs) { cursorLast = curs; }
PRectangle Window::GetMonitorRect(Point) { return PRectangle(0.0, 0.0, 1920.0, 1080.0); }

ListBox::ListBox() noexcept = default;
ListBox::~ListBox() noexcept = default;
std::unique_ptr<ListBox> ListBox::Allocate() {
  return std::make_unique<HeadlessListBox>();
}

Menu::Menu() noexcept : mid(nullptr) {}
void Menu::CreatePopUp() {}
void Menu::Destroy() noexcept { mid = nullptr; }
void Menu::Show(Point, const Window &) {}

namespace Platform {

ColourRGBA Chrome() { return ColourRGBA(0xD0, 0xD0, 0xD0); }
ColourRGBA ChromeHighlight() { return ColourRGBA(0xF0, 0xF0, 0xF0); }
const char *DefaultFont() { return "Menlo"; }
int DefaultFontSize() { return 12; }
unsigned int DoubleClickTime() { return 500; }

void DebugPrintf(const char *format, ...) noexcept {
  va_list args;
  va_start(args, format);
  std::vfprintf(stderr, format, args);
  va_end(args);
}

void Assert(const char *c, const char *file, int line) noexcept {
  std::fprintf(stderr, "Scintilla assertion failed [%s] %s:%d\n", c, file, line);
  std::abort();
}

} // namespace Platform

} // namespace Scintilla::Internal

namespace scite_host {

HeadlessScintilla::HeadlessScintilla(NotifyFn notify, void *ctx, int ctrl_id)
    : notify_(notify), notify_ctx_(ctx), ctrl_id_(ctrl_id) {
  wMain = this;
  Initialise();
}

HeadlessScintilla::~HeadlessScintilla() { Finalise(); }

void HeadlessScintilla::Initialise() {
  ScintillaBase::Initialise();
}

void HeadlessScintilla::set_bounds(Scintilla::Internal::PRectangle rc) noexcept {
  client_rect_ = rc;
}

Scintilla::sptr_t HeadlessScintilla::DirectFunction(
    Scintilla::sptr_t ptr, unsigned int iMessage,
    Scintilla::uptr_t wParam, Scintilla::sptr_t lParam) {
  auto *sci = reinterpret_cast<HeadlessScintilla *>(ptr);
  return sci->WndProc(static_cast<Scintilla::Message>(iMessage), wParam, lParam);
}

Scintilla::sptr_t HeadlessScintilla::DirectStatusFunction(
    Scintilla::sptr_t ptr, unsigned int iMessage,
    Scintilla::uptr_t wParam, Scintilla::sptr_t lParam, int *pStatus) {
  auto *sci = reinterpret_cast<HeadlessScintilla *>(ptr);
  const Scintilla::sptr_t res =
      sci->WndProc(static_cast<Scintilla::Message>(iMessage), wParam, lParam);
  if (pStatus) {
    *pStatus = static_cast<int>(sci->errorStatus);
  }
  return res;
}

Scintilla::sptr_t HeadlessScintilla::WndProc(Scintilla::Message iMessage,
                                             Scintilla::uptr_t wParam,
                                             Scintilla::sptr_t lParam) {
  switch (iMessage) {
  case Scintilla::Message::GetDirectFunction:
    return reinterpret_cast<Scintilla::sptr_t>(&HeadlessScintilla::DirectFunction);
  case Scintilla::Message::GetDirectStatusFunction:
    return reinterpret_cast<Scintilla::sptr_t>(&HeadlessScintilla::DirectStatusFunction);
  case Scintilla::Message::GetDirectPointer:
    return reinterpret_cast<Scintilla::sptr_t>(this);
  default: {
    const Scintilla::sptr_t res = ScintillaBase::WndProc(iMessage, wParam, lParam);
    if (!in_update_ui_ && needUpdateUI != Scintilla::Update::None) {
      struct Guard {
        bool &flag;
        explicit Guard(bool &f) : flag(f) { flag = true; }
        ~Guard() { flag = false; }
      } guard(in_update_ui_);
      NotifyUpdateUI();
    }
    return res;
  }
  }
}

void HeadlessScintilla::SetHorizontalScrollPos() {}

bool HeadlessScintilla::ModifyScrollBars(Sci::Line, Sci::Line) {
  return false;
}

void HeadlessScintilla::Copy() {
  if (!sel.Empty()) {
    Scintilla::Internal::SelectionText selected;
    CopySelectionRange(&selected);
    CopyToClipboard(selected);
  }
}

void HeadlessScintilla::Paste() {
  if (!clipboard_.empty()) {
    InsertPaste(clipboard_);
  }
}

void HeadlessScintilla::ClaimSelection() {}
void HeadlessScintilla::NotifyChange() {}

void HeadlessScintilla::NotifyParent(Scintilla::NotificationData scn) {
  if (!notify_) {
    return;
  }
  static_assert(std::is_trivially_copyable_v<SCNotification>,
                "SCNotification must be trivially copyable");
  static_assert(std::is_trivially_copyable_v<Scintilla::NotificationData>,
                "NotificationData must be trivially copyable");
  SCNotification raw{};
  std::memcpy(&raw, &scn, sizeof(raw) < sizeof(scn) ? sizeof(raw) : sizeof(scn));
  raw.nmhdr.hwndFrom = this;
  raw.nmhdr.idFrom = static_cast<uintptr_t>(ctrl_id_);
  notify_(notify_ctx_, &raw);
}

void HeadlessScintilla::CopyToClipboard(
    const Scintilla::Internal::SelectionText &selectedText) {
  if (selectedText.Data() && selectedText.Length() > 0) {
    clipboard_.assign(selectedText.Data(), selectedText.Length());
  } else {
    clipboard_.clear();
  }
}

void HeadlessScintilla::SetMouseCapture(bool on) { mouse_capture_ = on; }
bool HeadlessScintilla::HaveMouseCapture() { return mouse_capture_; }

bool HeadlessScintilla::FineTickerRunning(TickReason) { return false; }
void HeadlessScintilla::FineTickerStart(TickReason, int, int) {}
void HeadlessScintilla::FineTickerCancel(TickReason) {}

std::string HeadlessScintilla::UTF8FromEncoded(std::string_view encoded) const {
  return std::string(encoded);
}

std::string HeadlessScintilla::EncodedFromUTF8(std::string_view utf8) const {
  return std::string(utf8);
}

Scintilla::sptr_t HeadlessScintilla::DefWndProc(Scintilla::Message,
                                                Scintilla::uptr_t,
                                                Scintilla::sptr_t) {
  return 0;
}

void HeadlessScintilla::CreateCallTipWindow(Scintilla::Internal::PRectangle) {}
void HeadlessScintilla::AddToPopUp(const char *, int, bool) {}

} // namespace scite_host
