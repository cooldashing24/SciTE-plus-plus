#import <Cocoa/Cocoa.h>
#import <QuartzCore/QuartzCore.h>

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>

#include "Scintilla.h"
#include "ILexer.h"
#import "ScintillaView.h"

#include "platform_backend.h"
#include "scite_host.h"
#include "home_paths.h"

static void *const kFirstResponderKVOContext =
    const_cast<void *>(static_cast<const void *>("SciteMacHostFirstResponder"));

namespace {

struct PaneLayoutState {
  NSEdgeInsets insets = NSEdgeInsetsMake(0.0, 0.0, 0.0, 0.0);
  CGFloat fixed_height = 0.0;
  bool bottom_anchored = false;
  bool has_rect = false;
  bool visible = true;
};

NSRect compute_pane_frame(NSRect host_frame, const PaneLayoutState &state,
                          bool is_flipped, CGFloat top_chrome_inset) {
  const CGFloat w =
      MAX(0.0, host_frame.size.width - state.insets.left - state.insets.right);
  // Clamp bottom-anchored output against the editor's top chrome inset (not
  // the stale pre-resize output.insets.top) so shrinking never clips output
  // unnecessarily and never lets output overlap the top toolbar.
  const CGFloat effective_top =
      state.bottom_anchored ? top_chrome_inset : state.insets.top;
  const CGFloat max_h =
      MAX(0.0, host_frame.size.height - effective_top - state.insets.bottom);
  const CGFloat h =
      state.bottom_anchored ? MAX(0.0, MIN(state.fixed_height, max_h)) : max_h;
  const CGFloat x = host_frame.origin.x + state.insets.left;
  CGFloat y = 0.0;
  if (state.bottom_anchored) {
    y = host_frame.origin.y +
        (is_flipped ? (host_frame.size.height - state.insets.bottom - h)
                    : state.insets.bottom);
  } else {
    y = host_frame.origin.y +
        (is_flipped ? state.insets.top
                    : (host_frame.size.height - state.insets.top - h));
  }
  return NSMakeRect(std::round(x), std::round(y), std::round(w), std::round(h));
}

void apply_overlay_scrollbar_style(ScintillaView *view) {
  if (!view || !view.scrollView) {
    return;
  }
  NSScrollView *sv = view.scrollView;
  sv.scrollerStyle = NSScrollerStyleOverlay;
  sv.autohidesScrollers = YES;
  if (sv.verticalScroller) {
    sv.verticalScroller.controlSize = NSControlSizeSmall;
  }
  if (sv.horizontalScroller) {
    sv.horizontalScroller.controlSize = NSControlSizeSmall;
  }
}

bool valid_rect(const SciteRect *rect) noexcept {
  if (!rect) {
    return false;
  }
  constexpr double kMaxCoord = 65536.0;
  return std::isfinite(rect->x) && std::isfinite(rect->y) &&
         std::isfinite(rect->width) && std::isfinite(rect->height) &&
         std::isfinite(rect->viewport_w) && std::isfinite(rect->viewport_h) &&
         rect->x >= -kMaxCoord && rect->x <= kMaxCoord &&
         rect->y >= -kMaxCoord && rect->y <= kMaxCoord &&
         rect->width >= 0.0 && rect->width <= kMaxCoord &&
         rect->height >= 0.0 && rect->height <= kMaxCoord &&
         rect->viewport_w >= 0.0 && rect->viewport_w <= kMaxCoord &&
         rect->viewport_h >= 0.0 && rect->viewport_h <= kMaxCoord;
}

} // namespace

@interface SciteOutputScintillaView : ScintillaView
@property(nonatomic, assign) void *hostCtx;
@property(nonatomic, assign) BOOL hostAlive;
@end

@implementation SciteOutputScintillaView

- (void)performOutputCommand:(NSMenuItem *)sender {
  @try {
    try {
      if (!self.hostAlive || !self.hostCtx || !sender) {
        return;
      }
      auto *impl = static_cast<scite_host::SciTEHostImpl *>(self.hostCtx);
      const int32_t cmd_id = static_cast<int32_t>(sender.tag);
      if (cmd_id == IDM_COPY) {
        [self message:SCI_COPY wParam:0 lParam:0];
      } else if (cmd_id == IDM_SELECTALL) {
        [self message:SCI_SELECTALL wParam:0 lParam:0];
      } else {
        const SciteStatus status = impl->execute_command_id(cmd_id);
        if (status != SCITE_OK) {
          impl->emit_error(status, impl->last_error());
        }
      }
    } catch (...) {
    }
  } @catch (__unused NSException *ex) {
  }
}

