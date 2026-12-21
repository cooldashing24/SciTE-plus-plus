# Compatibility Exceptions Ledger

Tracks every intentional divergence, deferral, or known defect between **SciTE++** (macOS v1.0) and upstream **SciTE 5.7.0**.

## Schema

- **ID:** Stable identifier (`EXC-NNN`) referenced by Compatibility Suite tests and release notes.
- **Status:** `intentional-platform` | `deferred` | `known-bug`
- **Tracking:** Link to the GitHub issue or ADR explaining the boundary.

## Initial Entries

| ID | Area | Upstream Behavior | SciTE++ (macOS) Behavior | Reason | Status | Tracking |
| :--- | :--- | :--- | :--- | :--- | :--- | :--- |
| `EXC-001` | Build & external commands | Windows `.properties` commands use `cmd.exe`, `.bat`, backslash paths, and Win32-only subsystems (`gui`/`help`). | Commands execute through POSIX `/bin/sh -c` behind the macOS process-spawn/pipe adapter. Windows-to-macOS command mapping rules are refined post-map. | Operating-system shell differences; zero Windows emulation in v1.0. | `intentional-platform` | [ADR-0003](../adr/0003-scitebase-adapter-and-dual-scintilla.md) |
| `EXC-002` | Director IPC | Win32 `WM_COPYDATA` / GTK Director external editor control IPC. | Not implemented in macOS v1.0; `Extension` seam preserved for optional future Unix-socket/Tauri IPC. | Platform-specific IPC deferred beyond initial macOS release. | `deferred` | [ADR-0003](../adr/0003-scitebase-adapter-and-dual-scintilla.md) |
| `EXC-003` | Default config & data paths | Commercial macOS SciTE uses `org.scintilla.SciTE` (`~/Library/Containers/org.scintilla.SciTE`, `~/Library/Application Support/org.scintilla.SciTE`). | Uses SciTE++-owned bundle ID and directories (e.g. `~/Library/Application Support/SciTE++/`), while still honoring explicit `$SciTE_HOME` and `$SciTE_USERHOME` env vars. | Avoid colliding with upstream Mac App Store SciTE installs. | `intentional-platform` | [ADR-0003](../adr/0003-scitebase-adapter-and-dual-scintilla.md) |
| `EXC-004` | Lowest-precedence `propsPlatform` defaults | Upstream `SciTEGlobal.properties` leaves `background.open.size`/`background.save.size` small and comments out `session.bookmarks`/`session.folds`. It also lists `rust` under `imports.exclude` (`SciTEGlobal.properties:577`). | `SciTEHostImpl` seeds `propsPlatform` with `background.open.size=100000000`, `background.save.size=100000000`, `session.bookmarks=1`, and `session.folds=1` (all overridable by `SciTEGlobal.properties`/`SciTEUser.properties`). Upstream `imports.exclude` (including `rust`) is left intact; callers can override it in `SciTEUser.properties` or via `set_language`. | Prevent detached `FileLoader` threads on hosts without an OS event loop and preserve bookmarks/folds in `.session` files by default without modifying upstream `.properties`. | `intentional-platform` | [ADR-0003](../adr/0003-scitebase-adapter-and-dual-scintilla.md) |
