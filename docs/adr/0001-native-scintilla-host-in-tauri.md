# Native Cocoa Scintilla Host Inside Tauri 2

The desktop shell uses Tauri 2 (React + TypeScript + Rust) for windows, menus, panels, and application services, while the text editor itself is a native Scintilla view (Cocoa on macOS, Win32 on Windows, GTK on Linux) isolated behind a narrow C-compatible boundary. Keystrokes and document buffers stay inside native Scintilla rather than crossing React/Rust IPC.

## Considered Options

- **WebView editor (Monaco or CodeMirror)**: Rejected because it cannot guarantee Scintilla editing behavior, performance on large files, or Lexilla compatibility, and would violate the project's identity.
- **Electron**: Rejected to avoid heavyweight runtime overhead and keep the app lightweight and dependency-free.
- **Routing every keystroke through React/Rust IPC**: Rejected because it adds latency and stalls on large documents.

## Consequences

- Embedding a native `NSView` inside a Tauri 2 WebView window is custom integration work (not built into Tauri); positioning, resizing, focus, keyboard routing, clipboard, and scrolling must be proven in a throwaway prototype before building surrounding UI.
- Windows and Linux will later supply their own native host implementations behind the same C ABI seam.