- (NSMenu *)menuForEvent:(__unused NSEvent *)theEvent {
  @try {
    try {
      NSMenu *menu = [[NSMenu alloc] initWithTitle:@"Output"];
      const long sel_start = [self message:SCI_GETSELECTIONSTART wParam:0 lParam:0];
      const long sel_end = [self message:SCI_GETSELECTIONEND wParam:0 lParam:0];
      const bool has_sel = sel_end > sel_start;
      const bool wrapped = [self message:SCI_GETWRAPMODE wParam:0 lParam:0] != 0;

      NSMenuItem *copyItem = [[NSMenuItem alloc]
          initWithTitle:@"Copy"
                 action:(has_sel ? @selector(performOutputCommand:) : nil)
          keyEquivalent:@""];
      copyItem.target = self;
      copyItem.tag = IDM_COPY;
      copyItem.enabled = has_sel ? YES : NO;
      [menu addItem:copyItem];

      NSMenuItem *selectAllItem = [[NSMenuItem alloc]
          initWithTitle:@"Select All"
                 action:@selector(performOutputCommand:)
          keyEquivalent:@""];
      selectAllItem.target = self;
      selectAllItem.tag = IDM_SELECTALL;
      [menu addItem:selectAllItem];

      [menu addItem:[NSMenuItem separatorItem]];

      NSMenuItem *wrapItem = [[NSMenuItem alloc]
          initWithTitle:@"Wrap Output"
                 action:@selector(performOutputCommand:)
          keyEquivalent:@""];
      wrapItem.target = self;
      wrapItem.tag = IDM_WRAPOUTPUT;
      wrapItem.state = wrapped ? NSControlStateValueOn : NSControlStateValueOff;
      [menu addItem:wrapItem];

      NSMenuItem *clearItem = [[NSMenuItem alloc]
          initWithTitle:@"Clear Output"
                 action:@selector(performOutputCommand:)
          keyEquivalent:@""];
      clearItem.target = self;
      clearItem.tag = IDM_CLEAROUTPUT;
      [menu addItem:clearItem];

      [menu addItem:[NSMenuItem separatorItem]];

      NSMenuItem *nextMsgItem = [[NSMenuItem alloc]
          initWithTitle:@"Next Message"
                 action:@selector(performOutputCommand:)
          keyEquivalent:@""];
      nextMsgItem.target = self;
      nextMsgItem.tag = IDM_NEXTMSG;
      [menu addItem:nextMsgItem];

      NSMenuItem *prevMsgItem = [[NSMenuItem alloc]
          initWithTitle:@"Previous Message"
                 action:@selector(performOutputCommand:)
          keyEquivalent:@""];
      prevMsgItem.target = self;
      prevMsgItem.tag = IDM_PREVMSG;
      [menu addItem:prevMsgItem];

      return menu;
    } catch (...) {
      return nil;
    }
  } @catch (__unused NSException *ex) {
    return nil;
  }
}

@end

@interface SciteMacHostBridge : NSObject <ScintillaNotificationProtocol> {
@public
  PaneLayoutState _editorLayout;
  PaneLayoutState _outputLayout;
}

@property(nonatomic, weak) NSWindow *window;
@property(nonatomic, weak) NSView *contentView;
@property(nonatomic, weak) NSView *webView;
@property(nonatomic, strong) ScintillaView *editorView;
@property(nonatomic, strong) SciteOutputScintillaView *outputView;

@property(nonatomic, assign) scite_host::NotifyFn notifyFn;
@property(nonatomic, assign) void *notifyCtx;
@property(nonatomic, assign) scite_host::FocusChangedFn focusFn;
@property(nonatomic, assign) void *focusCtx;
@property(nonatomic, assign) BOOL attached;
@property(nonatomic, assign) BOOL observingContentFrame;
@property(nonatomic, assign) BOOL observingFirstResponder;
@property(nonatomic, assign) BOOL observingWindowWillClose;
@property(nonatomic, assign) BOOL editorFocused;
@property(nonatomic, assign) BOOL outputFocused;
@property(nonatomic, assign) BOOL hasEmittedFocus;
@property(nonatomic, assign) ScitePane lastEmittedPane;
@property(nonatomic, assign) BOOL alive;
@property(nonatomic, weak) NSSavePanel *activePanel;

- (BOOL)createViewsWithNotify:(scite_host::NotifyFn)notify ctx:(void *)ctx;
- (void)destroyViews;
- (SciteStatus)attachWindow:(NSWindow *)window webView:(NSView *)webView;
- (SciteStatus)detachWindow;
- (SciteStatus)setPane:(ScitePane)pane
                  rect:(const SciteRect *)rect
               visible:(BOOL)visible;
- (SciteStatus)focusPane:(ScitePane)pane;
- (SciteStatus)presentOpenDialogForHost:(scite_host::SciTEHostImpl *)impl;
- (SciteStatus)presentSaveDialogForHost:(scite_host::SciTEHostImpl *)impl;
- (SciteStatus)presentSavePathDialogWithName:(NSString *)suggestedName
                                    callback:(std::function<void(const char *)>)callback;
- (BOOL)presentSavePathDialogModalWithName:(NSString *)suggestedName
                                   outPath:(std::string &)outPath;
- (scite_host::MessageBoxChoiceKind)presentMessageBox:(NSString *)message
                                                style:(int)style;
- (void)applyLayout;
- (void)installObservers;
- (void)teardownObservers;
- (void)updateFocusFromResponder:(NSResponder *)responder;

@end

@implementation SciteMacHostBridge

- (instancetype)init {
  if ((self = [super init])) {
    _alive = YES;
  }
  return self;
}

- (void)dealloc {
  [self teardownObservers];
  if (_editorView) {
    _editorView.delegate = nil;
  }
  if (_outputView) {
    _outputView.delegate = nil;
  }
}

