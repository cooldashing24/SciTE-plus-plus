# Tauri 2 macOS `NSView` Embedding Mechanics (Wayfinder Ticket #3)

**Project:** `cooldashing24/SciTE-plus-plus` (SciTE Community Edition)  
**Scope:** Primary-source investigation of embedding Scintilla's Cocoa `NSView` (`ScintillaView`) inside or alongside a Tauri 2 macOS window without routing keystrokes or document buffers through WebView/Rust IPC.  
**Context:** Aligned with [ADR 0001](file:///Users/vishnudamwala/Development/Projects/MeshWorldLabs/SciTE/docs/adr/0001-native-scintilla-host-in-tauri.md), [ADR 0002](file:///Users/vishnudamwala/Development/Projects/MeshWorldLabs/SciTE/docs/adr/0002-reuse-scite-application-layer.md), [PRODUCT.md](file:///Users/vishnudamwala/Development/Projects/MeshWorldLabs/SciTE/PRODUCT.md), and [GLOSSARY.md](file:///Users/vishnudamwala/Development/Projects/MeshWorldLabs/SciTE/GLOSSARY.md).

> **Version & API note:** Tauri 2 transitioned from the legacy `cocoa`/`objc` crates to the `objc2` ecosystem (`objc2`, `objc2-app-kit`, `objc2-web-kit`). Because [`PlatformWebview`](https://docs.rs/tauri/latest/tauri/webview/struct.PlatformWebview.html) exposes raw pointers (`*mut c_void`) whose underlying `objc2` crate versions may change across minor Tauri releases, [Tauri's `with_webview` documentation](https://docs.rs/tauri/latest/tauri/webview/struct.WebviewWindow.html) recommends pinning Tauri to a specific minor version if you rely heavily on native handles.

---

## 1. Hosting Topologies for a Native Cocoa `NSView` in Tauri 2

### 1.1 Available Native Handles in Tauri 2

Under the hood on macOS, `tao` creates an `NSWindow` (`TaoWindow`) whose root `contentView` is `TaoView`, a custom `NSView` subclass ([`tauri-apps/tao` `view.rs` issue context](https://github.com/tauri-apps/tao/tree/dev/src/platform_impl/macos)). `wry` instantiates `WryWebView` (a custom subclass of `WKWebView` under [`tauri-apps/wry/tree/dev/src/wkwebview`](https://github.com/tauri-apps/wry/tree/dev/src/wkwebview)) and attaches it as a subview of the window's `contentView` via `addSubview:`.

Tauri 2 exposes these handles on macOS via:

- **[`WebviewWindow::with_webview`](https://docs.rs/tauri/latest/tauri/webview/struct.WebviewWindow.html)** (requires the `wry` feature, enabled by default on desktop):
  ```rust
  pub fn with_webview<F: FnOnce(PlatformWebview) + Send + 'static>(
      &self,
      f: F,
  ) -> Result<()>
  ```
  The closure is guaranteed to execute on the **main thread** ([Tauri `docs.rs`](https://docs.rs/tauri/latest/tauri/webview/struct.WebviewWindow.html)). Inside the closure, [`PlatformWebview`](https://docs.rs/tauri/latest/tauri/webview/struct.PlatformWebview.html) provides:
  - `webview.ns_window() -> *mut std::ffi::c_void` — raw pointer to the host `NSWindow`.
  - `webview.inner() -> *mut std::ffi::c_void` — raw pointer to the `WKWebView` (`WryWebView`).
  - `webview.controller() -> *mut std::ffi::c_void` — raw pointer to `WKUserContentController`.
- **[`Window::ns_window()` / `WebviewWindow::ns_window()`](https://docs.rs/tauri/latest/tauri/webview/struct.WebviewWindow.html)** — returns the raw `*mut std::ffi::c_void` pointer to `NSWindow` (cast to `objc2_app_kit::NSWindow` on macOS).
- **[`Window::add_child`](https://docs.rs/tauri/latest/tauri/window/struct.Window.html)** (gated behind Cargo feature `unstable`, desktop only) — adds one or more child `WKWebView` instances via `WebviewBuilder` directly to a bare `tauri::Window` at explicit `LogicalPosition`/`PhysicalPosition` and `LogicalSize`/`PhysicalSize` rects, with optional `.auto_resize()`.

### 1.2 Scintilla's Cocoa View Architecture

In upstream Scintilla's Cocoa port ([`cocoa/ScintillaView.mm`](https://sourceforge.net/p/scintilla/code/ci/default/tree/cocoa/ScintillaView.mm), [Scintilla Cocoa history/docs](https://www.scintilla.org/ScintillaHistory.html)), the public `ScintillaView : NSView` class encapsulates the C++ backend (`ScintillaCocoa`) and hides internal headers (`Platform.h`, `ScintillaCocoa.h`). Internally it composes:

- `SCIScrollView` (subclass of [`NSScrollView`](https://developer.apple.com/documentation/appkit/nsscrollview)) — manages scroll bars, ruler/margin layout tiling via an overridden `tile` method, and scroll wheel handling.
- `SCIContentView` (internal `NSView` subclass acting as the document view inside `SCIScrollView`) — overrides `isFlipped` to return `YES`, implements `acceptsFirstResponder` (`YES`), adopts `<NSTextInputClient>`, handles `keyDown:`, `copy:`, `cut:`, `paste:`, `validateUserInterfaceItem:`, and forwards drag-and-drop (`NSDraggingDestination`) to `mOwner.backend`.
- `SCIMarginView` — renders line numbers, markers, and folding indicators alongside the text area.

Because `ScintillaView` owns the document buffer, key handling, rendering, selection, scrolling, and pasteboard directly inside Objective-C++ / C++, **keystrokes and document buffers never cross WebView or Rust IPC** once `ScintillaView` is hosted in the window's native AppKit view tree and holds first responder status.

### 1.3 Comparison of Hosting Topologies

| Topology | How it attaches | Zero keystroke/buffer IPC? | HTML overlay / modal airspace | Recommended role |
| :--- | :--- | :--- | :--- | :--- |
| **A. Sibling subview above full-window `WKWebView`** | Obtain `NSWindow.contentView` (`TaoView`) via `with_webview` and call [`addSubview:positioned:relativeTo:`](https://developer.apple.com/documentation/appkit/nsview/addsubview(_:positioned:relativeto:)) with `NSWindowAbove` relative to `WryWebView`, positioning `ScintillaView`'s frame over a React-reserved rect. | **Yes** | **Poor** — `ScintillaView` permanently covers DOM modals, dropdowns, context menus, and tooltips that overlap its rect. | **Best for Milestone 2 throwaway prototype** to prove embedding, coordinates, focus, keyboard, IME, clipboard, DnD, and scrolling quickly. |
| **B. Multi-webview split chrome (`tauri::Window` + `add_child`)** | Create a bare `tauri::Window` (`unstable` feature), mount separate React `WKWebView` regions for chrome (top tab/toolbar strip, optional left sidebar, bottom output/status pane), and place `ScintillaView` as a **non-overlapping sibling** in `contentView`. | **Yes** | **Good for persistent chrome; still constrained for cross-pane popovers/modals** — use native `NSMenu`, sheets, `NSPopover`, or `NSAlert` for overlays that must float over the editor. | **Strongest candidate for production Classic SciTE Mode** if `unstable` multi-webview stability proves acceptable on macOS/Windows/Linux (see `#8676` focus risk below). |
| **C. Transparent full-window `WKWebView` above `ScintillaView`** | Place `ScintillaView` *below* `WryWebView` and make `WKWebView` transparent via private KVC key `drawsBackground = NO` (used by `wry` v0.54.2+ under the `transparent` feature; see [Tauri/wry changelog](https://tauri.app/release/)). | **Degraded** | **Appears solved visually, breaks input** — `WKWebView` intercepts hits, cursors, drag-and-drop, and scroll events unless custom `hitTest:` / event forwarding proxies everything. | **Avoid** — depends on undocumented KVC key (`drawsBackground`, historically caused `setValue:forUndefinedKey:` crashes on older macOS) and breaks native editor interaction semantics. |
| **D. Child `NSWindow` (`addChildWindow:ordered:`)** | Host either `ScintillaView` or transient HTML overlays inside a borderless transparent `NSWindow` attached via [`addChildWindow(_:ordered:)`](https://developer.apple.com/documentation/appkit/nswindow/addchildwindow(_:ordered:)) (`.above`). | **Yes** (if editor is in child window) | **Solves z-order visually for overlays**, at high window-management cost. | **Fallback only** (e.g., for floating command palette/popover if native AppKit UI is insufficient). Introduces Spaces, Mission Control, Stage Manager, fullscreen, shadow, focus-split, and resize-sync hazards (see §2.8). |

---

## 2. Exact APIs, Pitfalls, and Failure Modes

### 2.1 Frame / Coordinate Conversion, HiDPI, Titlebar, and Clipping

**Primary APIs**
- [`NSView.isFlipped`](https://developer.apple.com/documentation/appkit/nsview/1483532-isflipped) — default `false` (origin bottom-left, +Y up). DOM/CSS and Tauri's `LogicalPosition`/`LogicalSize` use origin **top-left, +Y down**.
- [`NSView.convertRectToBacking(_:)`](https://developer.apple.com/documentation/appkit/nsview/convertrecttobacking(_:)) / `backingScaleFactor` — AppKit frames and DOM CSS pixels are both in **logical points** (1 CSS px ≈ 1 AppKit pt on standard 100% zoom). Only physical pixel APIs (`PhysicalPosition`/`PhysicalSize` or Metal/CG backing stores) require scaling by `backingScaleFactor`.
- [`NSWindow.contentLayoutRect`](https://developer.apple.com/documentation/appkit/nswindow/contentlayoutrect) — returns the unobstructed content area in window coordinates (accounting for titlebar/toolbar when not full-size).
- Tauri 2 custom titlebar options ([`TitleBarStyle::Overlay`](https://docs.rs/tauri/latest/tauri/), `hidden_title(true)`, `traffic_light_position(LogicalPosition)`). Note: `traffic_light_position` requires `decorations(true)` and `TitleBarStyle::Overlay` ([Tauri docs](https://v2.tauri.app/reference/config/)).
- [`NSView.clipsToBounds`](https://developer.apple.com/documentation/appkit/nsview/clipstobounds) — **macOS 14 (Sonoma) default change**.

**Known pitfalls / failure modes**
1. **Bottom-left vs. top-left Y-axis inversion:** `TaoView` (`contentView`) is non-flipped by default (`isFlipped == false`). When placing `ScintillaView` using a DOM `getBoundingClientRect()` `{ x, y, width, height }`, compute:
   ```text
   ns_y = contentView.bounds.height - (dom_y + dom_height)
   ns_frame = NSMakeRect(dom_x, ns_y, dom_width, dom_height)
   ```
   (Inside Scintilla itself, `SCIContentView` returns `isFlipped = YES` for top-down text rendering; the outer `ScintillaView` frame inside `contentView` still follows `contentView`'s coordinate system.)
2. **macOS 14+ `clipsToBounds` defaults to `false`:** For binaries linked against macOS 14 SDK or later, [`NSView.clipsToBounds`](https://developer.apple.com/documentation/appkit/nsview/clipstobounds) defaults to `false` ([AppKit Release Notes / `NSView.clipsToBounds`](https://developer.apple.com/documentation/appkit/nsview/clipstobounds)). Shrinking a container's frame to zero or positioning subviews partially outside bounds will **not** hide overflow unless `clipsToBounds = true` or `isHidden = true` is explicitly set. `dirtyRect` in `draw(_:)` can also exceed `self.bounds`, so custom views must fill `self.bounds`, not `dirtyRect`.
3. **Titlebar / traffic-light offset drift:** With `TitleBarStyle::Overlay`, `WryWebView` spans behind the traffic lights and titlebar area. If `ScintillaView` uses `contentLayoutRect` while React uses `getBoundingClientRect()` relative to the full viewport, their top edges will disagree by the titlebar height (~28pt standard, or custom toolbar height). Both must share the same origin (`contentView.bounds`).
4. **WebView zoom vs. backing scale:** If the user triggers browser zoom in the WebView, CSS pixels diverge from AppKit logical points. Disable WebView zoom for shell chrome or multiply by the current page zoom factor before sending container rects.
5. **Non-flipped `build_as_child` / `add_child` discrepancies:** When using `wry`'s child webviews on macOS ([`tauri-apps/wry`](https://github.com/tauri-apps/wry)), parent `contentView` flippedness affects child positioning if custom container views override `isFlipped`.

### 2.2 Live Resizing & Layout Sync

**Primary APIs**
- [`NSView.viewWillStartLiveResize()` / `viewDidEndLiveResize()` / `inLiveResize`](https://developer.apple.com/documentation/appkit/nsview/inliveresize)
- [`CATransaction.setDisableActions(_:)`](https://developer.apple.com/documentation/quartzcore/catransaction/1448249-setdisableactions) — disables implicit Core Animation layer-frame interpolation during rapid updates so `ScintillaView` does not visibly slide/lag behind its target rect.
- `SCIScrollView` `-tile` override ([`ScintillaView.mm`](https://sourceforge.net/p/scintilla/code/ci/default/tree/cocoa/ScintillaView.mm)) — adjusts internal ruler/margin geometry on resize.
- `ResizeObserver` in React + `WindowEvent::Resized` in Tauri (`on_window_event`).

**Known pitfalls / failure modes**
1. **IPC round-trip lag produces tearing/gaps during live drag:** If React observes size changes via `ResizeObserver` and sends rects asynchronously over Tauri IPC (`invoke`) to update `ScintillaView.frame`, the native window and AppKit sibling views resize synchronously on the display link while the IPC-driven rect arrives 1–3 frames late.
2. **Upstream `WKWebView` live-resize presentation lag:** Even without custom views, `WKWebView` renders out-of-process and lags behind outer `NSWindow` bounds during rapid resize and zoom ([`tauri-apps/tauri#13898`](https://github.com/tauri-apps/tauri/issues/13898) — also referencing upstream WebKit presentation lag and Tao calling `NSWindow.zoom()` while holding a shared window state lock). Expect slight edge flicker between WebView chrome and native `ScintillaView` boundaries during fast dragging unless layout geometry is computed **synchronously in native AppKit** (e.g., springs-and-struts/Auto Layout or `resizeSubviewsWithOldSize:` driven by stored split widths/heights, not per-frame JS callbacks).
3. **Implicit Core Animation actions:** Wrapping frame updates in `[CATransaction begin]; [CATransaction setDisableActions:YES]; ... [CATransaction commit];` prevents jittery rubber-band frame animation.
4. **Historical `Resized` event edge cases on macOS:** Earlier Tauri/Wry bugs ([`tauri-apps/tauri#4622`](https://github.com/tauri-apps/tauri/issues/4622)) saw missed or stale `Resized` dimensions on macOS; verify on current Tauri 2 minor release and rely on AppKit notifications (`NSViewFrameDidChangeNotification` / `resizeSubviewsWithOldSize:`) rather than `WindowEvent::Resized` alone.

### 2.3 First-Responder Chain & Focus Handoff

**Primary APIs**
- [`NSWindow.makeFirstResponder(_:)`](https://developer.apple.com/documentation/appkit/nswindow/makefirstresponder(_:)) — asks current responder `resignFirstResponder()`, then sends `becomeFirstResponder()` to the new view. Returns `Bool`.
- [`NSWindow.firstResponder`](https://developer.apple.com/documentation/appkit/nswindow/firstresponder)
- `SCIContentView` overrides `- (BOOL)acceptsFirstResponder { return YES; }` ([`ScintillaView.mm`](https://sourceforge.net/p/scintilla/code/ci/default/tree/cocoa/ScintillaView.mm)).
- `wry` attribute `WebViewAttributes::with_accept_first_mouse` (`accept_first_mouse`) ([`tauri-apps/wry`](https://github.com/tauri-apps/wry)).

**Known pitfalls / failure modes**
1. **`acceptsFirstMouse:` mismatch:** `TaoView` overrides `acceptsFirstMouse:` to return `YES` (allowing click-through on an unfocused window), while standard `WKWebView` returns `NO` by default ([`tauri-apps/tao` drag-region/first-mouse discussion](https://github.com/tauri-apps/tao/tree/dev/src/platform_impl/macos)). Clicking between an inactive window's WebView chrome and `ScintillaView` can behave inconsistently (one focuses immediately and acts, the other only activates the window) unless explicitly aligned via `accept_first_mouse` and `ScintillaView` subclass behavior.
2. **Focus stuck or ambiguous between DOM input and `ScintillaView`:** When the user clicks a React `<input>` (e.g., Quick Open or Find bar), `WKWebView` becomes first responder. When closing that modal/bar, React **must** explicitly invoke a native command to restore focus (`makeFirstResponder(scintilla_content_view)`), or keyboard input disappears into the hidden/closed web element.
3. **Carets/focus ring visual desync:** Both `WKWebView` and `ScintillaView` can visually show stale active state unless `resignFirstResponder`/`becomeFirstResponder` notifications are wired to editor focus styling and React state (e.g., dimming the active tab/status bar or Scintilla caret blink).
4. **Multi-webview focus issues on macOS:** In multi-webview setups (Topology B), [`tauri-apps/tauri#8676`](https://github.com/tauri-apps/tauri/issues/8676) documents Command-key shortcut failures when a secondary child webview holds focus instead of the parent window context. Test this early if adopting Topology B.

### 2.4 Keyboard Shortcuts, macOS Menu Key Equivalents, and `Cmd` Combos

**Primary APIs & Event Flow**
AppKit processes keyboard events in this order ([`NSResponder.performKeyEquivalent(with:)`](https://developer.apple.com/documentation/appkit/nsresponder/performkeyequivalent(with:)), [`keyDown(with:)`](https://developer.apple.com/documentation/appkit/nsresponder/keydown(with:)), [`interpretKeyEvents(_:)`](https://developer.apple.com/documentation/appkit/nsresponder/interpretkeyevents(_:))):
1. `performKeyEquivalent:` walks the view/window hierarchy and the main `NSMenu`. If a view or menu item returns `YES`, dispatch stops.
2. Otherwise, `keyDown:` is delivered to `NSWindow.firstResponder`.
3. In [`ScintillaView.mm`](https://sourceforge.net/p/scintilla/code/ci/default/tree/cocoa/ScintillaView.mm), `keyDown:` checks `mMarkedTextRange.length == 0`, calls `mOwner.backend->KeyboardInput(theEvent)`, and falls back to `[self interpretKeyEvents:@[theEvent]]` if unhandled.
4. Tauri 2 menus use [`muda`](https://github.com/tauri-apps/muda). On macOS, [`PredefinedMenuItem::cut/copy/paste/select_all/undo/redo`](https://github.com/tauri-apps/muda) map to native `NSMenuItem` entries with `nil` target, so AppKit automatically routes `Cmd+X/C/V/A/Z` through the active **first responder** (either `SCIContentView` or `WKWebView`!).

**Known pitfalls / failure modes**
1. **Custom Rust/JS menu accelerators steal `Cmd` shortcuts from `ScintillaView`:** If you replace `PredefinedMenuItem` with custom `MenuItem` accelerators (e.g., binding `Cmd+C`, `Cmd+Z`, `Cmd+Left`, `Cmd+Backspace`, or `Cmd+S`), `NSMenu` intercepts them in `performKeyEquivalent:` and routes them to your Rust menu event handler instead of the focused `WKWebView` `<input>` or `SCIContentView`. Keep editing actions (`cut:`, `copy:`, `paste:`, `selectAll:`, `undo:`, `redo:`) as `PredefinedMenuItem` (`nil`-targeted responder-chain actions).
2. **Missing Edit menu breaks `Cmd+C/V/X/A` everywhere:** On macOS, Tauri apps without the native Edit submenu (`PredefinedMenuItem`) fail to handle standard `Cmd` shortcuts and emit the system error beep ([`tauri-apps/tauri#2397`](https://github.com/tauri-apps/tauri/issues/2397), [`#2819`](https://github.com/tauri-apps/tauri/issues/2819), [`#5669`](https://github.com/tauri-apps/tauri/issues/5669)).
3. **System error beep on unhandled keys:** `wry` removed its custom `keyDown` override in [`tauri-apps/wry#799`](https://github.com/tauri-apps/wry/issues/799) (PR #801 / v0.23.3) because macOS key propagation across `WKWebView` is fragile; unhandled key equivalents can still trigger AppKit's beep.
4. **Menu key equivalent loss after focus/fullscreen transitions:** [`tauri-apps/tauri#5589`](https://github.com/tauri-apps/tauri/issues/5589) documents menu accelerators losing responsiveness depending on focus state or fullscreen transitions.
5. **SciTE Classic shortcuts (`Ctrl+...` vs `Cmd+...`):** Classic SciTE uses `Ctrl` shortcuts on Windows/Linux. Verify whether `ScintillaView` / `ScintillaCocoa` binds macOS `Cmd` equivalents or expects `NSMenu` / `performKeyEquivalent:` remapping without breaking macOS Emacs-style `Ctrl+A/E/K/D` editing bindings or `Alt/Option` dead keys.

### 2.5 IME, Marked Text, and Dead Keys

**Primary APIs**
- [`NSTextInputClient`](https://developer.apple.com/documentation/appkit/nstextinputclient) protocol implemented on `SCIContentView` in [`ScintillaView.mm`](https://sourceforge.net/p/scintilla/code/ci/default/tree/cocoa/ScintillaView.mm):
  - `hasMarkedText` (checks `mMarkedTextRange.length > 0`)
  - `setMarkedText:selectedRange:replacementRange:`
  - `unmarkText`
  - `attributedSubstringForProposedRange:actualRange:` (translates Cocoa UTF-16 character ranges to Scintilla byte positions via `PositionsFromCharacters`/`CharactersFromPositions`)
- [`NSTextInputContext`](https://developer.apple.com/documentation/appkit/nstextinputcontext) (`currentInputContext`, `discardMarkedText`, `handleEvent:`) and [`NSResponder.interpretKeyEvents(_:)`](https://developer.apple.com/documentation/appkit/nsresponder/interpretkeyevents(_:)).

**Known pitfalls / failure modes**
1. **Menu shortcuts or `performKeyEquivalent:` firing during active IME composition:** If an app-level shortcut (e.g., `Enter`, `Escape`, `Backspace`, or arrow keys registered via global/window key monitors or custom `performKeyEquivalent:`) intercepts a key while `hasMarkedText` is `YES`, it breaks CJK candidate selection and dead-key composition (`Option+E` then `E` → `é`).
2. **Stale marked text on programmatic focus switch / paste:** `ScintillaView.mm` explicitly calls `[[NSTextInputContext currentInputContext] discardMarkedText]` and `mOwner.backend->CompositionCommit()` in `paste:` when `mMarkedTextRange.location != NSNotFound` ([`ScintillaView.mm`](https://sourceforge.net/p/scintilla/code/ci/default/tree/cocoa/ScintillaView.mm)). Switching tabs, closing a document, or transferring focus to a WebView modal while composing **must** commit or discard marked text first.
3. **Candidate popup coordinates:** `NSTextInputClient`'s `firstRectForCharacterRange:actualRange:` converts Scintilla caret positions to screen coordinates. If `ScintillaView` is mis-positioned inside a child `NSWindow` or flipped custom wrapper, the IME candidate window appears offset or off-screen.

### 2.6 Clipboard (Copy/Cut/Paste) and Drag-and-Drop

**Primary APIs**
- Responder actions on `SCIContentView` ([`ScintillaView.mm`](https://sourceforge.net/p/scintilla/code/ci/default/tree/cocoa/ScintillaView.mm)):
  - `- (void)copy:(id)sender` → `mOwner.backend->Copy()`
  - `- (void)cut:(id)sender` → `mOwner.backend->Cut()`
  - `- (void)paste:(id)sender` → discards/commits active marked text, then `mOwner.backend->Paste()`
  - `- (BOOL)validateUserInterfaceItem:(id<NSValidatedUserInterfaceItem>)anItem` → enables/disables `undo:`, `redo:`, `cut:`, `copy:`, `clear:`, `paste:` in the native `NSMenu` based on `canUndo`, `canRedo`, `HasSelection()`, and `CanPaste()`.
- `NSDraggingDestination` on `SCIContentView` ([`ScintillaView.mm`](https://sourceforge.net/p/scintilla/code/ci/default/tree/cocoa/ScintillaView.mm)):
  - `draggingEntered:` → `mOwner.backend->DraggingEntered(sender)`
  - `draggingUpdated:` → `mOwner.backend->DraggingUpdated(sender)`
  - `draggingExited:` → `mOwner.backend->DraggingExited(sender)`
  - `prepareForDragOperation:` → returns `YES`
  - `performDragOperation:` → `mOwner.backend->PerformDragOperation(sender)`

**Known pitfalls / failure modes**
1. **Disabled Edit menu items when `WKWebView` vs. `SCIContentView` is focused:** Because `validateUserInterfaceItem:` queries the responder chain, switching focus to a non-editable React panel disables Edit > Copy/Paste automatically; if `ScintillaView` loses first responder unexpectedly (e.g., after clicking a toolbar button), Edit menu items go grey.
2. **File drop routing conflict with Tauri's `dragDropEnabled`:** Tauri/Wry registers drag-drop handlers on `WKWebView` to emit `tauri://drag-drop` events. When dropping a file onto the editor rect, verify whether AppKit delivers the drop to `ScintillaView` (as the topmost sibling under cursor) — and decide whether dropping a file onto `ScintillaView` should **open the file as a tab** (SciTE behavior) vs. **insert its text/path**, because Scintilla's default `PerformDragOperation` handles text/drag operations directly unless customized.
3. **Never route clipboard through JS `navigator.clipboard`:** Let AppKit's `NSPasteboard` and `PredefinedMenuItem` drive both `ScintillaView` and `WKWebView` directly so large selections and rich/custom pasteboard types do not stall WebView IPC or trigger permission prompts.

### 2.7 Scrolling, Trackpad Momentum/Rubber-Banding, and Hit-Testing

**Primary APIs**
- `SCIScrollView` (subclass of [`NSScrollView`](https://developer.apple.com/documentation/appkit/nsscrollview)) in [`ScintillaView.mm`](https://sourceforge.net/p/scintilla/code/ci/default/tree/cocoa/ScintillaView.mm).
- [`NSScrollView.verticalScrollElasticity`](https://developer.apple.com/documentation/appkit/nsscrollview/verticalscrollelasticity) and `horizontalScrollElasticity` (`automatic`, `allowed`, `none`) — controls trackpad bounce/rubber-banding.
- `scrollWheel:` override in `ScintillaView.mm` (handles wheel/trackpad scrolling and optional Cmd-key magnification/zoom).
- `NSView.hitTest(_:)` — determines which view receives pointer/scroll events. Note: even with `clipsToBounds == false` on macOS 14+, hit-testing remains bounded by the view's frame geometry ([`NSView.clipsToBounds`](https://developer.apple.com/documentation/appkit/nsview/clipstobounds)).

**Known pitfalls / failure modes**
1. **Scroll-event bleed-through:** When `ScintillaView` is a sibling above `WryWebView` (Topology A), macOS routes momentum scroll events to the view that received `scrollWheel:` at gesture start (`phase == NSEventPhaseBegan`). Moving the pointer over React chrome mid-momentum should not abruptly hijack the gesture; test trackpad two-finger scroll + pinch-to-zoom explicitly.
2. **Rubber-banding visual seam:** If `verticalScrollElasticity` is `allowed` (default/automatic on trackpads), Scintilla overscrolls past top/bottom bounds while adjacent fixed WebView panes do not. Decide intentionally whether to keep native macOS elasticity or clamp to `NSScrollViewElasticityNone` for Classic SciTE parity.
3. **Unclipped overflow visual vs. hit-test mismatch (macOS 14+):** With `clipsToBounds = false`, a child view drawing outside its bounds looks clickable visually but ignores clicks outside its parent frame. Explicitly set `clipsToBounds = true` on any container wrapping `ScintillaView`.

### 2.8 Z-Order with HTML/React Overlays, Modals, Context Menus, and Dropdowns (Airspace Problem)

This is the classic **airspace problem** of mixing a native `NSView` (`ScintillaView`) with a hardware-accelerated webview (`WKWebView`).

- **Sibling `NSView` above `WKWebView` (Topology A):** `ScintillaView` is always painted on top of `WryWebView` inside the overlapping rect. Any React dropdown, tooltip, modal backdrop, command palette, or custom HTML context menu that extends over the editor **is clipped behind `ScintillaView`**.
  - *Mitigation:* Use native AppKit surfaces for overlapping transient UI — `NSMenu` for context menus (`ScintillaView` already supports contextual menus), `NSAlert`/sheets for modal dialogs, `NSPopover` for callouts/tooltips — or temporarily hide/shrink `ScintillaView` behind a snapshot when showing an in-window modal (janky).
- **Split non-overlapping webviews (Topology B):** Persistent chrome (tab bar, toolbar, sidebar, output pane, status bar) never overlaps `ScintillaView`, eliminating airspace conflict for layout chrome. Overlapping transient UI still requires native `NSMenu`/sheets/`NSPopover` (or a child `NSWindow`).
- **Child `NSWindow` overlay (Topology D):** [`NSWindow.addChildWindow(_:ordered:)`](https://developer.apple.com/documentation/appkit/nswindow/addchildwindow(_:ordered:)) keeps the child window ordered `.above` the parent and moves with it, **but**:
  - Requires careful [`NSWindow.CollectionBehavior`](https://developer.apple.com/documentation/appkit/nswindow/collectionbehavior) (`fullScreenAuxiliary`, `managed`, `canJoinAllSpaces`, etc.; note `primary`, `auxiliary`, and `canJoinAllApplications` are mutually exclusive) so overlays do not disappear or strand on the wrong Space, Mission Control view, Stage Manager group, or macOS fullscreen Space.
  - Creates a separate `NSWindow` key-window / first-responder state, complicating `Cmd+W`, modal sheets, Escape dismissal, and window shadow rendering.
- **Multi-webview z-order caveat:** Tauri's own multi-webview API has cross-platform stacking pitfalls (e.g., [`tauri-apps/tauri#9798`](https://github.com/tauri-apps/tauri/issues/9798) on Windows where newly added child webviews fail to appear on top, and [`tauri-apps/tauri#11452`](https://github.com/tauri-apps/tauri/issues/11452) regarding `add_child` issues in early Tauri 2.0.x). Test stacking order explicitly on macOS, and keep cross-platform parity in mind for Milestone 3+ (Win32/GTK).
- **Transparent `WKWebView` above `ScintillaView` (Topology C):** As noted in §1.3, `wry` uses the non-public KVC key `drawsBackground` on `WKWebView`/`WKWebViewConfiguration` to disable the default white background (not a public `WKWebView` API; [`drawsBackground`](https://developer.apple.com/documentation/webkit/webview/1408469-drawsbackground) only exists publicly on deprecated WebKit1 `WebView`). Even when visually transparent, hit-testing/cursors/IME/drag-and-drop still terminate at `WKWebView`.

---

## 3. Main-Thread & Threading Constraints

### 3.1 AppKit Is Strictly Main-Thread-Only

Per Apple's [Threading Programming Guide — Thread Safety Summary](https://developer.apple.com/library/archive/documentation/Cocoa/Conceptual/Multithreading/ThreadSafetySummary/ThreadSafetySummary.html), AppKit UI classes (`NSWindow`, `NSView`, `NSScrollView`, `NSMenu`, `NSPasteboard` UI operations) must only be created, modified, resized, destroyed, or queried from the **main thread**. Violations trigger Xcode's [Main Thread Checker](https://developer.apple.com/documentation/xcode/diagnosing-memory-thread-and-crash-issues-early) and cause crashes, visual corruption, or subtle deadlocks.

`objc2` enforces this at compile time with [`MainThreadMarker`](https://docs.rs/objc2/latest/objc2/struct.MainThreadMarker.html) (a zero-size token that is neither `Send` nor `Sync`; re-exported via `objc2_foundation` in older `objc2` releases). Calling AppKit methods from `objc2-app-kit` requires proving main-thread execution via `MainThreadMarker::new()`.

### 3.2 Tauri 2 Execution Contexts

According to Tauri 2's official documentation ([`#[tauri::command]`](https://docs.rs/tauri/latest/tauri/attr.command.html) and [Calling Rust from the Frontend](https://v2.tauri.app/develop/calling-rust/)):

| Context | Thread | Safe to call AppKit / `ScintillaView` directly? | How to call safely |
| :--- | :--- | :--- | :--- |
| `#[tauri::command] fn foo(...)` (sync) | **Main thread** | **Yes** — but **do not block** (file I/O, Lexilla batch indexing, build tools will freeze UI + WebView!). | Keep fast and non-blocking, or move heavy work to `async`/worker thread. |
| `#[tauri::command] async fn foo(...)` | **Tokio async runtime pool** (background thread) | **No** | Dispatch UI mutations via [`run_on_main_thread`](https://docs.rs/tauri/latest/tauri/struct.AppHandle.html) or [`with_webview`](https://docs.rs/tauri/latest/tauri/webview/struct.WebviewWindow.html). |
| `#[tauri::command(async)] fn foo(...)` | **Tokio async runtime pool** (background thread) | **No** | Same as above — dispatch back to main thread before touching `NSView`/`NSWindow`. |
| `WebviewWindow::with_webview(\|webview\| ...)` | **Main thread** (guaranteed by Tauri) | **Yes** | Safe place to inspect `ns_window()`, `inner()`, `controller()`, and attach/configure `ScintillaView`. |
| Background Rust threads (LSP/build output/file watchers) | Worker thread | **No** | Call `app_handle.run_on_main_thread(...)` (or GCD `dispatch_async(dispatch_get_main_queue(), ...)`) with owned data. |
| Native C++ / Objective-C++ callbacks (Scintilla notifications, Cocoa delegates) | Usually **main thread** for UI events; **arbitrary thread** if triggered by worker C++ code | Verify explicitly (`[NSThread isMainThread]`) | Guard mutating AppKit calls and marshal non-main-thread callbacks to `dispatch_get_main_queue()`. Do **not** hold a Rust `Mutex` that the main thread also waits on. |

### 3.3 Deadlock, Re-Entrancy, and Memory-Ownership Hazards

1. **Synchronous dispatch deadlock:** Never block a background thread on a synchronous main-queue dispatch (`dispatch_sync`) while holding a `std::sync::Mutex` or RWLock that the main thread may acquire during an AppKit event, window resize, or sync Tauri command.
2. **Tao window-lock re-entrancy:** [`tauri-apps/tauri#13898`](https://github.com/tauri-apps/tauri/issues/13898) highlights Tao holding shared window state locks during `NSWindow.zoom()`. Triggering synchronous AppKit notifications/delegates from inside a Tauri event callback can re-enter `tao` or Rust state locks. Prefer `dispatch_async` / `run_on_main_thread` to break re-entrant stacks.
3. **Window/view lifetime across the C ABI (`native/common/`):** In Objective-C++, keep strong ARC ownership of `ScintillaView` inside the native host handle, explicitly call `removeFromSuperview` on teardown (on the main thread), and note `objc2-app-kit`'s warning on `NSWindow` ownership (`releasedWhenClosed(false)` for windows not managed by an `NSWindowController`, [`objc2-app-kit`](https://crates.io/crates/objc2-app-kit)). Never pass unretained raw `NSView*` pointers across async Rust boundaries without guaranteeing the host window outlives the queued closure.
4. **Cross-thread buffer safety:** Because Scintilla's document buffer lives in `ScintillaCocoa` on the main thread, background tasks (build output streaming, file watching, search-in-files) must **never** call `ScintillaView`/`ScintillaCocoa` APIs directly from worker threads; buffer chunks in Rust/C++ and flush onto the main thread in coalesced batches.

---

## 4. Top Risks for Milestone 2 Prototype

Prioritized by architectural impact (test these in the throwaway prototype before writing surrounding SciTE UI):

1. **P0 — Airspace & Overlay Strategy (`WKWebView` vs. `ScintillaView` z-order):** Decide early whether Classic SciTE Mode uses **Topology A** (sibling above full-window `WKWebView` + native `NSMenu`/sheets/`NSPopover`) or **Topology B** (`tauri::Window` + `unstable` `add_child` split chrome + native overlays). *Pass criteria:* Context menu, Find/Replace dialog, Quick Open, and command palette all open cleanly over the editor with correct focus return and no clipped UI.
2. **P0 — Shortcut & `NSMenu` Responder Routing (`Cmd+C/V/X/A/Z`, `Ctrl+...`, `performKeyEquivalent:`):** Verify `muda` `PredefinedMenuItem` routes Edit commands to whichever of `ScintillaView` or a React `<input>` currently owns first responder, with zero system beeps (`wry#799`) and zero stolen editor keys. *Pass criteria:* Copy/cut/paste/undo/redo/select-all work identically in both `ScintillaView` and a React Find input, and menu items enable/disable accurately via `validateUserInterfaceItem:`.
3. **P0 — First-Responder Handoff & `acceptsFirstMouse:` Alignment:** Confirm clicking back and forth between inactive/active windows, WebView toolbar/tabs, modal inputs, and `ScintillaView` reliably transfers focus without lost keystrokes or double-click-to-focus glitches (including testing `add_child` multi-webview focus if evaluating Topology B, per `#8676`).
4. **P1 — Coordinate Math & Live-Resize Sync (macOS 14+ `clipsToBounds` + `WKWebView` lag):** Verify zero Y-flip/titlebar offset drift across Retina (`2x`) and non-Retina (`1x`) displays, mixed-DPI monitor drags, `TitleBarStyle::Overlay`, and rapid window edge drags with `CATransaction.setDisableActions(true)` and explicit `clipsToBounds = true`. *Pass criteria:* No visual gap/jitter exceeding 1 frame during live resize and no overflow painting outside reserved bounds.
5. **P1 — IME / Marked Text / Dead Keys:** Test Japanese/Chinese IME composition + macOS dead keys (`Option+E` + `E`, accent hold-key popover) inside `ScintillaView`, including pressing `Escape`/`Enter`, pasting mid-composition, and switching tabs mid-composition. *Pass criteria:* Candidate window anchors near the caret, selection keys are not stolen by app shortcuts, and focus loss commits/discards marked text cleanly.
6. **P1 — Main-Thread Discipline & Shutdown/Teardown:** Run the prototype with Xcode's Main Thread Checker / Address Sanitizer enabled while firing `async` Tauri commands, rapid resize events, output streaming, and window close/reopen cycles. *Pass criteria:* Zero Main Thread Checker warnings, zero use-after-free or lock re-entrancy deadlocks.
7. **P2 — Drag-and-Drop & Trackpad Scrolling/Elasticity:** Test dragging text inside Scintilla, dragging a file from Finder onto `ScintillaView` vs. React chrome (confirming `dragDropEnabled` doesn't hijack editor drops), two-finger momentum scrolling across the chrome/editor boundary, pinch-to-zoom, and desired `verticalScrollElasticity`.

---

## 5. Primary Sources

- Tauri 2 `WebviewWindow::with_webview`, `PlatformWebview`, `ns_window()` — https://docs.rs/tauri/latest/tauri/webview/struct.WebviewWindow.html and https://docs.rs/tauri/latest/tauri/webview/struct.PlatformWebview.html
- Tauri 2 `Window::add_child` (unstable multi-webview) — https://docs.rs/tauri/latest/tauri/window/struct.Window.html
- Tauri 2 `#[tauri::command]` & main-thread execution — https://docs.rs/tauri/latest/tauri/attr.command.html and https://v2.tauri.app/develop/calling-rust/
- `tauri-apps/wry` macOS `WKWebView` implementation — https://github.com/tauri-apps/wry/tree/dev/src/wkwebview
- `tauri-apps/tao` macOS `TaoView` / `TaoWindow` — https://github.com/tauri-apps/tao/tree/dev/src/platform_impl/macos
- `tauri-apps/muda` `PredefinedMenuItem` — https://github.com/tauri-apps/muda
- Relevant Tauri / Wry GitHub issues:
  - Live-resize / titlebar zoom lag (`WKWebView` + Tao lock): https://github.com/tauri-apps/tauri/issues/13898
  - Multi-webview z-order: https://github.com/tauri-apps/tauri/issues/9798
  - `window.add_child` in Tauri 2.0.5: https://github.com/tauri-apps/tauri/issues/11452
  - Multi-webview macOS `Cmd` shortcut focus: https://github.com/tauri-apps/tauri/issues/8676
  - macOS `Cmd+C/V/X/A` & Edit menu requirements: https://github.com/tauri-apps/tauri/issues/2397, https://github.com/tauri-apps/tauri/issues/2819, https://github.com/tauri-apps/tauri/issues/5669
  - Menu key equivalent focus/fullscreen edge cases: https://github.com/tauri-apps/tauri/issues/5589
  - `wry` removal of custom `keyDown` / macOS error beep: https://github.com/tauri-apps/wry/issues/799
  - `Resized` event edge cases on macOS: https://github.com/tauri-apps/tauri/issues/4622
  - `ns_window` / native inset traffic lights: https://github.com/tauri-apps/tauri/issues/4789
- `objc2` `MainThreadMarker` & `objc2-app-kit` — https://docs.rs/objc2/latest/objc2/struct.MainThreadMarker.html and https://crates.io/crates/objc2-app-kit
- Apple AppKit & WebKit primary docs:
  - `NSView.isFlipped` — https://developer.apple.com/documentation/appkit/nsview/1483532-isflipped
  - `NSView.clipsToBounds` (macOS 14 default change) — https://developer.apple.com/documentation/appkit/nsview/clipstobounds
  - `NSView.convertRectToBacking(_:)` — https://developer.apple.com/documentation/appkit/nsview/convertrecttobacking(_:)
  - `NSView.addSubview(_:positioned:relativeTo:)` — https://developer.apple.com/documentation/appkit/nsview/addsubview(_:positioned:relativeto:)
  - `NSView.inLiveResize` — https://developer.apple.com/documentation/appkit/nsview/inliveresize
  - `NSWindow.contentLayoutRect` — https://developer.apple.com/documentation/appkit/nswindow/contentlayoutrect
  - `NSWindow.addChildWindow(_:ordered:)` — https://developer.apple.com/documentation/appkit/nswindow/addchildwindow(_:ordered:)
  - `NSWindow.makeFirstResponder(_:)` — https://developer.apple.com/documentation/appkit/nswindow/makefirstresponder(_:)
  - `NSWindow.CollectionBehavior` — https://developer.apple.com/documentation/appkit/nswindow/collectionbehavior
  - `NSResponder.performKeyEquivalent(with:)` — https://developer.apple.com/documentation/appkit/nsresponder/performkeyequivalent(with:)
  - `NSResponder.keyDown(with:)` — https://developer.apple.com/documentation/appkit/nsresponder/keydown(with:)
  - `NSResponder.interpretKeyEvents(_:)` — https://developer.apple.com/documentation/appkit/nsresponder/interpretkeyevents(_:)
  - `NSTextInputClient` — https://developer.apple.com/documentation/appkit/nstextinputclient
  - `NSTextInputContext` — https://developer.apple.com/documentation/appkit/nstextinputcontext
  - `NSScrollView.verticalScrollElasticity` — https://developer.apple.com/documentation/appkit/nsscrollview/verticalscrollelasticity
  - `CATransaction.setDisableActions(_:)` — https://developer.apple.com/documentation/quartzcore/catransaction/1448249-setdisableactions
  - Thread Safety Summary (AppKit main thread) — https://developer.apple.com/library/archive/documentation/Cocoa/Conceptual/Multithreading/ThreadSafetySummary/ThreadSafetySummary.html
  - Main Thread Checker — https://developer.apple.com/documentation/xcode/diagnosing-memory-thread-and-crash-issues-early
  - Deprecated WebKit1 `WebView.drawsBackground` (vs. `WKWebView`) — https://developer.apple.com/documentation/webkit/webview/1408469-drawsbackground
- Scintilla Cocoa primary source & history:
  - `cocoa/ScintillaView.mm` — https://sourceforge.net/p/scintilla/code/ci/default/tree/cocoa/ScintillaView.mm
  - Scintilla & SciTE Version History — https://www.scintilla.org/ScintillaHistory.html
