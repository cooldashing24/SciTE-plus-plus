# Upstream Audit: Scintilla 5.7.0, Lexilla 5.6.0, and SciTE 5.7.0

**Wayfinder Research Ticket:** #2 ("Audit upstream SciTE, Scintilla 5.7.0, and Lexilla sources and licenses")  
**Project:** `cooldashing24/SciTE-plus-plus` (SciTE Community Edition)  
**Audit Date:** 2026-12-21  
**Method:** Primary-source web research against official `scintilla.org` documentation/history/license pages, `github.com/ScintillaOrg/lexilla`, SourceForge project pages, and official `scintilla-interest` / `scite-interest` Google Groups release notes. Tarballs were **not** downloaded or unpacked locally in this session (see [Unverified / Open Gaps](#4-unverified--open-gaps)).

---

## Executive Summary

1. **Upstream Release Pinning:** The current matching upstream triplet released on **4 December 2026** is **Scintilla 5.7.0**, **Lexilla 5.6.0**, and **SciTE 5.7.0**. All three require **C++20** (GCC 14 / MSVC 2022 noted upstream), and Scintilla's Cocoa backend requires **macOS 12 or later**. Notably, **Lexilla does not ship a top-level `CMakeLists.txt` upstream**—it builds via `lexilla/src/makefile` (producing `liblexilla.dylib` with Apple Clang on macOS), `lexilla/src/lexilla.mak`, and `src/Lexilla.vcxproj`—contrary to the `(CMake)` assumption in `PRODUCT.md`.
2. **SciTE Application Layer Portability:** Open-source SciTE (`scite/src/`) provides **no `cocoa/` directory**; official upstream macOS SciTE is a **commercial Mac App Store product** (plus the non-sandboxed companion `SciTEUnboxed 5.7.0`). However, SciTE's core `src/` directory cleanly isolates a substantial platform-independent layer (`PropSetFile`, `SciTEProps`, `LuaExtension`, `IFaceTable`, `Extender`/`MultiplexExtension`, `JobQueue`, `ExportHTML`/`ExportPDF`, `Utf8_16`, `StringHelpers`, `StringList`, `MatchMarker`, `Cookie`, and much of `SciTEBase`/`SciTEBuffers`/`SciTEIO`) behind `GUI.h`, `FilePath.h`, `FileWorker.h`, and pure virtual methods on `SciTEBase`. Porting `SciTEBase` to macOS/Tauri requires supplying a new platform adapter layer (analogous to `win32/` and `gtk/`), particularly for dialogs, menus/bars, strips, process spawning / output pane piping, Find in Files, IPC/Director, and file/session paths.
3. **Licenses & Branding:** Scintilla, Lexilla, and SciTE all use Neil Hodgson's permissive HPND-style license (`Copyright 1998-2021 by Neil Hodgson <neilh@scintilla.org>`). Bundled third-party components verified from primary sources are **Lua 5.3** (MIT license, `scite/lua/COPYRIGHT`, Copyright Lua.org, PUC-Rio), **Ozan S. Yigit's `RESearch`** (public domain, `scintilla/src/RESearch.cxx`), and **`Utf8_16`** (Copyright 2002 Scott Kirkwood, under Scintilla/SciTE terms). `scintilla.org` contains **no trademark notice or explicit branding restriction policy**, nor does it contain an explicit grant authorizing third-party use of the "SciTE" name on macOS outside the Mac App Store. Given Neil Hodgson's commercial Mac App Store SciTE release, direct written confirmation from Neil Hodgson before public release is advisable.

---

## 1. Matching Upstream Releases & C++/macOS Build Requirements

### 1.1 Exact Matching Release Triplet (December 2026)

| Component | Version | Release Date | Primary Source |
| :--- | :--- | :--- | :--- |
| **Scintilla** | **5.7.0** | 4 December 2026 | [ScintillaHistory.html](https://www.scintilla.org/ScintillaHistory.html), [ScintillaDownload.html](https://www.scintilla.org/ScintillaDownload.html) |
| **Lexilla** | **5.6.0** | 4 December 2026 | [LexillaHistory.html](https://www.scintilla.org/LexillaHistory.html), [ScintillaOrg/lexilla](https://github.com/ScintillaOrg/lexilla) |
| **SciTE** | **5.7.0** | 4 December 2026 | [SciTEHistory.html](https://www.scintilla.org/SciTEHistory.html), [SciTEDownload.html](https://www.scintilla.org/SciTEDownload.html) |
| **SciTEUnboxed (macOS beta companion)** | **5.7.0** | 4 December 2026 | [scintilla.org](https://www.scintilla.org/SciTEDownload.html) |

**Recent 5.6.x → 5.7.0 highlights relevant to macOS / host integration:**
- **5.7.0 (Scintilla/SciTE) & 5.6.0 (Lexilla), 4 Dec 2026:**
  - Requires a **C++20** compiler (GCC 14 and MSVC 2022 explicitly cited as supported in release notes) ([ScintillaHistory.html](https://www.scintilla.org/ScintillaHistory.html), [SciTEHistory.html](https://www.scintilla.org/SciTEHistory.html), [LexillaHistory.html](https://www.scintilla.org/LexillaHistory.html), [scintilla-interest](https://groups.google.com/g/scintilla-interest), [scite-interest](https://groups.google.com/g/scite-interest)).
  - **Cocoa now requires macOS 12 or later** ([ScintillaHistory.html](https://www.scintilla.org/ScintillaHistory.html), [SciTEHistory.html](https://www.scintilla.org/SciTEHistory.html)).
  - Fixed a **crash on macOS when scrolling before the file start** ([ScintillaHistory.html](https://www.scintilla.org/ScintillaHistory.html)).
  - Replaced `<cctype>` calls in Lexilla/SciTE to avoid undefined behavior (`IsPunctuation`, `IsControl`, `IsASCII` in `CharacterSet.h`) ([LexillaHistory.html](https://www.scintilla.org/LexillaHistory.html), [SciTEHistory.html](https://www.scintilla.org/SciTEHistory.html)).
  - Go lexer: added `lexer.cpp.digit.separator`; R lexer: hex float literals, non-ASCII identifiers, `.`-prefixed identifiers, `_`/`@` operators, identifier substyles (`SCE_R_IDENTIFIER`) ([LexillaHistory.html](https://www.scintilla.org/LexillaHistory.html), [SciTEHistory.html](https://www.scintilla.org/SciTEHistory.html)).
  - Virtual-space paste fix (`SC_MULTIPASTE_EACH`), hidden escape-sequence blob background fix, and 0.0001 px indicator suppression ([ScintillaHistory.html](https://www.scintilla.org/ScintillaHistory.html)).
- **5.6.9 (2 Nov 2026):** Restored XPM image colors regressed in 5.6.8 ([ScintillaHistory.html](https://www.scintilla.org/ScintillaHistory.html)).
- **5.6.8 (31 Oct 2026) / Lexilla 5.5.5:** Unicode 17 case conversion and character categories; faster line-start lookups; cached lexeme size raised 30 → 40 bytes; restored `clear.before.execute` for GTK Find in Files; Windows binaries signed `"Open Source Developer, Neil Hodgson"` (introduced around 5.6.0) ([ScintillaHistory.html](https://www.scintilla.org/ScintillaHistory.html), [SciTEHistory.html](https://www.scintilla.org/SciTEHistory.html), [LexillaHistory.html](https://www.scintilla.org/LexillaHistory.html)).
- **5.6.6:** Switched GTK Find in Files from a separate process to a thread to reduce special-character bugs; fixed multi-threaded word wrap bug ([SciTEHistory.html](https://www.scintilla.org/SciTEHistory.html), [scintilla.org](https://www.scintilla.org)).

**Official repository hosting:**
- Core Scintilla and SciTE repositories are hosted via Mercurial on SourceForge (`https://sourceforge.net/p/scintilla/code/ci/default/tree/`, `hg.code.sf.net/p/scintilla/code`) ([SourceForge](https://sourceforge.net/p/scintilla/code/ci/default/tree/), [scintilla.org](https://www.scintilla.org)).
- Lexilla is hosted on GitHub under the official `ScintillaOrg` organization: [`https://github.com/ScintillaOrg/lexilla`](https://github.com/ScintillaOrg/lexilla).
- Source archives on `scintilla.org` are distributed as `.zip` (5.5 MB reported for SciTE 5.7.0) and `.tgz` (4.8 MB reported for SciTE 5.7.0) ([SciTEDownload.html](https://www.scintilla.org/SciTEDownload.html)). Windows executables target Windows 8 and later ([SciTEDownload.html](https://www.scintilla.org/SciTEDownload.html)).

### 1.2 C++, Cocoa, Xcode, and Build System Requirements

| Requirement / Artifact | Upstream Fact | Primary Source |
| :--- | :--- | :--- |
| **C++ Standard** | **C++20** required across Scintilla 5.7.0, Lexilla 5.6.0, SciTE 5.7.0 (`-std=c++20` with Clang/`libc++`). | [ScintillaHistory.html](https://www.scintilla.org/ScintillaHistory.html), [LexillaHistory.html](https://www.scintilla.org/LexillaHistory.html) |
| **Minimum macOS** | **macOS 12 (Monterey) or later** for Scintilla Cocoa in 5.7.0. | [ScintillaHistory.html](https://www.scintilla.org/ScintillaHistory.html) |
| **Compilers Noted** | GCC 14 and MSVC 2022 explicitly named in 5.7.0 release notes; Apple Clang is auto-detected on macOS in `lexilla/src/makefile`. Exact minimum Xcode/Apple Clang version for C++20 in 5.7.0 was **not** stated in indexed history excerpts (see Gaps). | [ScintillaHistory.html](https://www.scintilla.org/ScintillaHistory.html), [ScintillaOrg/lexilla](https://github.com/ScintillaOrg/lexilla) |
| **Scintilla Cocoa Build** | Built via **Xcode project**, not CMake: `cocoa/ScintillaFramework/ScintillaFramework.xcodeproj` (`project.pbxproj`). `AddSource.txt` instructs adding/modifying Cocoa sources via Xcode rather than hand-editing `project.pbxproj`. Also historical `cocoa/makefile` references exist. | [scintilla.org](https://www.scintilla.org) (`AddSource.txt`, `ScintillaHistory.html`) |
| **Scintilla Cocoa Source Files** | `scintilla/cocoa/` contains `ScintillaCocoa.h/.mm`, `PlatCocoa.h/.mm`, `ScintillaView.h/.mm` (`NSView` subclass composing `SCIContentView`, `SCIMarginView`, `NSScrollView`), and `InfoBar.h/.mm` / `InfoBarCommunicator.h`. | [scintilla.org](https://www.scintilla.org) |
| **Lexilla Build System** | **No official top-level `CMakeLists.txt` upstream.** Uses `lexilla/src/makefile` (GCC/Clang; produces `liblexilla.dylib` on macOS, `liblexilla.so` on Linux, `lexilla.dll` on Windows; expects a **peer `scintilla/` directory** with Scintilla 5+ headers), `lexilla/src/lexilla.mak` (NMake), and `src/Lexilla.vcxproj`. Historically, `Lexilla.dylib` install path uses `@rpath` rather than `/usr/lib` for macOS sandboxing compatibility. | [ScintillaOrg/lexilla](https://github.com/ScintillaOrg/lexilla), [ScintillaHistory.html](https://www.scintilla.org/ScintillaHistory.html) |
| **Universal Binary (`arm64` + `x86_64`)** | Supported via Xcode's `$(ARCHS_STANDARD)` with `Build Active Architecture Only = No` for release builds; specific `scintilla570` / `lexilla560` Makefile flags for universal fat binaries were **not** confirmed directly in primary snippets (see Gaps). | [scintilla.org](https://www.scintilla.org) (Xcode project), Gaps below |

> **Impact on `PRODUCT.md`:** `PRODUCT.md` currently lists `matching upstream Lexilla (CMake)`. Upstream Lexilla does **not** ship CMake build files—Milestone 1/2 should either invoke `lexilla/src/makefile` directly (passing `-std=c++20`, `-mmacosx-version-min=12.0`, `-arch arm64 -arch x86_64` or lipo) or maintain a repo-local CMake wrapper mirroring `lexilla/src/makefile`.

---

## 2. SciTE Application Layer Portability Audit (`src/`, `win32/`, `gtk/`, `cocoa/`)

### 2.1 Upstream Directory Structure & Absence of Open-Source `cocoa/`

The open-source SciTE source tree contains:
- `scite/src/` — core application logic, properties, Lua extension, job queue, exporters, GUI abstraction headers
- `scite/win32/` — Win32 platform implementation (`SciTEWin.h`, `SciTEWinBar.cxx`, `SciTEWinDlg.cxx`, `GUIWin.cxx`, `DirectorExtension.cxx`, `scite.mak`, `.rc` resources)
- `scite/gtk/` — GTK platform implementation (`SciTEGTK.cxx`, `GUIGTK.cxx`, `Widget.h`, `DirectorExtension`, `makefile`)
- `scite/lua/` — embedded Lua 5.3 interpreter sources and `COPYRIGHT`
- `scite/doc/` — `SciTEDoc.html`, `SciTELua.html`, `SciTEExtension.html`, `SciTEDirector.html`, etc.
- `scite/scripts/` — auxiliary/build-generation scripts

**Critical finding:** Open-source SciTE provides **first-party platform layers only for `win32/` and `gtk/`—there is no open-source `scite/cocoa/` directory** ([scintilla.org](https://www.scintilla.org), [SourceForge](https://sourceforge.net/p/scintilla/code/ci/default/tree/)). Neil Hodgson distributes the native Cocoa edition of SciTE commercially on the **Mac App Store** ([SciTEDownload.html](https://www.scintilla.org/SciTEDownload.html)). Thus, while **Scintilla** supports Cocoa natively, **SciTE's platform layer must be implemented fresh** (or adapted to bridge into Tauri/Rust/Cocoa) if reusing `scite/src/`.

### 2.2 Subsystem-by-Subsystem Reuse & Coupling Assessment

| Subsystem | Key Upstream Files | Classification | Details & Platform Assumptions |
| :--- | :--- | :--- | :--- |
| **Properties Engine** (`SciTEGlobal.properties`, `SciTEUser.properties`, language `.properties`, `SciTEDirectory.properties`, `SciTE.properties`, `import`, expansion, env vars) | `src/PropSetFile.h/.cxx`, `src/SciTEProps.cxx` | **Mostly portable (needs path/env adapters)** | Handles key-value parsing, variable expansion, `import` directives, hierarchical overrides (`Global` → `User` → `Directory` → local), and platform conditionals including **`if PLAT_MAC`**, `if PLAT_WIN`, `if PLAT_GTK` ([SciTEDoc.html](https://www.scintilla.org/SciTEDoc.html)). Coupling: locating the global/user config directories (`SciTEGlobal.properties`, `SciTEUser.properties` / `.SciTEUser.properties`) and reading OS environment variables are delegated via `FilePath` / platform hooks in `SciTEWin`/`SciTEGTK`. |
| **Lua Scripting Integration** | `src/LuaExtension.h/.cxx`, `scite/lua/` (Lua 5.3), `src/Extender.h`, `src/MultiplexExtension.h` | **Highly portable** | Embeds Lua 5.3 (upgraded in SciTE 4.0.0, Aug 2017; no 5.4/5.5 upgrade recorded in `SciTEHistory.html`) with all standard libraries ([SciTELua.html](https://www.scintilla.org/SciTELua.html), [SciTEHistory.html](https://www.scintilla.org/SciTEHistory.html)). Connects to SciTE exclusively through the abstract `Extension` interface (`OnOpen`, `OnSave`, `OnChar`, etc.) and `MultiplexExtension` ([SciTEExtension.html](https://www.scintilla.org/SciTEExtension.html)). Note: standard Lua `os.execute` / `io.popen` behavior depends on OS shell/sandbox constraints. |
| **Build / External Commands & Tools Menu** | `src/JobQueue.h/.cxx`, `src/SciTEProps.cxx`, `win32/` / `gtk/` process runners | **Split (queue portable; execution platform-coupled)** | `JobQueue` models queued commands, flags, and build/go/compile state portably, and `SciTEProps` parses `command.*` / `Tools` definitions. Actual subprocess spawning, shell quoting, async pipe reading, termination (`StopExecute`), and signal/exit-code handling live in `SciTEWin` (Win32 pipes/processes) and `SciTEGTK` (POSIX/GLib/GTK) ([SciTEDoc.html](https://www.scintilla.org/SciTEDoc.html)). Note also macOS App Sandbox restrictions documented by `SciTEUnboxed` ([scintilla.org](https://www.scintilla.org/SciTEDownload.html)). |
| **Output Pane** | `src/SciTEBase.h/.cxx` (`wOutput`), `errorlist` lexer (Lexilla) | **Split (content/lexer logic portable; view/layout host-coupled)** | Uses a second Scintilla instance styled with Lexilla's `errorlist` lexer; F4 / Shift+F4 error/match jumping is driven by `SciTEBase` ([SciTEDoc.html](https://www.scintilla.org/SciTEDoc.html)). Hosting the pane, vertical/horizontal split chrome, resizing, and visibility belong to the platform layer (`SciTEWinBar.cxx` / `SciTEGTK.cxx` / Tauri+Cocoa). |
| **Find / Replace & Find in Files** | `src/SciTEBase.h/.cxx`, `src/MatchMarker.*`, `src/FileWorker.h/.cxx`, `scintilla/src/RESearch.cxx` (or `std::regex`) | **Split (search flags/markers/buffer logic portable; UI & Find-in-Files execution platform-divergent)** | Basic regex uses Scintilla's built-in `RESearch` or C++ `std::regex` (`SCFIND_REGEXP`) ([SciTEDoc.html](https://www.scintilla.org/SciTEDoc.html)). **Find in Files** historically delegates to an external `grep`-style command feeding the output pane ([SciTEDoc.html](https://www.scintilla.org/SciTEDoc.html)), **and diverges between platforms**: in **SciTE 5.6.6**, GTK switched Find in Files from a separate process to a **thread** ([SciTEHistory.html](https://www.scintilla.org/SciTEHistory.html)). Dialogs and strips live in platform code (`win32/SciTEWinDlg.cxx`, `gtk/SciTEGTK.cxx`, `src/Strips.*` wrappers). |
| **Sessions** | `src/SciTEBase.h/.cxx`, `src/SciTEBuffers.cxx`, `src/FilePath.h` | **Mostly portable** | Sessions are stored as `.session` property files (`save.session`, `session.bookmarks`, `session.folds`, disabled when `buffers=0`) ([SciTEDoc.html](https://www.scintilla.org/SciTEDoc.html)). Requires platform `FilePath` (encoding/path separator/stat) and default session-file location. |
| **Localization** | `src/SciTEProps.cxx`, `locale.properties` | **Mostly portable (UI-string application is host-coupled)** | Loads `original=localized` mappings from `locale.properties` (with `&` mnemonics, `^0`/`^1` positional substitutions, and `translation.missing` debugging marker) ([SciTEDoc.html](https://www.scintilla.org/SciTEDoc.html)). Note GTK-specific caveats around `/` in menu labels ([SciTEDoc.html](https://www.scintilla.org/SciTEDoc.html)). Applying translated strings to native macOS menus or React/Tauri dialogs requires mapping through the host UI layer. |
| **Dialogs, Bars & Menus** | `src/GUI.h`, `src/Strips.*`, `win32/SciTEWinBar.cxx`, `win32/SciTEWinDlg.cxx`, `win32/GUIWin.cxx`, `gtk/SciTEGTK.cxx`, `gtk/GUIGTK.cxx`, `gtk/Widget.h` | **Platform-specific (must implement / bridge)** | `SciTEBase.h` defines pure virtual hooks (`= 0`) for platform UI such as `DestroyFindReplace()`, `GoLineDialog()`, `AbbrevDialog()`, `TabSizeDialog()`, plus virtual notifications (`UIClosed()`, `UIHasFocus()`) ([SourceForge](https://sourceforge.net/p/scintilla/code/ci/default/tree/)). `GUI.h` defines `namespace GUI` (`gui_char` — `wchar_t` on Win32 vs UTF-8 `char` on Unix/GTK — `Window`, `ScintillaWindow`). In a Tauri 2 + Cocoa architecture, dialogs/menus/bars will be implemented in React/Tauri or native Cocoa behind these interfaces. |
| **SciTEBase & `IFaceTable`** | `src/SciTEBase.h/.cxx`, `src/SciTEBuffers.cxx`, `src/SciTEIO.cxx`, `src/IFaceTable.h/.cxx` | **Portable core with virtual seam** | `SciTEBase` centralizes buffers, I/O, commands, properties, extensions, and Scintilla control interaction. `IFaceTable` is generated from `Scintilla.iface` and maps Scintilla messages/properties/constants for dynamic access (e.g., Lua) ([SourceForge](https://sourceforge.net/p/scintilla/code/ci/default/tree/)). Platform-specific subclasses (`SciTEWin`, `SciTEGTK`) inherit from `SciTEBase`. |
| **Director / External IPC** | `src/Extender.h`, `win32/DirectorExtension.cxx`, `gtk/` Director | **Platform-specific** | Implements external editor control (`WM_COPYDATA` on Windows; platform IPC on GTK) ([SciTEDirector.html](https://www.scintilla.org/SciTEDirector.html)). Optional for initial macOS port or replaceable with Tauri/Unix socket IPC behind `Extension`. |
| **Exporters & Utilities** | `src/ExportHTML.cxx`, `src/ExportPDF.cxx`, `src/Utf8_16.*`, `src/StringList.*`, `src/StringHelpers.*`, `src/MatchMarker.*`, `src/Cookie.*` | **Highly portable** | Pure C++ utilities and styled-buffer exporters compiled into both Win32 and GTK builds. |

### 2.3 Key Platform Boundary Constraints (`GUI.h` & `SciTEBase`)

- `GUI::gui_char` abstracts wide UTF-16 strings (`wchar_t` on Win32) vs narrow UTF-8 strings (`char` on POSIX/GTK). On macOS, UTF-8 `char` matches POSIX, Foundation (`UTF8String`), and Rust/Tauri strings cleanly.
- `SciTEBase` uses pure virtual methods (`= 0`) to demand dialogs and UI operations from its subclass, making a **headless/adapter subclass** (e.g., `SciTEHost` / `SciTETauri`) architecturally feasible **if** `GUI.h` and `FilePath` get a macOS/POSIX implementation and `FileWorker`/process spawning are backed by POSIX/Grand Central Dispatch or Rust/Cocoa callbacks.
- Exact line-by-line counts of `#ifdef PLAT_WIN` / `#ifdef GTK` / `#ifdef __APPLE__` inside `scite/src/` in 5.7.0 require inspecting the unpacked tarball (see Gaps).

---

## 3. Licenses, Copyright Notices, Bundled Dependencies & Branding

### 3.1 Scintilla, Lexilla, and SciTE License Text

All three projects share the same permissive HPND-style license (often described on `scintilla.org` as similar to the Python license). Verified verbatim text from [`scintilla.org/License.txt`](https://www.scintilla.org/License.txt) and [`ScintillaOrg/lexilla/blob/master/License.txt`](https://github.com/ScintillaOrg/lexilla/blob/master/License.txt):

```text
License for Lexilla, Scintilla, and SciTE

Copyright 1998-2021 by Neil Hodgson <neilh@scintilla.org>
All Rights Reserved

Permission to use, copy, modify, and distribute this software and its 
documentation for any purpose and without fee is hereby granted, 
provided that the above copyright notice appear in all copies and that 
both that copyright notice and this permission notice appear in 
supporting documentation.

NEIL HODGSON DISCLAIMS ALL WARRANTIES WITH REGARD TO THIS SOFTWARE, 
INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS, IN 
NO EVENT SHALL NEIL HODGSON BE LIABLE FOR ANY SPECIAL, INDIRECT OR 
CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS 
OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE 
OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE 
OR PERFORMANCE OF THIS SOFTWARE.
```

**Obligations for SciTE Community Edition:**
- Free/open-source and commercial redistribution and modification are permitted **without fee**.
- Both the **copyright notice** and **permission notice** must appear in all copies and supporting documentation (e.g., app bundle `LICENSES/`, About dialog, repo `THIRD_PARTY_NOTICES.md`).

### 3.2 Bundled Third-Party Dependencies Verified

| Component | Location | Author / Copyright | License | Primary Source |
| :--- | :--- | :--- | :--- | :--- |
| **Lua 5.3** | `scite/lua/` (`COPYRIGHT` shipped as `luaCOPYRIGHT`) | Copyright © 1994–2007+ Lua.org, PUC-Rio *(exact end year in `scite/lua/COPYRIGHT` for 5.7.0 should be confirmed from tarball)* | **MIT License** | [SciTELua.html](https://www.scintilla.org/SciTELua.html), [lua.org](https://www.lua.org) |
| **`RESearch` regex engine** | `scintilla/src/RESearch.cxx`, `RESearch.h` | Ozan S. Yigit (Dept. of Computer Science, York University); C++ port/modifications by Neil Hodgson, Philippe Lhoste, Michael Mullin | **Public Domain** (derived from software tools books and Conroy's `grep`, not licensed Unix source) | Source header in `scintilla/src/RESearch.cxx` (mirrors) |
| **`Utf8_16` encoding helpers** | `scite/src/Utf8_16.h/.cxx` | Copyright © 2002 Scott Kirkwood | Scintilla/SciTE permissive terms | Source header in `scite/src/Utf8_16.*` |
| **Unicode tables** | Scintilla / Lexilla character category & case conversion | Updated to **Unicode 17** in 5.6.8 / Lexilla 5.5.5 | Generated under Scintilla/Lexilla (Unicode Data Files license notice inside unpacked tarball **unverified** — check in tarball) | [ScintillaHistory.html](https://www.scintilla.org/ScintillaHistory.html), [LexillaHistory.html](https://www.scintilla.org/LexillaHistory.html) |

### 3.3 SciTE Name, Branding & Mac App Store Considerations

1. **No trademark policy on `scintilla.org`:** Searching all of `scintilla.org` for `"trademark"`, `"registered"`, `"use the name"`, or `"renamed"` returned **no** trademark claims, registration notices, or branding restriction rules ([scintilla.org](https://www.scintilla.org)).
2. **No explicit trademark grant either:** The HPND-style `License.txt` grants copyright/software rights ("use, copy, modify, and distribute this software and its documentation") and is silent on trademarks or product naming ([License.txt](https://www.scintilla.org/License.txt)).
3. **Commercial Mac App Store context:** Upstream explicitly states that **for macOS, SciTE is available as a commercial purchase from the Mac App Store**, while Windows and Linux builds are free open-source downloads ([SciTEDownload.html](https://www.scintilla.org/SciTEDownload.html)). Neil Hodgson also publishes **`SciTEUnboxed 5.7.0`**, a beta non-sandboxed companion build that **refuses to run unless the matching Mac App Store version of SciTE is installed** ([scintilla.org](https://www.scintilla.org/SciTEDownload.html)):
   - Sandboxed App Store data path: `~/Library/Containers/org.scintilla.SciTE`
   - `SciTEUnboxed` data path: `~/Library/Application Support/org.scintilla.SciTE`
4. **Bundle identifier / container collision risk:** Regardless of branding, SciTE Community Edition **must NOT** use `org.scintilla.SciTE` as its macOS bundle identifier or store files in `~/Library/Containers/org.scintilla.SciTE` / `~/Library/Application Support/org.scintilla.SciTE` unless explicitly coordinating with upstream, to avoid colliding with existing App Store SciTE installs.
5. **Recommended action before public release:** Because there is no explicit upstream policy granting or prohibiting a free third-party macOS distribution using the name **"SciTE"** (e.g., *SciTE Community Edition* / *SciTE++*), send a brief courtesy inquiry to Neil Hodgson (`neilh@scintilla.org` or `scite-interest`) confirming the name, disclaimer ("unofficial community build, not affiliated with Neil Hodgson / Mac App Store SciTE"), and distinct macOS bundle ID/icon prior to public release.

---

## 4. Unverified / Open Gaps

Because this audit relied on web-indexed primary sources rather than extracting the live `scintilla570.tgz`, `lexilla560.tgz`, and `scite570.tgz` tarballs locally, the following items **remain unverified** and should be checked directly in the unpacked archives (Milestone 1 follow-up task):

1. **Exact tarball SHA-256 checksums & download filenames** for `scintilla570.tgz`, `lexilla560.tgz`, and `scite570.tgz` (needed for the **Upstream Version Manifest**).
2. **Exact minimum Xcode / Apple Clang version** required to compile Scintilla 5.7.0, Lexilla 5.6.0, and SciTE 5.7.0 with `-std=c++20` on macOS 12+ (release notes explicitly verified GCC 14 and MSVC 2022, not an exact Xcode/Apple Clang number).
3. **Exact `scintilla/cocoa/ScintillaFramework/ScintillaFramework.xcodeproj/project.pbxproj` settings** in 5.7.0: `MACOSX_DEPLOYMENT_TARGET`, `ARCHS`, `CLANG_CXX_LANGUAGE_STANDARD`, `GCC_ENABLE_OBJC_ARC`, and exact list of Objective-C++ / C++ source files compiled into `ScintillaFramework` vs. `ScintillaView`.
4. **Exact `lexilla/src/makefile` flags** in 5.6.0 for macOS universal binaries (`arm64` + `x86_64`), `-std=c++20`, `-mmacosx-version-min=12.0`, and `install_name` (`@rpath/liblexilla.dylib`).
5. **Exact per-file `#ifdef` coupling audit in `scite/src/` (5.7.0):** line-level inventory of `PLAT_WIN`, `PLAT_GTK`, `PLAT_MAC`, `GTK`, `_WIN32`, `__APPLE__` across `SciTEBase.*`, `SciTEProps.cxx`, `SciTEIO.cxx`, `SciTEBuffers.cxx`, `JobQueue.cxx`, `FileWorker.*`, `FilePath.*`, `GUI.h`, `Strips.*`, and the full list of pure virtual methods on `SciTEBase` (5.7.0).
6. **Complete third-party license audit of every file inside the three 5.7.0/5.6.0 tarballs**, specifically:
   - Exact copyright year range and license text inside `scite/lua/COPYRIGHT` (and exact Lua patch version, e.g., `5.3.x`, confirmed via `LUA_RELEASE` in `lua.h` — search notes cited SciTE 4.0.0 moving to Lua 5.3 with no later upgrade in `SciTEHistory.html`).
   - Exact `License.txt` copyright year in the 5.7.0/5.6.0 tarballs (web page shows `1998-2021`).
   - Any per-lexer, icon/XPM, Python script, or Unicode 17 data-file license/copyright headers inside `lexilla/lexers/`, `scite/gtk/`, `scite/win32/`, `scite/scripts/`, and `scintilla/src/`.
7. **Exact legal/trademark status of "SciTE" and "Scintilla"** (USPTO / IP Australia / EUIPO trademark registries were **not** queried; only `scintilla.org` and mailing-list primary sources were searched) and Neil Hodgson's personal position on a free open-source macOS app named *SciTE Community Edition* outside the Mac App Store.