- (BOOL)createViewsWithNotify:(scite_host::NotifyFn)notify ctx:(void *)ctx {
  self.notifyFn = notify;
  self.notifyCtx = ctx;

  const NSRect initialFrame = NSMakeRect(0.0, 0.0, 800.0, 600.0);
  ScintillaView *editor = [[ScintillaView alloc] initWithFrame:initialFrame];
  SciteOutputScintillaView *output =
      [[SciteOutputScintillaView alloc] initWithFrame:initialFrame];
  if (!editor || !output) {
    return NO;
  }

  // macOS 14+ SDK defaults NSView.clipsToBounds to NO; set YES explicitly.
  editor.clipsToBounds = YES;
  output.clipsToBounds = YES;
  apply_overlay_scrollbar_style(editor);
  apply_overlay_scrollbar_style(output);

  editor.delegate = self;
  output.delegate = self;
  output.hostCtx = ctx;
  output.hostAlive = YES;

  // Match SciTEBase::Notify idFrom expectations (IDM_SRCWIN / IDM_RUNWIN).
  [editor message:SCI_SETIDENTIFIER wParam:IDM_SRCWIN lParam:0];
  [output message:SCI_SETIDENTIFIER wParam:IDM_RUNWIN lParam:0];

  self.editorView = editor;
  self.outputView = output;
  return YES;
}

- (void)destroyViews {
  self.alive = NO;
  [self detachWindow];
  if (self.editorView) {
    self.editorView.delegate = nil;
    self.editorView = nil;
  }
  if (self.outputView) {
    self.outputView.hostAlive = NO;
    self.outputView.hostCtx = nullptr;
    self.outputView.delegate = nil;
    self.outputView = nil;
  }
  self.notifyFn = nullptr;
  self.notifyCtx = nullptr;
  self.focusFn = nullptr;
  self.focusCtx = nullptr;
}

- (void)installObservers {
  NSView *cv = self.contentView;
  if (cv && !self.observingContentFrame) {
    [cv setPostsFrameChangedNotifications:YES];
    [[NSNotificationCenter defaultCenter]
        addObserver:self
           selector:@selector(contentViewFrameDidChange:)
               name:NSViewFrameDidChangeNotification
             object:cv];
    self.observingContentFrame = YES;
  }

  NSWindow *win = self.window;
  if (win && !self.observingWindowWillClose) {
    [[NSNotificationCenter defaultCenter]
        addObserver:self
           selector:@selector(windowWillClose:)
               name:NSWindowWillCloseNotification
             object:win];
    self.observingWindowWillClose = YES;
  }

  if (win && !self.observingFirstResponder) {
    [win addObserver:self
          forKeyPath:@"firstResponder"
             options:NSKeyValueObservingOptionNew
             context:kFirstResponderKVOContext];
    self.observingFirstResponder = YES;
  }
}

- (void)teardownObservers {
  if (self.observingContentFrame) {
    NSView *cv = self.contentView;
    if (cv) {
      [[NSNotificationCenter defaultCenter]
          removeObserver:self
                    name:NSViewFrameDidChangeNotification
                  object:cv];
    } else {
      [[NSNotificationCenter defaultCenter] removeObserver:self
                                                      name:NSViewFrameDidChangeNotification
                                                    object:nil];
    }
    self.observingContentFrame = NO;
  }

  if (self.observingWindowWillClose) {
    NSWindow *win = self.window;
    if (win) {
      [[NSNotificationCenter defaultCenter]
          removeObserver:self
                    name:NSWindowWillCloseNotification
                  object:win];
    } else {
      [[NSNotificationCenter defaultCenter] removeObserver:self
                                                      name:NSWindowWillCloseNotification
                                                    object:nil];
    }
    self.observingWindowWillClose = NO;
  }

  if (self.observingFirstResponder) {
    NSWindow *win = self.window;
    if (win) {
      @try {
        [win removeObserver:self
                 forKeyPath:@"firstResponder"
                    context:kFirstResponderKVOContext];
      } @catch (__unused NSException *ex) {
      }
    }
    self.observingFirstResponder = NO;
  }
}

- (void)windowWillClose:(NSNotification *)note {
  @try {
    try {
      if (note.object == self.window) {
        [self teardownObservers];
      }
    } catch (...) {
    }
  } @catch (__unused NSException *ex) {
  }
}

- (SciteStatus)attachWindow:(NSWindow *)window webView:(NSView *)webView {
  if (!window || !self.editorView || !self.outputView) {
    return SCITE_ERR_INVALID_ARG;
  }
  NSView *cv = [window contentView];
  if (!cv) {
    return SCITE_ERR_INVALID_ARG;
  }

  if (self.attached) {
    [self detachWindow];
  }

  self.window = window;
  self.contentView = cv;
  self.webView = (webView && webView.superview == cv) ? webView : nil;

  // Enforce Classic SciTE light appearance so Dark Mode macOS doesn't draw
  // solid dark legacy scrollbars against the white editor canvas.
  if (@available(macOS 10.14, *)) {
    window.appearance = [NSAppearance appearanceNamed:NSAppearanceNameAqua];
  }

  // Enforce clipsToBounds = YES and slim overlay scrollbars on attach as well.
  self.editorView.clipsToBounds = YES;
  self.outputView.clipsToBounds = YES;
  apply_overlay_scrollbar_style(self.editorView);
  apply_overlay_scrollbar_style(self.outputView);

  if (webView && webView.superview == cv) {
    [cv addSubview:self.editorView positioned:NSWindowAbove relativeTo:webView];
    [cv addSubview:self.outputView positioned:NSWindowAbove relativeTo:webView];
  } else {
    [cv addSubview:self.editorView];
    [cv addSubview:self.outputView];
  }

  [self installObservers];
  self.attached = YES;

  [self applyLayout];
  [self updateFocusFromResponder:window.firstResponder];
  return SCITE_OK;
}

