# SciTE++

> Simple. Fast. Free.

**SciTE++** brings the classic **SciTE** experience to macOS first (Windows and Linux planned next) using the **original native Scintilla, Lexilla, and SciTE `SciTEBase` C++ engines** inside a lightweight **Tauri 2** desktop shell.

Unlike editors that re-implement text editing in JavaScript/WebViews, Scintilla owns both the editor and output document buffers directly in native views (`ScintillaView` on macOS). No Node.js, Python, or developer toolchains are required on end-user machines.

> **Status:** Active pre-release (`0.1.0`, macOS first). Compatibility claims are intentionally held until the full [Compatibility Suite](docs/compatibility/compatibility-suite.md) and Milestone 4 (`#15`) pass. Known intentional divergences are tracked in [docs/compatibility/exceptions.md](docs/compatibility/exceptions.md).

---

## Features (Currently Implemented on `main`)

- **Native dual-pane Scintilla/Lexilla editing:** `Scintilla 5.7.0` + `Lexilla 5.6.0` (all 125 lexers compiled) with `SciTEBase 5.7.0` subclassed behind a pure-C11 ABI seam ([docs/architecture/c-abi-seam.md](docs/architecture/c-abi-seam.md)).
- **Classic SciTE menu bar** (`File`, `Edit`, `Search`, `View`, `Tools`, `Options`, `Language`, `Buffers`, `Help`):
  - **View toggles:** Line Numbers, Whitespace, End of Line, Indentation Guides, Selection Margin, Fold Margin, Output (`F8`), Vertical Split (`Bottom` / `Right`), Zoom In / Zoom Out / Reset Zoom (`CmdOrCtrl+=`, `CmdOrCtrl+-`, `CmdOrCtrl+0`), Full Screen.
  - **Options:** Wrap, Wrap Output, Read-Only, Line End Characters (`CRLF` / `CR` / `LF` + Convert), Use Monospaced Font, **Change Indentation Settings…** (native child dialog window for tab width, indent size, and tabs vs spaces), and Open Properties files.
  - **Build & Tools:** Compile (`CmdOrCtrl+F7`), Build (`F7`), Clean, Run / Go (`F5`), Compile & Run (`CmdOrCtrl+R`), Stop Executing (`CmdOrCtrl+.`, live enabled/disabled state), Next / Previous Message (`F4` / `Shift+F4`), Clear Output (`Shift+F5`), Switch Pane, and POSIX `JobQueue` execution (`/bin/sh -c`, process-group cancellation with `SIGTERM` → `SIGKILL` and zero zombies, `errorlist` lexing).
  - **Dynamic Languages & Buffers:** `Language` menu and toolbar selector populated dynamically from `menu.language` in `SciTEGlobal.properties` / `SciTEUser.properties` (respecting `imports.exclude`), plus dynamic `Buffers` menu and export formats (`HTML`, `RTF`, `PDF`, `LaTeX`, `XML`).
  - **Right-click Output context menu:** `Copy`, `Select All`, `Wrap Output`, `Clear Output`, `Next Message`, `Previous Message`.
- **Flexible Output pane placement:** Switch between **Bottom** (horizontal split) and **Right** (vertical split) via `View → Vertical Split` or the toolbar toggle. Drag the 5 px splitter (or double-click to reset) and resize via keyboard arrows.
- **Persistent preferences & window state:**
  - Interactive UI settings (`line.margin.visible`, `view.whitespace`, `view.eol`, `view.indentation.guides`, `margin.width`, `fold.margin.width`, `wrap`, `output.wrap`, `split.vertical`, `output.initial.hide`, `output.vertical.size`, `output.horizontal.size`, `tabsize`, `indent.size`, `use.tabs`, `magnification`, `output.magnification`) persist atomically in `<user_home>/scitepp_state.properties` without overwriting hand-edited `SciTEUser.properties`.
  - Main window size and position persist in `scitepp_window.json` (validated against active displays).
- **Security hardening:**
  - Strict Content Security Policy (`src-tauri/tauri.conf.json`), minimal Tauri capabilities (`core:event:default` on `main`, `core:window:allow-close` scoped only to the `tabsize` dialog window).
  - Exact positive IPC allowlist (`src-tauri/src/lib.rs` and `scripts/smoke-macos-app.sh`): zero keystroke, document-text, raw-property, arbitrary-shell, or `scite_host_send_message` exposure to the WebView.
  - Native `NSAlert` confirmation prompts and synchronous modal save panels on Close/Quit/Compile to prevent data loss on dirty buffers; `properties.local.enable=0` by default (`EXC-005`).
  - Verified SHA-256 HTTPS downloads in `scripts/fetch-upstream.sh` and strict C/ObjC++/GCD exception and panic boundaries.

