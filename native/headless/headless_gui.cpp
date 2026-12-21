#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <string>
#include <string_view>
#include <thread>

#include "GUI.h"
#include "headless_scintilla.h"

namespace GUI {

gui_string StringFromUTF8(const char *s) {
  return s ? gui_string(s) : gui_string();
}

gui_string StringFromUTF8(const std::string &s) { return s; }

gui_string StringFromUTF8(std::string_view sv) { return gui_string(sv); }

std::string UTF8FromString(gui_string_view sv) { return std::string(sv); }

gui_string StringFromInteger(long i) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%ld", i);
  return gui_string(buf);
}

gui_string StringFromLongLong(long long i) {
  char buf[32];
  std::snprintf(buf, sizeof(buf), "%lld", i);
  return gui_string(buf);
}

std::string LowerCaseUTF8(std::string_view sv) {
  std::string out(sv);
  std::transform(out.begin(), out.end(), out.begin(), [](unsigned char ch) {
    return static_cast<char>(std::tolower(ch));
  });
  return out;
}

void Window::Destroy() noexcept { wid = nullptr; }

bool Window::HasFocus() const noexcept {
  if (auto *sci = static_cast<scite_host::HeadlessScintilla *>(wid)) {
    return sci->focused();
  }
  return false;
}

Rectangle Window::GetPosition() const noexcept {
  if (auto *sci = static_cast<scite_host::HeadlessScintilla *>(wid)) {
    const auto rc = sci->bounds();
    return Rectangle(static_cast<int>(rc.left), static_cast<int>(rc.top),
                     static_cast<int>(rc.right), static_cast<int>(rc.bottom));
  }
  return Rectangle(0, 0, 800, 600);
}

void Window::SetPosition(Rectangle rc) {
  if (auto *sci = static_cast<scite_host::HeadlessScintilla *>(wid)) {
    sci->set_bounds(Scintilla::Internal::PRectangle(rc.left, rc.top, rc.right, rc.bottom));
  }
}

Rectangle Window::GetClientPosition() const noexcept { return GetPosition(); }

void Window::Show(bool show) {
  if (auto *sci = static_cast<scite_host::HeadlessScintilla *>(wid)) {
    sci->set_visible(show);
  }
}

void Window::InvalidateAll() noexcept {}
void Window::SetTitle(const gui_char *) {}
void Window::SetRedraw(bool) {}

void Menu::CreatePopUp() {}
void Menu::Destroy() noexcept { mid = nullptr; }
void Menu::Show(Point, const Window &) {}

intptr_t ScintillaPrimitive::Send(unsigned int msg, uintptr_t wParam,
                                  intptr_t lParam) {
  auto *sci = static_cast<scite_host::HeadlessScintilla *>(wid);
  if (!sci) {
    return 0;
  }
  return sci->WndProc(static_cast<Scintilla::Message>(msg), wParam, lParam);
}

void SleepMilliseconds(int sleepTime) noexcept {
  std::this_thread::sleep_for(std::chrono::milliseconds(sleepTime));
}

} // namespace GUI
