# Throwaway Prototype: Tauri 2 + Cocoa Scintilla (`#5`)

**Question:** Can a throwaway **Tauri 2 + Cocoa `Scintilla`** prototype reliably serve as the **Native Editor Host** on macOS?

This code is **throwaway** and lives only on branch `prototype/tauri-cocoa-scintilla` (never merged into `main`).

## Run (one command after vendor fetch)

```bash
cd prototype/tauri-cocoa-scintilla
./scripts/fetch-vendor.sh   # downloads Scintilla 5.7.0 + Lexilla 5.6.0 & verifies SHA-256
pnpm install
pnpm tauri dev
```

## What to test interactively

1. Typing & responsiveness (zero keystroke/buffer IPC through React/Rust).
2. Standard shortcuts (`Cmd+C`, `Cmd+V`, `Cmd+X`, `Cmd+A`, `Cmd+Z`, `Cmd+Shift+Z`, `Cmd+O`, `Cmd+S`).
3. Scrolling (trackpad smooth scroll, scrollbar, rapid scroll to top/bottom).
4. Live window resizing (drag window corners/edges rapidly).
5. Focus handoff between the React `<input>` (top strip) and `ScintillaView` (including Edit menu enable/disable + `Cmd+C/V/X/A/Z`).
6. Lexilla 5.6.0 syntax highlighting and code folding (`cpp`, `python`, `rust`, `plain`).
7. Native `NSOpenPanel` / `NSSavePanel` sheet z-order and focus return.
8. Baseline cold startup time (logged to stdout + top strip) and RSS memory (`ps -o rss= -p <pid>`).