## Architecture & Key Docs

```text
React + TypeScript (src/)        Docked chrome: toolbar, splitter, status bar, Indentation dialog
        │  narrow IPC allowlist
Rust / Tauri 2 (src-tauri/)      Menus, menu-state sync, window state, strict FFI wrapper
        │  pure-C11 ABI (SCITE_HOST_ABI_VERSION = 1)
Native C++ (native/common/)      SciTEHostImpl : SciTEBase, PosixJobRunner, preferences
        │  PlatformBackend
native/macos/   (Cocoa)          Dual ScintillaView anchored to NSWindow.contentLayoutRect
native/headless/                 Headless backend for the Compatibility Suite & CI
```

- [PRODUCT.md](PRODUCT.md) — product truth, positioning, constraints
- [DESIGN.md](DESIGN.md) — Classic SciTE Mode visual tokens and Airspace Boundary Rule
- [GLOSSARY.md](GLOSSARY.md) — shared domain terminology
- [CODING_STANDARDS.md](CODING_STANDARDS.md) — cross-boundary & FFI judgement rules
- [docs/architecture/c-abi-seam.md](docs/architecture/c-abi-seam.md) — C ABI contract
- [docs/adr/](docs/adr/) — architecture decision records (`0001`–`0003`)
- [docs/compatibility/compatibility-suite.md](docs/compatibility/compatibility-suite.md) & [exceptions.md](docs/compatibility/exceptions.md) — parity suite and `EXC-001`–`EXC-005` ledger
- [upstream-manifest.json](upstream-manifest.json) — pinned upstream versions & SHA-256 checksums

## Pinned Upstream Versions

| Component | Version | License |
| :--- | :--- | :--- |
| Scintilla | `5.7.0` | HPND-style |
| Lexilla | `5.6.0` | HPND-style |
| SciTE | `5.7.0` | HPND-style |
| Lua (bundled inside SciTE) | `5.3.4` | MIT |
| RESearch (bundled inside Scintilla) | — | Public Domain |

## Development

### Prerequisites (macOS)

- macOS 12+ with Xcode Command Line Tools (`clang++`, AppKit/Cocoa)
- CMake 3.20+
- Rust toolchain (`cargo`, `clippy`)
- Node.js & `pnpm`
- `curl`, `python3`, `tar`, `shasum` (for fetching pinned upstream tarballs)

### Build & Run

```bash
# Install JS dependencies
pnpm install

# Fetch pinned Scintilla, Lexilla, and SciTE archives (SHA-256 verified)
./scripts/fetch-upstream.sh

# Run the full verification suite (native Release + ASan/UBSan + macOS host smoke + tsc/vite + clippy/cargo test)
./scripts/check.sh

# Include building and smoke-testing SciTE++.app
./scripts/check.sh --with-app-smoke

# Launch the built debug app bundle
open src-tauri/target/debug/bundle/macos/SciTE++.app
```

For development with hot-reloading UI chrome:

```bash
pnpm tauri dev
```

### Configuration Paths (macOS)

- Default user home: `~/Library/Application Support/SciTE++/`
- User properties: `SciTEUser.properties`
- Managed interactive UI state: `scitepp_state.properties`
- Saved window geometry: `scitepp_window.json`
- Overrides: `$SciTE_HOME` and `$SciTE_USERHOME` (absolute paths required)

## Roadmap

- **Milestone 4 (`#15`):** 16-language release-gate matrix, Linux/GTK upstream SciTE 5.7.0 differential oracle CI job, bundled Lua 5.3.4 (`LuaExtension`) wiring, and cancellable Find-in-Files worker.
- **Classic UI follow-ups:** Docked tab strip, inline Find/Replace strip, child dialog windows (`Go to Line`, `Find in Files`, `Parameters`, `Abbreviations`), and dynamic `Tools` submenu entries from `command.name.*`.
- **v1.0 Release Gate (macOS):** Large-file benchmarks (1/10/50/100 MB), Universal (`arm64` + `x86_64`) build, Apple Developer ID signing & notarization, DMG distribution, file-by-file license sweep, and SciTE name/branding confirmation.
- **Follow-on platforms:** Windows (`Win32` host) and Linux (`GTK` host).

## Licensing

SciTE++ embeds upstream **Scintilla**, **Lexilla**, **SciTE**, **Lua 5.3.4**, and **RESearch** under their respective open-source licenses (see [upstream-manifest.json](upstream-manifest.json)). A top-level project `LICENSE` file and permitted SciTE name/branding confirmation are tracked as part of the v1.0 release gate before public release.