- (SciteStatus)detachWindow {
  // Cancel any active modal sheet before tearing down observers/views.
  NSSavePanel *panel = self.activePanel;
  self.activePanel = nil;
  if (panel) {
    @try {
      if (self.window && panel.sheetParent == self.window) {
        [self.window endSheet:panel returnCode:NSModalResponseCancel];
      } else {
        [panel cancel:nil];
      }
    } @catch (__unused NSException *ex) {
    }
  }

  // Prototype-verified rule: remove NSNotificationCenter and firstResponder KVO
  // observers BEFORE calling removeFromSuperview.
  [self teardownObservers];

  if (self.editorView && self.editorView.superview != nil) {
    [self.editorView removeFromSuperview];
  }
  if (self.outputView && self.outputView.superview != nil) {
    [self.outputView removeFromSuperview];
  }

  self.window = nil;
  self.contentView = nil;
  self.webView = nil;
  self.editorFocused = NO;
  self.outputFocused = NO;
  self.hasEmittedFocus = NO;
  self.lastEmittedPane = SCITE_PANE_NONE;
  self.attached = NO;
  return SCITE_OK;
}

- (void)applyPaneView:(ScintillaView *)view
               layout:(const PaneLayoutState &)layout
               bounds:(NSRect)bounds
            isFlipped:(BOOL)isFlipped
       topChromeInset:(CGFloat)topChromeInset {
  if (!view) {
    return;
  }
  [view setHidden:(layout.visible ? NO : YES)];
  if (!layout.has_rect) {
    return;
  }
  const NSRect target =
      compute_pane_frame(bounds, layout, isFlipped, topChromeInset);
  [view setFrame:target];
}

- (void)applyLayout {
  NSView *cv = self.contentView;
  if (!cv) {
    return;
  }
  // Measure relative to NSWindow.contentLayoutRect converted into contentView
  // coords: on macOS 26 Tahoe with fullSizeContentView/Tauri, both
  // contentView.bounds and WKWebView.frame include the titlebar (e.g. +32pt),
  // while CSS window.innerHeight matches contentLayoutRect (below titlebar).
  NSWindow *win = self.window;
  NSRect hostFrame = cv.bounds;
  if (win) {
    const NSRect layoutRect = [cv convertRect:win.contentLayoutRect fromView:nil];
    if (layoutRect.size.width > 0.0 && layoutRect.size.height > 0.0) {
      hostFrame = layoutRect;
    }
  }
  const BOOL isFlipped = [cv isFlipped];
  const CGFloat topChromeInset =
      _editorLayout.has_rect ? _editorLayout.insets.top : 0.0;

  [CATransaction begin];
  [CATransaction setDisableActions:YES];
  [self applyPaneView:self.editorView
                 layout:_editorLayout
                 bounds:hostFrame
              isFlipped:isFlipped
         topChromeInset:topChromeInset];
  [self applyPaneView:self.outputView
                 layout:_outputLayout
                 bounds:hostFrame
              isFlipped:isFlipped
         topChromeInset:topChromeInset];
  apply_overlay_scrollbar_style(self.editorView);
  apply_overlay_scrollbar_style(self.outputView);
  [CATransaction commit];
}

- (SciteStatus)setPane:(ScitePane)pane
                  rect:(const SciteRect *)rect
               visible:(BOOL)visible {
  if (!valid_rect(rect)) {
    return SCITE_ERR_INVALID_ARG;
  }
  PaneLayoutState *state = nullptr;
  if (pane == SCITE_PANE_EDITOR) {
    state = &_editorLayout;
  } else if (pane == SCITE_PANE_OUTPUT) {
    state = &_outputLayout;
  } else {
    return SCITE_ERR_INVALID_ARG;
  }

  double viewportW = rect->viewport_w;
  double viewportH = rect->viewport_h;
  if ((viewportW <= 0.0 || viewportH <= 0.0) && self.contentView != nil) {
    const NSRect bounds = self.contentView.bounds;
    if (viewportW <= 0.0) {
      viewportW = bounds.size.width;
    }
    if (viewportH <= 0.0) {
      viewportH = bounds.size.height;
    }
  }

  const double left = MAX(0.0, rect->x);
  const double top = MAX(0.0, rect->y);
  const double right = MAX(0.0, viewportW - (rect->x + rect->width));
  const double bottom = MAX(0.0, viewportH - (rect->y + rect->height));
  state->insets = NSEdgeInsetsMake(top, left, bottom, right);
  state->fixed_height = MAX(0.0, rect->height);
  state->has_rect = true;
  state->visible = (visible == YES);
  // Only bottom-anchor output when stacked below editor (Bottom mode),
  // not when side-by-side (Right vertical split mode).
  if (pane == SCITE_PANE_OUTPUT) {
    state->bottom_anchored =
        _editorLayout.has_rect ? (top > _editorLayout.insets.top + 1.0) : true;
  } else {
    state->bottom_anchored = false;
    if (_outputLayout.has_rect) {
      _outputLayout.bottom_anchored = (_outputLayout.insets.top > top + 1.0);
    }
  }

  [self applyLayout];
  if (std::getenv("SCITE_DEBUG_LAYOUT") != nullptr) {
    NSView *cv = self.contentView;
    NSWindow *win = self.window;
    NSRect lr = (cv && win) ? [cv convertRect:win.contentLayoutRect fromView:nil]
                            : NSZeroRect;
    NSRect ef = self.editorView ? self.editorView.frame : NSZeroRect;
    NSRect of = self.outputView ? self.outputView.frame : NSZeroRect;
    fprintf(stderr,
            "[scite++ layout] pane=%d rect=(%.0f,%.0f,%.0f,%.0f) vp=(%.0f,%.0f) "
            "bounds=(%.0f,%.0f) clr=(%.0f,%.0f,%.0f,%.0f) "
            "ed=(%.0f,%.0f,%.0f,%.0f) out=(%.0f,%.0f,%.0f,%.0f)\n",
            static_cast<int>(pane), rect->x, rect->y, rect->width, rect->height,
            viewportW, viewportH, cv ? cv.bounds.size.width : 0.0,
            cv ? cv.bounds.size.height : 0.0, lr.origin.x, lr.origin.y,
            lr.size.width, lr.size.height, ef.origin.x, ef.origin.y,
            ef.size.width, ef.size.height, of.origin.x, of.origin.y,
            of.size.width, of.size.height);
  }
  return SCITE_OK;
}

