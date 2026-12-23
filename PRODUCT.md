# Product

<!-- impeccable:product-schema 1 -->

## Platform

web

## Stack

- **Desktop shell:** Tauri 2 (macOS first; Windows and Linux planned next)
- **Frontend UI:** React + TypeScript (`pnpm`)
- **Backend services:** Rust (`Cargo`)
- **Core editing & syntax:** Original Scintilla C++ (baseline 5.7.0, C++20, macOS 12+) and matching upstream Lexilla (`CMake`)
- **Native integration:** Objective-C++ / Cocoa on macOS behind a narrow C-compatible interface (`native/common/`)

## Users

Developers, writers, and existing SciTE users who want the familiar, lightweight, free SciTE editor on macOS first (and later Windows and Linux) without needing Node.js, Python, or developer toolchains installed to run it.

## Product Purpose

**SciTE++** (repo: `SciTE-plus-plus`) brings the classic SciTE experience—backed by original Scintilla, Lexilla, and SciTE configuration/scripting—as a freely downloadable, open-source cross-platform desktop app. Success means fast startup and typing responsiveness alongside measurable SciTE compatibility.

## Positioning

Unlike editors that simulate text editing in JavaScript/WebViews or re-implement SciTE from scratch, SciTE++ embeds the original native Scintilla/Lexilla engines and reuses the original SciTE C++ application layer (`SciTEBase`) inside a Tauri 2 shell.

## Operating Context

- **First release:** macOS desktop (Apple Silicon and Intel Universal DMG, distributed directly outside the Mac App Store, signed and notarized).
- **Planned follow-on platforms:** Windows (Win32 host), Linux (GTK host).
- **Classic SciTE workflows:** `SciTEGlobal.properties`, `SciTEUser.properties`, language `.properties` files, Lua scripting, build/external commands, tools menu, find in files, output pane, and session handling.
- **UI modes:** **Classic SciTE Mode** (default: familiar layout, shortcuts, configuration) with core chrome (menu bar, toolbar, tabs, output pane, status bar); **Enhanced Mode** (optional sidebar file browser, modern themes, improved navigation) is deferred beyond the initial architecture baseline.

## Capabilities and Constraints

- Must preserve full SciTE compatibility across five areas: configuration, editing, languages (via Lexilla), application features, and behavioral parity tested against upstream SciTE.
- Never claim full compatibility until the **Compatibility Suite** passes (or explicitly document remaining exceptions).
- Performance rule: Scintilla owns the document buffer; never route every keystroke or full document contents through React/Rust IPC.
- No runtime dependencies on Node.js, Python, or dev tools on end-user machines.
- Explicit exclusions: no Electron, no Monaco/CodeMirror replacement, no hand-rolled syntax highlighting, no AI features in the core editor, no proprietary App Store resources.
- Resolved architecture baseline: subclasses upstream SciTE 5.7.0 `SciTEBase` directly behind a narrow C ABI seam (`docs/adr/0003-scitebase-adapter-and-dual-scintilla.md`, `docs/architecture/c-abi-seam.md`) with versions pinned in `upstream-manifest.json` (Scintilla 5.7.0 / Lexilla 5.6.0 / SciTE 5.7.0 / Lua 5.3.4).
- Resolved prototype baseline: Tauri 2 + native Cocoa `ScintillaView` embedding validated (`prototype/tauri-cocoa-scintilla`, `2e732cd`); production builds stage multi-rep `.tiff` cursor/info-bar assets derived from `scintilla/cocoa/res/*.png` inside `.app/Contents/Resources/`.

## Brand Commitments

- **Product name:** SciTE++ (repo: `cooldashing24/SciTE-plus-plus`).
- **Tagline:** Simple. Fast. Free.
- **Licensing obligation:** Open source subject to original SciTE, Scintilla, Lexilla, and dependency licenses; permitted use of the SciTE name and branding must be confirmed in Milestone 1 before public release.

## Evidence on Hand

- Architecture blueprint and official reference pointers supplied by the project owner (Scintilla 5.7.0, Lexilla, SciTE, Tauri 2).
- Core macOS host, Tauri 2 shell, classic menus, POSIX `JobQueue`, persisted UI/window preferences, `DESIGN.md`, app icon, and headless/macOS smoke tests exist on `main`.
- No large-file benchmarks, testimonials, or full v1.0 compatibility claims exist yet; do not fabricate them.

## Product Principles

1. Preserve the familiar SciTE editing experience.
2. Preserve existing SciTE configuration wherever possible.
3. Keep the editor lightweight and responsive.
4. Avoid unnecessary dependencies (zero dev-tool prerequisites for users).
5. Distribute freely, openly, and cross-platform from a single architecture.
