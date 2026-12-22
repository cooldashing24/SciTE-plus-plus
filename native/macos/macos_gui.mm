#import <Cocoa/Cocoa.h>
#import <QuartzCore/QuartzCore.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>
#include <thread>

#include "GUI.h"
#import "ScintillaView.h"

namespace {

int clamp_coord_to_int(CGFloat value) noexcept {
  constexpr CGFloat kMaxCoord = 65536.0;
  if (!std::isfinite(value)) {
    return 0;
  }
  return static_cast<int>(std::clamp(value, -kMaxCoord, kMaxCoord));
}

} // namespace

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
  if (!wid) {
    return false;
  }
  @autoreleasepool {
    @try {
      id obj = (__bridge id)wid;
      if ([obj isKindOfClass:[ScintillaView class]]) {
        ScintillaView *sv = (ScintillaView *)obj;
        NSWindow *win = [sv window];
        if (!win) {
          return false;
        }
        NSResponder *fr = [win firstResponder];
        return fr == [sv content] || fr == sv ||
               ([fr isKindOfClass:[NSView class]] &&
                [(NSView *)fr isDescendantOf:sv]);
      }
      if ([obj isKindOfClass:[NSView class]]) {
        NSView *view = (NSView *)obj;
        NSWindow *win = [view window];
        if (!win) {
          return false;
        }
        NSResponder *fr = [win firstResponder];
        return fr == view || ([fr isKindOfClass:[NSView class]] &&
                              [(NSView *)fr isDescendantOf:view]);
      }
      if ([obj isKindOfClass:[NSWindow class]]) {
        return [(NSWindow *)obj isKeyWindow] == YES;
      }
    } @catch (__unused NSException *ex) {
    }
  }
  return false;
}

Rectangle Window::GetPosition() const noexcept {
  if (!wid) {
    return Rectangle(0, 0, 800, 600);
  }
  @autoreleasepool {
    @try {
      id obj = (__bridge id)wid;
      if ([obj isKindOfClass:[NSView class]]) {
        NSView *view = (NSView *)obj;
        const NSRect frame = [view frame];
        NSView *superview = [view superview];
        const CGFloat top =
            (superview && ![superview isFlipped])
                ? (superview.bounds.size.height -
                   (frame.origin.y + frame.size.height))
                : frame.origin.y;
        return Rectangle(clamp_coord_to_int(frame.origin.x),
                         clamp_coord_to_int(top),
                         clamp_coord_to_int(frame.origin.x + frame.size.width),
                         clamp_coord_to_int(top + frame.size.height));
      }
      if ([obj isKindOfClass:[NSWindow class]]) {
        const NSRect frame = [(NSWindow *)obj frame];
        return Rectangle(clamp_coord_to_int(frame.origin.x),
                         clamp_coord_to_int(frame.origin.y),
                         clamp_coord_to_int(frame.origin.x + frame.size.width),
                         clamp_coord_to_int(frame.origin.y + frame.size.height));
      }
    } @catch (__unused NSException *ex) {
    }
  }
  return Rectangle(0, 0, 800, 600);
}

void Window::SetPosition(Rectangle rc) {
  if (!wid) {
    return;
  }
  @autoreleasepool {
    @try {
      id obj = (__bridge id)wid;
      if ([obj isKindOfClass:[NSView class]]) {
        NSView *view = (NSView *)obj;
        NSView *superview = [view superview];
        const CGFloat w = MAX(0, rc.Width());
        const CGFloat h = MAX(0, rc.Height());
        const CGFloat y = (superview && ![superview isFlipped])
                              ? (superview.bounds.size.height - rc.top - h)
                              : rc.top;
        [CATransaction begin];
        [CATransaction setDisableActions:YES];
        [view setFrame:NSMakeRect(rc.left, y, w, h)];
        [CATransaction commit];
      }
    } @catch (__unused NSException *ex) {
    }
  }
}

Rectangle Window::GetClientPosition() const noexcept { return GetPosition(); }

void Window::Show(bool show) {
  if (!wid) {
    return;
  }
  @autoreleasepool {
    @try {
      id obj = (__bridge id)wid;
      if ([obj isKindOfClass:[NSView class]]) {
        [(NSView *)obj setHidden:(show ? NO : YES)];
      }
    } @catch (__unused NSException *ex) {
    }
  }
}

void Window::InvalidateAll() noexcept {
  if (!wid) {
    return;
  }
  @autoreleasepool {
    @try {
      id obj = (__bridge id)wid;
      if ([obj isKindOfClass:[NSView class]]) {
        [(NSView *)obj setNeedsDisplay:YES];
      }
    } @catch (__unused NSException *ex) {
    }
  }
}

void Window::SetTitle(const gui_char *s) {
  if (!wid || !s) {
    return;
  }
  @autoreleasepool {
    @try {
      id obj = (__bridge id)wid;
      if ([obj isKindOfClass:[NSWindow class]]) {
        NSString *title = [NSString stringWithUTF8String:s];
        if (title) {
          [(NSWindow *)obj setTitle:title];
        }
      }
    } @catch (__unused NSException *ex) {
    }
  }
}

void Window::SetRedraw(bool) {}

void Menu::CreatePopUp() {}
void Menu::Destroy() noexcept { mid = nullptr; }
void Menu::Show(Point, const Window &) {}

intptr_t ScintillaPrimitive::Send(unsigned int msg, uintptr_t wParam,
                                  intptr_t lParam) {
  if (!wid) {
    return 0;
  }
  @autoreleasepool {
    @try {
      ScintillaView *sv = (__bridge ScintillaView *)wid;
      return static_cast<intptr_t>(
          [sv message:msg
               wParam:static_cast<uptr_t>(wParam)
               lParam:static_cast<sptr_t>(lParam)]);
    } @catch (__unused NSException *ex) {
      return 0;
    }
  }
}

void SleepMilliseconds(int sleepTime) noexcept {
  std::this_thread::sleep_for(std::chrono::milliseconds(sleepTime));
}

} // namespace GUI