- (SciteStatus)focusPane:(ScitePane)pane {
  ScintillaView *target = nil;
  if (pane == SCITE_PANE_EDITOR) {
    target = self.editorView;
  } else if (pane == SCITE_PANE_OUTPUT) {
    target = self.outputView;
  } else {
    return SCITE_ERR_INVALID_ARG;
  }
  if (!target) {
    return SCITE_ERR_INTERNAL;
  }

  self.editorFocused = (pane == SCITE_PANE_EDITOR);
  self.outputFocused = (pane == SCITE_PANE_OUTPUT);

  if (self.window) {
    [self.window makeFirstResponder:[target content]];
  }
  return SCITE_OK;
}

- (void)contentViewFrameDidChange:(__unused NSNotification *)note {
  @try {
    try {
      if (![NSThread isMainThread] || !self.alive) {
        return;
      }
      [self applyLayout];
    } catch (...) {
    }
  } @catch (__unused NSException *ex) {
  }
}

- (void)updateFocusFromResponder:(NSResponder *)responder {
  @try {
    try {
      BOOL isEditor = NO;
      BOOL isOutput = NO;
      if ([responder isKindOfClass:[NSView class]]) {
        NSView *v = (NSView *)responder;
        if (self.editorView != nil &&
            (v == self.editorView || [v isDescendantOf:self.editorView])) {
          isEditor = YES;
        } else if (self.outputView != nil &&
                   (v == self.outputView || [v isDescendantOf:self.outputView])) {
          isOutput = YES;
        }
      }
      self.editorFocused = isEditor;
      self.outputFocused = isOutput;
      ScitePane nextPane = isEditor ? SCITE_PANE_EDITOR
                                    : (isOutput ? SCITE_PANE_OUTPUT : SCITE_PANE_NONE);
      if (self.alive && self.focusFn &&
          (!self.hasEmittedFocus || nextPane != self.lastEmittedPane)) {
        self.hasEmittedFocus = YES;
        self.lastEmittedPane = nextPane;
        self.focusFn(self.focusCtx, nextPane);
      }
    } catch (...) {
    }
  } @catch (__unused NSException *ex) {
  }
}

- (void)observeValueForKeyPath:(NSString *)keyPath
                      ofObject:(id)object
                        change:(NSDictionary<NSKeyValueChangeKey, id> *)change
                       context:(void *)context {
  @try {
    try {
      if (context == kFirstResponderKVOContext && object == self.window &&
          [keyPath isEqualToString:@"firstResponder"]) {
        NSResponder *fr = change[NSKeyValueChangeNewKey];
        if (fr == (id)[NSNull null]) {
          fr = nil;
        }
        [self updateFocusFromResponder:fr];
        return;
      }
      [super observeValueForKeyPath:keyPath
                           ofObject:object
                             change:change
                            context:context];
    } catch (...) {
    }
  } @catch (__unused NSException *ex) {
  }
}

- (void)notification:(SCNotification *)notification {
  @try {
    try {
      if (!self.alive || !notification || !self.notifyFn) {
        return;
      }
      self.notifyFn(self.notifyCtx, notification);
    } catch (...) {
    }
  } @catch (__unused NSException *ex) {
  }
}

- (SciteStatus)presentOpenDialogForHost:(scite_host::SciTEHostImpl *)impl {
  if (!impl) {
    return SCITE_ERR_INVALID_ARG;
  }
  NSOpenPanel *panel = [NSOpenPanel openPanel];
  panel.canChooseFiles = YES;
  panel.canChooseDirectories = NO;
  panel.allowsMultipleSelection = NO;

  __weak SciteMacHostBridge *weakSelf = self;
  auto handleResult = ^(NSModalResponse result) {
    @try {
      try {
        SciteMacHostBridge *strongSelf = weakSelf;
        if (strongSelf && strongSelf.activePanel == panel) {
          strongSelf.activePanel = nil;
        }
        if (!strongSelf || !strongSelf.alive || !strongSelf.attached) {
          return;
        }
        if (result == NSModalResponseOK && panel.URL != nil &&
            panel.URL.isFileURL) {
          const char *utf8 = panel.URL.path.UTF8String;
          if (utf8 && utf8[0] != '\0') {
            SciteStatus st = impl->open_path(utf8);
            if (st != SCITE_OK) {
              impl->emit_error(st, impl->last_error());
            }
          }
        }
        if (strongSelf.window && strongSelf.editorView) {
          [strongSelf.window makeFirstResponder:[strongSelf.editorView content]];
        }
      } catch (...) {
      }
    } @catch (__unused NSException *ex) {
    }
  };

  self.activePanel = panel;
  if (self.window && self.window.isVisible) {
    [panel beginSheetModalForWindow:self.window
                  completionHandler:handleResult];
  } else {
    handleResult([panel runModal]);
  }
  return SCITE_OK;
}

