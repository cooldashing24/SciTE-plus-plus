---
name: SciTE++ Classic SciTE Mode
description: Lightweight, OS-native docked chrome for original Scintilla/Lexilla editing on macOS first.
colors:
  chrome-surface: "#f3f4f6"
  chrome-elevated: "#ffffff"
  chrome-hover: "#e5e7eb"
  chrome-active: "#d8dce2"
  chrome-border: "#cfd4dc"
  chrome-border-strong: "#b4bbc5"
  splitter-top: "#c2c8d1"
  splitter-bottom: "#e1e4e8"
  workspace-well: "#eef0f3"
  ink-primary: "#1f2328"
  ink-secondary: "#4b5563"
  ink-muted: "#59636e"
  ink-disabled: "#8c959f"
  accent: "#0969da"
  accent-deep: "#0550ae"
  accent-border: "#80c2f7"
  accent-soft: "#ddf4ff"
  dirty-amber: "#9a6700"
  danger: "#b42318"
  danger-soft: "#fef3f2"
  ok-green: "#116329"
typography:
  ui-body:
    fontFamily: "-apple-system, BlinkMacSystemFont, \"SF Pro Text\", \"Helvetica Neue\", system-ui, sans-serif"
    fontSize: "12px"
    fontWeight: 400
    lineHeight: 1.3
  ui-label:
    fontFamily: "-apple-system, BlinkMacSystemFont, \"SF Pro Text\", \"Helvetica Neue\", system-ui, sans-serif"
    fontSize: "12px"
    fontWeight: 500
    lineHeight: 1.3
  tab-active:
    fontFamily: "-apple-system, BlinkMacSystemFont, \"SF Pro Text\", \"Helvetica Neue\", system-ui, sans-serif"
    fontSize: "12px"
    fontWeight: 600
    lineHeight: 1.3
  status:
    fontFamily: "-apple-system, BlinkMacSystemFont, \"SF Pro Text\", \"Helvetica Neue\", system-ui, sans-serif"
    fontSize: "11px"
    fontWeight: 400
    lineHeight: 1.3
    fontFeature: "\"tnum\""
  dialog-title:
    fontFamily: "-apple-system, BlinkMacSystemFont, \"SF Pro Text\", \"Helvetica Neue\", system-ui, sans-serif"
    fontSize: "13px"
    fontWeight: 600
    lineHeight: 1.25
rounded:
  none: "0px"
  sm: "4px"
  pill: "999px"
spacing:
  xxs: "2px"
  xs: "4px"
  sm: "6px"
  md: "8px"
  lg: "10px"
  xl: "12px"
  dialog-pad: "16px"
components:
  toolbar-btn:
    backgroundColor: "transparent"
    textColor: "{colors.ink-primary}"
    typography: "{typography.ui-label}"
    rounded: "{rounded.sm}"
    padding: "0 8px"
    height: "24px"
  toolbar-btn-hover:
    backgroundColor: "{colors.chrome-hover}"
    textColor: "{colors.ink-primary}"
  toolbar-btn-active:
    backgroundColor: "{colors.chrome-active}"
    textColor: "{colors.ink-primary}"
  toolbar-btn-pressed:
    backgroundColor: "{colors.accent-soft}"
    textColor: "{colors.accent-deep}"
  toolbar-btn-disabled:
    backgroundColor: "transparent"
    textColor: "{colors.ink-disabled}"
  tab-inactive:
    backgroundColor: "{colors.chrome-surface}"
    textColor: "{colors.ink-secondary}"
    typography: "{typography.ui-label}"
    rounded: "{rounded.none}"
    padding: "0 10px"
    height: "26px"
  tab-active:
    backgroundColor: "{colors.chrome-elevated}"
    textColor: "{colors.ink-primary}"
    typography: "{typography.tab-active}"
    rounded: "{rounded.none}"
    padding: "0 10px"
    height: "26px"
  input-field:
    backgroundColor: "{colors.chrome-elevated}"
    textColor: "{colors.ink-primary}"
    typography: "{typography.ui-body}"
    rounded: "{rounded.sm}"
    padding: "0 8px"
    height: "24px"
  find-flag-active:
    backgroundColor: "{colors.accent-soft}"
    textColor: "{colors.accent-deep}"
    rounded: "{rounded.sm}"
    padding: "0 6px"
    height: "22px"
  button-primary:
    backgroundColor: "{colors.accent}"
    textColor: "{colors.chrome-elevated}"
    typography: "{typography.ui-label}"
    rounded: "{rounded.sm}"
    padding: "0 12px"
    height: "26px"
  button-primary-hover:
    backgroundColor: "{colors.accent-deep}"
    textColor: "{colors.chrome-elevated}"
  status-bar:
    backgroundColor: "{colors.chrome-surface}"
    textColor: "{colors.ink-secondary}"
    typography: "{typography.status}"
    padding: "0 10px"
    height: "24px"
