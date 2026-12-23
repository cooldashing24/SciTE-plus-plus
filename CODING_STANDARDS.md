# Coding Standards

Judgement-call standards enforced during `/code-review` (mechanical rules live in `scripts/check.sh`, `tests/compat/`, and `.github/workflows/ci.yml`).

## Cross-Boundary & FFI Discipline

1. **No exceptions across C, Objective-C, AppKit, or GCD boundaries.** Wrap every C++ call invoked from `scite_host_*`, AppKit completion handlers, Objective-C delegates, and `dispatch_async` blocks in `try { ... } catch (...)` (remember `@catch (NSException *)` does not catch C++ exceptions). Retain `@try/@catch (NSException *)` around AppKit/Cocoa calls. Inside `noexcept` methods or destructors, join threads with `scite_host::safe_join()` (from `native/common/thread_utils.h`) so `std::system_error` cannot call `std::terminate()`.
2. **Keep Rust FFI enums as raw integers.** Structs and unions marked `#[repr(C)]` store raw `i32` discriminants rather than Rust `#[repr(i32)]` enums; convert into safe Rust enums with `TryFrom<i32>` in `src-tauri/src/events.rs`.
3. **Surface native callback failures.** Native dialog and delegate callbacks check `SciteStatus` and call `emit_error` on failure instead of discarding error returns silently. When intercepting upstream string-prefix diagnostics (e.g., `LuaExtension::Trace`), enumerate every emit site in `third_party/` rather than guessing prefixes, and still call `emit_error` even when the UI pane handle is not ready.

## Upstream Compatibility & Reuse

4. **Record every upstream divergence.** Any override of upstream `SciTEGlobal.properties` defaults, `SciTEBase` behavior, or platform-specific command/path semantics requires a corresponding `EXC-NNN` entry in `docs/compatibility/exceptions.md` (and never silently overrides upstream `imports.exclude`).
5. **Share pure-C++ `GUI.h` helpers in `native/common/`.** Avoid duplicating UTF-8, integer conversion, or ASCII case helpers across `native/headless/` and `native/macos/` (and future `windows/` or `linux/` backends).