- (SciteStatus)presentSaveDialogForHost:(scite_host::SciTEHostImpl *)impl {
  if (!impl) {
    return SCITE_ERR_INVALID_ARG;
  }
  NSSavePanel *panel = [NSSavePanel savePanel];
  panel.canCreateDirectories = YES;

  __weak SciteMacHostBridge *weakSelf = self;
  auto handleResult = ^(NSModalResponse result) {
    @try {
      try {
        SciteMacHostBridge *strongSelf = weakSelf;
        if (strongSelf && strongSelf.activePanel == panel) {
          strongSelf.activePanel = nil;
        }
        if (!strongSelf || !strongSelf.alive || !strongSelf.attached) {
          return;
        }
        if (result == NSModalResponseOK && panel.URL != nil &&
            panel.URL.isFileURL) {
          const char *utf8 = panel.URL.path.UTF8String;
          if (utf8 && utf8[0] != '\0') {
            SciteStatus st = impl->save_as_path(utf8);
            if (st != SCITE_OK) {
              impl->emit_error(st, impl->last_error());
            }
          }
        }
        if (strongSelf.window && strongSelf.editorView) {
          [strongSelf.window makeFirstResponder:[strongSelf.editorView content]];
        }
      } catch (...) {
      }
    } @catch (__unused NSException *ex) {
    }
  };

  self.activePanel = panel;
  if (self.window && self.window.isVisible) {
    [panel beginSheetModalForWindow:self.window
                  completionHandler:handleResult];
  } else {
    handleResult([panel runModal]);
  }
  return SCITE_OK;
}

- (SciteStatus)presentSavePathDialogWithName:(NSString *)suggestedName
                                    callback:(std::function<void(const char *)>)callback {
  if (!callback) {
    return SCITE_ERR_INVALID_ARG;
  }
  NSSavePanel *panel = [NSSavePanel savePanel];
  panel.canCreateDirectories = YES;
  if (suggestedName && suggestedName.length > 0) {
    panel.nameFieldStringValue = suggestedName;
  }

  auto sharedCallback =
      std::make_shared<std::function<void(const char *)>>(std::move(callback));
  __weak SciteMacHostBridge *weakSelf = self;
  auto handleResult = ^(NSModalResponse result) {
    @try {
      try {
        SciteMacHostBridge *strongSelf = weakSelf;
        if (strongSelf && strongSelf.activePanel == panel) {
          strongSelf.activePanel = nil;
        }
        if (!strongSelf || !strongSelf.alive || !strongSelf.attached) {
          return;
        }
        if (result == NSModalResponseOK && panel.URL != nil &&
            panel.URL.isFileURL) {
          const char *utf8 = panel.URL.path.UTF8String;
          if (utf8 && utf8[0] != '\0') {
            (*sharedCallback)(utf8);
          }
        }
        if (strongSelf.window && strongSelf.editorView) {
          [strongSelf.window makeFirstResponder:[strongSelf.editorView content]];
        }
      } catch (...) {
      }
    } @catch (__unused NSException *ex) {
    }
  };

  self.activePanel = panel;
  if (self.window && self.window.isVisible) {
    [panel beginSheetModalForWindow:self.window
                  completionHandler:handleResult];
  } else {
    handleResult([panel runModal]);
  }
  return SCITE_OK;
}

- (BOOL)presentSavePathDialogModalWithName:(NSString *)suggestedName
                                   outPath:(std::string &)outPath {
  outPath.clear();
  @try {
    try {
      if (!self.alive || !self.attached) {
        return NO;
      }
      NSSavePanel *panel = [NSSavePanel savePanel];
      panel.canCreateDirectories = YES;
      if (suggestedName && suggestedName.length > 0) {
        panel.nameFieldStringValue = suggestedName;
      }
      self.activePanel = panel;
      NSModalResponse result = NSModalResponseCancel;
      @try {
        result = [panel runModal];
      } @finally {
        if (self.activePanel == panel) {
          self.activePanel = nil;
        }
      }
      if (!self.alive || !self.attached) {
        return NO;
      }
      BOOL ok = NO;
      if (result == NSModalResponseOK && panel.URL != nil &&
          panel.URL.isFileURL) {
        const char *utf8 = panel.URL.path.UTF8String;
        if (utf8 && utf8[0] != '\0') {
          outPath.assign(utf8);
          ok = YES;
        }
      }
      if (self.window && self.editorView) {
        [self.window makeFirstResponder:[self.editorView content]];
      }
      return ok;
    } catch (...) {
      outPath.clear();
      return NO;
    }
  } @catch (__unused NSException *ex) {
    outPath.clear();
    return NO;
  }
}

