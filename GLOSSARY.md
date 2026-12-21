# SciTE Community Edition

Cross-platform desktop implementation of SciTE built around the original Scintilla and Lexilla engines and a Tauri 2 shell, targeting macOS first and Windows/Linux next.

## Language

**Native Editor Host**:
The platform-specific native host (Cocoa on macOS, Win32 on Windows, GTK on Linux) that embeds Scintilla for both the editor and output pane, owns the document buffer, and exposes a narrow C-compatible boundary to Rust.
_Avoid_: JS editor, WebView editor, editor wrapper

**Classic SciTE Mode**:
The default interface mode preserving SciTE's familiar layout, keyboard shortcuts, menu structure, and `.properties` configuration behavior.
_Avoid_: Legacy mode, basic mode

**Enhanced Mode**:
The optional interface mode that adds modern conveniences (such as an optional file browser sidebar and modern themes) on top of the same **Native Editor Host** and configuration.
_Avoid_: Modern mode, pro mode

**Compatibility Suite**:
The automated test suite comparing SciTE Community Edition behavior (configuration, editing, lexer selection, commands, Lua scripting, find/replace) against upstream SciTE.
_Avoid_: Parity checks, smoke tests

**Upstream Version Manifest**:
The pinned record of tested upstream SciTE, Scintilla, and Lexilla versions used by builds so upgrades cannot silently break compatibility.
_Avoid_: Lockfile, dependency pins
