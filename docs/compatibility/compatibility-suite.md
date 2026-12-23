# SciTE Compatibility Suite Specification

Defines the automated verification contract and milestone release bars for **SciTE++** against the pinned **Upstream Version Manifest** ([upstream-manifest.json](../../upstream-manifest.json)).

> Full SciTE compatibility must **never** be claimed until the v1.0 Release Gate passes with zero unaddressed P0/P1 failures and every intentional divergence recorded in [exceptions.md](./exceptions.md).

## Test Harness Architecture

1. **Primary headless C++ driver:** Links `SciTEHost` (`native/common/`) + Scintilla `5.7.0` + Lexilla `5.6.0` + bundled Lua `5.3.4` directly against a minimal headless platform stub (fast, deterministic, runs in CI on every PR).
2. **Targeted macOS UI/Cocoa checks:** Verifies native `ScintillaView` embedding, dual-pane resizing, focus handoff, `PredefinedMenuItem` Edit routing, IME/clipboard behavior, native `NSOpenPanel`/`NSSavePanel` sheets, and zero missing-cursor warnings.
3. **Upstream differential oracle:** Generates golden fixtures from open-source **upstream SciTE 5.7.0** (Linux/GTK reference build in CI via the `upstream-oracle` job in `.github/workflows/ci.yml`, since no open-source `scite/cocoa/` exists upstream). The runner lives under `tests/compat/oracle/` (`run_gtk_oracle.sh`, `oracle_probe.lua`, and `compare_oracle.py`), with SciTE++ snapshots produced by `tests/compat/oracle_dump.cpp` (`scite_oracle_dump`). Compares resolved property maps, 16-language lexer/style/fold snapshots, Find/Replace outputs, Lua 5.3.4 outputs, and `.session` round-trip serialization (modulo allowlisted `EXC-NNN` exceptions in `tests/compat/golden/exceptions.allowlist`).

## Vendoring & Upstream Upgrade Policy

- Raw upstream tarballs (`scintilla570.tgz`, `lexilla560.tgz`, `scite570.tgz`) are **never** committed to git.
- Build/CI scripts fetch archives from [upstream-manifest.json](../../upstream-manifest.json), verify SHA-256 checksums, unpack into gitignored `third_party/`, and cache by SHA-256.
- Any local patch to upstream source must live under `native/patches/` and be listed in `upstream-manifest.json#patches` with its rationale and upstream reference.
- Bumping any component version requires updating `upstream-manifest.json`, regenerating differential golden fixtures if intended, and passing the Compatibility Suite.

## 5-Category Test Matrix

| Category | Coverage | Pass Criteria |
| :--- | :--- | :--- |
| **1. Configuration** | `SciTEGlobal.properties`, `SciTEUser.properties`, language `.properties`, `import`, `$(var)` expansion, `$SciTE_HOME`/`$SciTE_USERHOME` overrides, `.editorconfig`, `locale.properties` | Resolved key/value maps match upstream SciTE golden output; missing/override precedence matches exactly. |
| **2. Editing** | `UTF-8`/`UTF-16` detection, EOL detection/conversion (`LF`/`CRLF`/`CR`), undo/redo grouping, multi-selection, auto-indent, tab width / `use.tabs`, bookmarks, folding, Find/Replace (case, whole-word, word-start, regex, backslash transforms, in-selection, replace-all), `MatchMarker` | Buffer bytes, selection ranges, EOL mode, undo stack boundaries, and marker sets match expected/golden output. |
| **3. Languages (16-language gate)** | Extension mapping, lexer selection, representative style-run snapshot (comment, keyword, string, number), and fold levels (see table below). All 125 Lexilla lexers stay compiled in the app. | Exact lexer selection and style-ID/fold-level snapshot parity against upstream golden fixtures. |
| **4. Application Features** | Bundled Lua `5.3.4` (`scite.*`/`editor.*`/`output.*`, startup script, `OnOpen`/`OnSave`), `JobQueue` + POSIX command execution + `wOutput` `errorlist` + F4 jump target, Find-in-Files worker thread + cancel, `.session` round-trip (files, active buffer, caret, bookmarks, folds), `Export{HTML,PDF,RTF,TEX,XML}` | Deterministic Lua stdout/buffer mutations, parsed error-jump file/line pairs, cancellable Find-in-Files hits in `wOutput`, lossless `.session` reload, non-empty valid export outputs. |
| **5. Upstream Differential Parity** | Golden fixtures produced by upstream SciTE `5.7.0` (Linux/GTK CI build) | Zero unexpected diffs across categories 1–4; every intentional divergence linked to an entry in [exceptions.md](./exceptions.md). |

## Initial 16-Language Lexilla Gate Matrix

*(Plus `plain`/`null` baseline; verified against committed normalized golden fixtures by CTest target `lang_matrix_gate` in `tests/compat/lang_matrix_test.cpp`, with inputs under `tests/compat/fixtures/languages/`, goldens under `tests/compat/golden/languages/`, and `EXC-NNN` divergence allowlist in `tests/compat/golden/exceptions.allowlist`.)*

1. C
2. C++
3. Python
4. JavaScript
5. TypeScript
6. Rust
7. Go
8. Java
9. C#
10. HTML
11. CSS
12. JSON
13. YAML
14. Markdown
15. SQL
16. Shell / Bash

## Gates

### Sprint 1 Gate (Tracer Bullet)
- `upstream-manifest.json` fetch + SHA-256 verification runs cleanly in CI.
- `native/common/` compiles `editor_api.h` / `editor_events.h` ([c-abi-seam.md](../architecture/c-abi-seam.md)) + `SciTEHost` stub.
- macOS Tauri 2 app opens, edits, and saves a real file with dual native `ScintillaView`s (`wEditor` + `wOutput`).
- Zero keystroke/buffer IPC verified.
- Headless smoke slice passes: properties load, `C++` / `Python` / `Rust` lexers, basic Find/Replace, `.session` round-trip.

### v1.0 Release Gate (Required Before Claiming SciTE Compatibility)
- **100% pass** across all 5 Compatibility Suite categories (including all 16 languages and upstream differential golden fixtures).
- **Zero** open P0/P1 `known-bug` entries in [exceptions.md](./exceptions.md); every `intentional-platform` / `deferred` entry disclosed in release notes.
- `scintilla/cocoa/res/*.png` cursor assets bundled (zero missing-cursor warnings on startup).
- Large-file & performance benchmark protocol passed.
- File-by-file third-party license-header sweep completed.
- Courtesy SciTE branding outreach to Neil Hodgson (`neilh@scintilla.org` / `scite-interest`) resolved.
- Universal macOS (`arm64` + `x86_64`) app signed and notarized.