- (scite_host::MessageBoxChoiceKind)presentMessageBox:(NSString *)message
                                                style:(int)style {
  const int buttonStyle = style & 0x0F;
  const scite_host::MessageBoxChoiceKind failSafe =
      (buttonStyle == 3)
          ? scite_host::MessageBoxChoiceKind::cancel
          : ((buttonStyle == 4) ? scite_host::MessageBoxChoiceKind::no
                                : scite_host::MessageBoxChoiceKind::ok);
  @try {
    try {
      NSAlert *alert = [[NSAlert alloc] init];
      alert.messageText = @"SciTE++";
      alert.informativeText = message ? message : @"";
      if ((style & 0x30) == 0x30) {
        alert.alertStyle = NSAlertStyleWarning;
      } else {
        alert.alertStyle = NSAlertStyleInformational;
      }
      if (buttonStyle == 3) { // mbsYesNoCancel
        [alert addButtonWithTitle:@"Yes"];
        [alert addButtonWithTitle:@"No"];
        [alert addButtonWithTitle:@"Cancel"];
        const NSModalResponse resp = [alert runModal];
        if (resp == NSAlertFirstButtonReturn) {
          return scite_host::MessageBoxChoiceKind::yes;
        }
        if (resp == NSAlertSecondButtonReturn) {
          return scite_host::MessageBoxChoiceKind::no;
        }
        return scite_host::MessageBoxChoiceKind::cancel;
      }
      if (buttonStyle == 4) { // mbsYesNo
        [alert addButtonWithTitle:@"Yes"];
        [alert addButtonWithTitle:@"No"];
        const NSModalResponse resp = [alert runModal];
        return (resp == NSAlertFirstButtonReturn)
                   ? scite_host::MessageBoxChoiceKind::yes
                   : scite_host::MessageBoxChoiceKind::no;
      }
      [alert addButtonWithTitle:@"OK"];
      [alert runModal];
      return scite_host::MessageBoxChoiceKind::ok;
    } catch (...) {
      return failSafe;
    }
  } @catch (__unused NSException *ex) {
    return failSafe;
  }
}

@end

namespace scite_host {

namespace {

class MacOSPlatformBackend final : public PlatformBackend {
public:
  MacOSPlatformBackend() : alive_(std::make_shared<std::atomic<bool>>(true)) {}

  ~MacOSPlatformBackend() override {
    alive_->store(false);
    destroy_views();
  }

  bool create_views(NotifyFn notify, void *ctx, GUI::ScintillaWindow &wEditor,
                    GUI::ScintillaWindow &wOutput) override {
    @autoreleasepool {
      @try {
        bridge_ = [[SciteMacHostBridge alloc] init];
        if (!bridge_ || ![bridge_ createViewsWithNotify:notify ctx:ctx]) {
          bridge_ = nil;
          return false;
        }
        bridge_.focusFn = focus_fn_;
        bridge_.focusCtx = focus_ctx_;
        wEditor.SetScintilla((__bridge void *)bridge_.editorView);
        wOutput.SetScintilla((__bridge void *)bridge_.outputView);
        return wEditor.CanCall() && wOutput.CanCall();
      } @catch (__unused NSException *ex) {
        bridge_ = nil;
        return false;
      }
    }
  }

  void destroy_views() noexcept override {
    alive_->store(false);
    @autoreleasepool {
      @try {
        if (bridge_) {
          [bridge_ destroyViews];
          bridge_ = nil;
        }
      } @catch (__unused NSException *ex) {
        bridge_ = nil;
      }
    }
  }

  SciteStatus attach(const ScitePlatformWindow *window) override {
    if (!window) {
      return SCITE_ERR_INVALID_ARG;
    }
    if (window->kind != SCITE_PLATFORM_MACOS) {
      return SCITE_ERR_UNSUPPORTED;
    }
    if (!window->handle.macos.ns_window) {
      return SCITE_ERR_INVALID_ARG;
    }
    if (!bridge_) {
      return SCITE_ERR_INTERNAL;
    }
    @autoreleasepool {
      @try {
        NSWindow *nsWin = (__bridge NSWindow *)window->handle.macos.ns_window;
        NSView *webView = window->handle.macos.wk_webview
                              ? (__bridge NSView *)window->handle.macos.wk_webview
                              : nil;
        return [bridge_ attachWindow:nsWin webView:webView];
      } @catch (__unused NSException *ex) {
        return SCITE_ERR_INTERNAL;
      }
    }
  }

  SciteStatus detach() override {
    if (!bridge_) {
      return SCITE_OK;
    }
    @autoreleasepool {
      @try {
        return [bridge_ detachWindow];
      } @catch (__unused NSException *ex) {
        return SCITE_ERR_INTERNAL;
      }
    }
  }

  SciteStatus set_pane_rect(ScitePane pane, const SciteRect *rect,
                            bool visible) override {
    if (!bridge_) {
      return SCITE_ERR_INTERNAL;
    }
    @autoreleasepool {
      @try {
        return [bridge_ setPane:pane rect:rect visible:(visible ? YES : NO)];
      } @catch (__unused NSException *ex) {
        return SCITE_ERR_INTERNAL;
      }
    }
  }

  SciteStatus focus_pane(ScitePane pane) override {
    if (!bridge_) {
      return SCITE_ERR_INTERNAL;
    }
    @autoreleasepool {
      @try {
        return [bridge_ focusPane:pane];
      } @catch (__unused NSException *ex) {
        return SCITE_ERR_INTERNAL;
      }
    }
  }

