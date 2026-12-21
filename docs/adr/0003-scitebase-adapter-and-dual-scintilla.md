# Subclass `SciTEBase` With Dual Native Scintilla Views and a Split UI Boundary

In `native/common/`, SciTE Community Edition subclasses upstream SciTE 5.7.0's `SciTEBase` directly—implementing its 46 pure-virtual hooks and a thin `GUI.h` adapter—and links upstream bundled Lua 5.3.4 (`scite/lua/`), `LuaExtension`, `IFaceTable`, `JobQueue`, `Export*`, and `locale.properties` parsing directly in C++. Both the document editor (`wEditor`) and the output pane (`wOutput`) are native Scintilla views owned by the **Native Editor Host**, while external command execution runs behind a POSIX spawn/pipe adapter (macOS first; Win32/GTK later) and Find-in-Files runs on a cancellable C++ worker thread streaming `path:line:text` hits into `wOutput`.

## Considered Options

- **Cherry-pick `PropSetFile` and rewrite `SciTEBase` orchestration in Rust/React**: Rejected because `scite/src/` already includes `__APPLE__` support with only 46 pure-virtuals; rewriting buffer, command, lexer, and Lua orchestration would invite compatibility drift.
- **Render the output pane in React/WebView**: Rejected because huge build/search logs would cross IPC and lose Scintilla's `errorlist` lexer and native F4 error-line jump parity.
- **Use a newer Lua 5.4 or Rust `mlua` runtime**: Rejected to preserve exact SciTE 5.7.0 Lua API behavior without adding divergence or runtime dependencies.
- **Transparent HTML modal overlays over `ScintillaView`**: Rejected due to `WKWebView`/AppKit airspace conflicts (hit-testing, IME, drag-and-drop, z-order).

## Consequences

- UI surfaces split cleanly: docked non-overlapping chrome (tabs, toolbar, status bar, inline Find/Replace strip) lives in React; OS-standard menus, Open/Save dialogs, Alerts, and About use native OS controls (`NSMenu`/`muda`, `NSOpenPanel`/`NSSavePanel`, `NSAlert`); secondary modal dialogs (`GoLine`, `TabSize`, `Parameters`, `Abbrev`, `FindInFiles`) use dedicated lightweight Tauri child dialog windows.
- `GetSciteDefaultHome()` / `GetSciteUserHome()` resolve to SciTE Community Edition-owned directories (never `org.scintilla.SciTE`), while still honoring explicit `$SciTE_HOME` and `$SciTE_USERHOME` environment variables.
- Director IPC (`WM_COPYDATA`) is deferred out of macOS v1.0 while keeping the `Extension` seam intact.
- Public release remains gated on courtesy naming outreach to Neil Hodgson (`neilh@scintilla.org` / `scite-interest`) with all HPND/MIT/public-domain notices preserved.