---

# Design System: SciTE++ Classic SciTE Mode

<!-- impeccable:design-map -->
Name: SciTE++ Classic SciTE Mode
Colors: primary: accent #0969da; neutral: chrome-surface #f3f4f6; semantic: dirty-amber #9a6700; neutral: chrome-elevated #ffffff; neutral: chrome-hover #e5e7eb; neutral: chrome-active #d8dce2 (+5 more in the sidecar)
Fonts: -apple-system (ui-body, ui-label, tab-active, status, dialog-title)
Type sizes: ui-body 12px, ui-label 12px, tab-active 12px, status 11px, dialog-title 13px
Spacing: xxs 2px, xs 4px, sm 6px, md 8px, lg 10px, xl 12px, dialog-pad 16px
Radius: none 0px, sm 4px, pill 999px
North Star: "The Precision Instrument Frame"
Rules:
- The Airspace Boundary Rule. React chrome never overlays transparent, absolute, or floating HTML elements on top of `wEditor` or `wOutput`.
- The Quiet Frame Rule. Inactive chrome stays strictly neutral (#f3f4f6 / #4b5563 / #cfd4dc).
Elevation:
- None (flat chrome): Toolbar, tab strip, inline Find/Replace strip, status bar, splitter, and dialog cards use box-shadow: none and 1px hairline borders.
- Focus Ring: 0 0 0 2px rgba(9, 105, 218, 0.35)
Don't:
- Don't render HTML modal dialogs, popovers, or floating search bars over native `ScintillaView` panes (`WKWebView`/AppKit airspace conflict).
- Don't introduce drop shadows, frosted glass/blur, gradients, display fonts, or decorative marketing chrome inside Classic SciTE Mode.
- Don't route keystrokes, `SCN_CHARADDED`, or full document contents through React/Rust IPC to populate chrome controls or status readouts.
- Don't invent custom SciTE theme colors inside Classic SciTE Mode chrome—editor syntax and background themes come from Scintilla/Lexilla `.properties` files.
Do:
- Do dock every chrome band (toolbar, tab strip, inline Find/Replace strip, status bar) into the exact vertical/horizontal pixel budget and push updated `SciteRect` bounds to the Native Editor Host on every visibility change.
- Do keep `font-variant-numeric: tabular-nums` on the status bar (`11px`) so live cursor updates never cause horizontal shift.
- Do use native OS menus, `NSOpenPanel`/`NSSavePanel`, `NSAlert`, and `About`—and dedicated lightweight Tauri child windows for `GoLine`, `TabSize`, `Parameters`, `Abbrev`, and `FindInFiles`.
- Do provide complete hover, focus-visible, active, toggled, disabled, and error states on every control, using `#0969da` focus rings and `#b42318` error feedback.
- Do keep motion utilitarian and fast (`100–150ms` ease on hover/color changes only; zero layout animation when resizing native panes).
Components (9): Toolbar (`38px`), Tab Strip (`26px`), Status Bar (`24px`), Child Dialog Windows, Pane Splitter (`5px`), Toolbar Button, Compact Text Input, Dialog Primary Button, Status Bar
Full: .impeccable/design-full.md (read a section when you need its detail)