  void post_on_main_thread(int cmd, Worker *pWorker,
                           SciTEBase *owner) override {
    if (!owner) {
      return;
    }
    std::shared_ptr<std::atomic<bool>> alive = alive_;
    dispatch_async(dispatch_get_main_queue(), ^{
      // pWorker is owned by Buffer::pFileWorker (std::unique_ptr<FileWorker>);
      // do not delete it here if the host is tearing down.
      if (!alive->load()) {
        return;
      }
      @try {
        try {
          owner->WorkerCommand(cmd, pWorker);
        } catch (...) {
        }
      } @catch (__unused NSException *ex) {
      }
    });
  }

  void post_main_thread_task(std::function<void()> task) override {
    if (!task) {
      return;
    }
    std::shared_ptr<std::atomic<bool>> alive = alive_;
    auto shared_task =
        std::make_shared<std::function<void()>>(std::move(task));
    dispatch_async(dispatch_get_main_queue(), ^{
      if (!alive->load(std::memory_order_acquire)) {
        return;
      }
      @autoreleasepool {
        @try {
          try {
            (*shared_task)();
          } catch (...) {
          }
        } @catch (__unused NSException *ex) {
        }
      }
    });
  }

  bool is_main_thread() const noexcept override {
    return [NSThread isMainThread] == YES;
  }

  void set_focus_callback(FocusChangedFn fn, void *ctx) override {
    focus_fn_ = fn;
    focus_ctx_ = ctx;
    if (bridge_) {
      bridge_.focusFn = fn;
      bridge_.focusCtx = ctx;
    }
  }

  std::string default_app_data_dir() const override {
    return platform_default_scite_app_dir();
  }

  SciteStatus open_dialog(SciTEBase *owner) override {
    if (!bridge_ || !owner) {
      return SCITE_ERR_INVALID_ARG;
    }
    auto *impl = dynamic_cast<SciTEHostImpl *>(owner);
    if (!impl) {
      return SCITE_ERR_INVALID_ARG;
    }
    @autoreleasepool {
      @try {
        return [bridge_ presentOpenDialogForHost:impl];
      } @catch (__unused NSException *ex) {
        return SCITE_ERR_INTERNAL;
      }
    }
  }

  SciteStatus save_dialog(SciTEBase *owner) override {
    if (!bridge_ || !owner) {
      return SCITE_ERR_INVALID_ARG;
    }
    auto *impl = dynamic_cast<SciTEHostImpl *>(owner);
    if (!impl) {
      return SCITE_ERR_INVALID_ARG;
    }
    @autoreleasepool {
      @try {
        return [bridge_ presentSaveDialogForHost:impl];
      } @catch (__unused NSException *ex) {
        return SCITE_ERR_INTERNAL;
      }
    }
  }

  SciteStatus
  save_path_dialog(SciTEBase *owner, const std::string &suggested_name,
                   std::function<void(const char *path_utf8)> on_selected) override {
    if (!bridge_ || !owner || !on_selected) {
      return SCITE_ERR_INVALID_ARG;
    }
    @autoreleasepool {
      @try {
        NSString *name = [NSString stringWithUTF8String:suggested_name.c_str()];
        return [bridge_ presentSavePathDialogWithName:name
                                             callback:std::move(on_selected)];
      } @catch (__unused NSException *ex) {
        return SCITE_ERR_INTERNAL;
      }
    }
  }

  bool save_path_dialog_modal(SciTEBase *owner,
                              const std::string &suggested_name,
                              std::string &out_path_utf8) override {
    out_path_utf8.clear();
    if (!bridge_ || !owner) {
      return false;
    }
    @autoreleasepool {
      @try {
        try {
          NSString *name = [NSString stringWithUTF8String:suggested_name.c_str()];
          return [bridge_ presentSavePathDialogModalWithName:name
                                                     outPath:out_path_utf8] == YES;
        } catch (...) {
          out_path_utf8.clear();
          return false;
        }
      } @catch (__unused NSException *ex) {
        out_path_utf8.clear();
        return false;
      }
    }
  }

  MessageBoxChoiceKind message_box(const std::string &message_utf8,
                                   int style) override {
    if (!bridge_) {
      const int buttonStyle = style & 0x0F;
      return (buttonStyle == 3)
                 ? MessageBoxChoiceKind::cancel
                 : ((buttonStyle == 4) ? MessageBoxChoiceKind::no
                                       : MessageBoxChoiceKind::ok);
    }
    @autoreleasepool {
      @try {
        NSString *msg = [NSString stringWithUTF8String:message_utf8.c_str()];
        return [bridge_ presentMessageBox:msg style:style];
      } @catch (__unused NSException *ex) {
        const int buttonStyle = style & 0x0F;
        return (buttonStyle == 3)
                   ? MessageBoxChoiceKind::cancel
                   : ((buttonStyle == 4) ? MessageBoxChoiceKind::no
                                         : MessageBoxChoiceKind::ok);
      }
    }
  }

private:
  std::shared_ptr<std::atomic<bool>> alive_;
  SciteMacHostBridge *bridge_ = nil;
  FocusChangedFn focus_fn_ = nullptr;
  void *focus_ctx_ = nullptr;
};

} // namespace

std::unique_ptr<PlatformBackend> create_platform_backend() {
  return std::make_unique<MacOSPlatformBackend>();
}

} // namespace scite_host
