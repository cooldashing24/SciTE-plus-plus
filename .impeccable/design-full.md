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

## Overview

**Creative North Star: "The Precision Instrument Frame"**

Classic SciTE Mode is intentionally quiet, compact, and familiar. The native Scintilla document editor (`wEditor`) and output pane (`wOutput`) own the working canvas; React chrome exists only as crisp, non-overlapping frame bands around those native panes—toolbar, tab strip, optional inline Find/Replace strip, splitter, and status bar—plus lightweight dedicated child dialog windows for secondary tasks. Nothing floats transparently over native `ScintillaView` surfaces.

Every surface honors macOS desktop restraint and SciTE's low-latency utility: cool neutral gray chrome frames the white native editor well, crisp hairline borders separate adjacent bands without drop shadows, and a single signal blue accent marks keyboard focus, active selection, toggled flags, and primary dialog confirmation. Familiarity is the goal: a longtime SciTE or macOS developer should trust every control on first glance without pausing at decorative styling.

**Key Characteristics:**
- Non-overlapping docked chrome bands measured in exact integer pixels so native Scintilla views align flush with React layout.
- Flat tonal surfaces separated by 1px hairline borders—no blur, no glassmorphism, no decorative shadows.
- Fixed system sans typography with tabular numerals in the status bar so live caret coordinates never jitter.
- Single restrained accent color for focus, selection, pressed toggles, and primary actions; semantic amber, red, and green reserved strictly for unsaved state, errors/no-match, and ready/success states.
- Native OS controls for menus, Open/Save sheets, Alerts, and About; dedicated Tauri child windows for `GoLine`, `TabSize`, `Parameters`, `Abbrev`, and `FindInFiles`.

## Colors

A restrained cool-neutral desktop palette anchored by one signal blue accent and three compact semantic state hues.

### Primary
- **Signal Blue** (#0969da): Primary action buttons, focused input borders, splitter hover/drag state, and keyboard focus rings.
- **Deep Signal Blue** (#0550ae): Pressed toggle text, hovered primary buttons, and active find-flag labels.
- **Soft Sky** (#ddf4ff) with **Sky Edge** (#80c2f7): Selected/pressed state background and border for toggle buttons (Output pane, Find regex/case/whole-word flags).

### Neutral
- **Chrome Surface** (#f3f4f6): Default background for the toolbar, inactive tab strip, inline Find/Replace strip, status bar, and child dialog footer.
- **Elevated White** (#ffffff): Active tab face, text inputs, selects, combo entries, and child dialog body panels.
- **Hover Wash** (#e5e7eb) / **Active Press** (#d8dce2): Tactile pointer feedback on toolbar buttons, tab close buttons, and secondary dialog buttons.
- **Hairline Border** (#cfd4dc) / **Strong Border** (#b4bbc5): 1px structural dividers between chrome bands, input resting outlines, and input hover outlines.
- **Workspace Well** (#eef0f3): Backdrop visible only before native `ScintillaView` attaches or during transient resize frames.
- **Splitter Top** (#c2c8d1) / **Splitter Bottom** (#e1e4e8): Subtle beveled edges on the 5px native pane splitter.
- **Primary Ink** (#1f2328): Control labels, active tab title, typed input values, and dialog headings.
- **Secondary Ink** (#4b5563): Inactive tab titles, status bar readouts, and secondary dialog labels.
- **Muted Ink** (#59636e): Input placeholders, helper hints, and keyboard shortcut captions.
- **Disabled Ink** (#8c959f): Unavailable toolbar actions, disabled buttons, and inactive menu items.

### Semantic State
- **Dirty Amber** (#9a6700): Unsaved buffer dot on tabs and buffer summary.
- **Error Crimson** (#b42318) on **Crimson Mist** (#fef3f2): Error status text, invalid dialog input outline, and Find/Replace no-match field wash.
- **Ready Green** (#116329): Successful attach/ready status indicator and completed job message tone.

### Named Rules
**The Airspace Boundary Rule.** React chrome never overlays transparent, absolute, or floating HTML elements on top of `wEditor` or `wOutput`. Every expandable bar (tab strip, inline Find/Replace strip) adds its exact pixel height to the docked vertical chrome budget so native Scintilla panes resize cleanly around it.

**The Quiet Frame Rule.** Inactive chrome stays strictly neutral (#f3f4f6 / #4b5563 / #cfd4dc). Signal Blue (#0969da) appears only for focus, active toggle state, active tab indicator, splitter drag, or a dialog's single default button.

## Typography

**UI & System Font:** `-apple-system, BlinkMacSystemFont, "SF Pro Text", "Helvetica Neue", system-ui, sans-serif`. One native workhorse sans handles every chrome element, matching macOS menus and native sheets. Code buffers inside `wEditor` and `wOutput` remain controlled solely by Scintilla and SciTE `.properties` font settings.

### Hierarchy
- **Dialog Title** (600, 13px, line-height 1.25): Window-level title or section header inside dedicated child dialogs (`Go to Line`, `Tab Size`, `Parameters`, `Abbreviations`, `Find in Files`).
- **Active Tab** (600, 12px, line-height 1.3): Currently selected document tab title and buffer summary filename.
- **UI Label** (500, 12px, line-height 1.3): Toolbar buttons, selects, inactive tabs, inline Find/Replace action buttons, and dialog field labels.
- **UI Body** (400, 12px, line-height 1.3): Text inputs, combo fields, dialog helper notes, and inline feedback.
- **Status & Metadata** (400, 11px, line-height 1.3, `font-variant-numeric: tabular-nums`): Status bar segments (`Ln`, `Col`, selection counts, line/byte counts, encoding, EOL, language, active pane, running-job elapsed/status text) and compact shortcut hints.

## Layout

Exact integer-pixel vertical stacking inside a `100vw × 100vh` locked shell (`overflow: hidden`; main window minimum `520 × 360`).

### Vertical Chrome Budget (Main Window)
1. **Toolbar** (`38px`, optional via `toolbar.visible`): Single horizontal row, `padding: 0 10px`, `gap: 6px`, grouped controls separated by `1px × 18px` vertical dividers.
2. **Tab Strip** (`26px`, optional via `tabbar.visible` / `tabbar.hide.one`): Single non-wrapping horizontal strip directly below the toolbar (or at `y = 0` when toolbar is hidden). Horizontal scroll or compact overflow menu when tabs exceed window width; never wraps to a second row by default (honoring classic SciTE single-row behavior).
3. **Workspace** (flexible `1fr`, `min-height: 0`): Native `wEditor` pane above optional `5px` horizontal splitter (`ns-resize`) and native `wOutput` pane (`min editor height: 120px`, `min output height: 80px`, `default output height: 180px`). Note: vertical output split (`outputSplitVertical`) switches the splitter to `5px` wide (`ew-resize`) when enabled by `split.vertical=1`.
4. **Inline Find/Replace Strip** (`32px` Find mode / `62px` Replace mode, docked directly above the status bar when open): Deducts its exact height from `usable` workspace height and recomputes `SciteRect` for `wEditor` and `wOutput`. Dismissing restores the exact height immediately.
5. **Status Bar** (`24px`, optional via `statusbar.visible`): Single row, `padding: 0 10px`, left-aligned metadata segments separated by `1px × 11px` dividers, right-aligned truncated status/error message.

### Child Dialog Windows (Dedicated Tauri Windows)
Secondary dialogs open as compact, centered, non-overlapping native OS windows managed by Tauri (minimum chrome, Escape to cancel, Enter to submit default button):
- **Go to Line (`SCITE_DIALOG_GO_LINE`):** ~280 × 120 px, single numeric line input (1-based) + current line/total hint.
- **Tab Size (`SCITE_DIALOG_TAB_SIZE`):** ~300 × 170 px, `Tab size` numeric input, `Indent size` numeric input, `Use tabs` checkbox, and `Convert` action if requested.
- **Parameters (`SCITE_DIALOG_PARAMETERS`):** ~360 × 240 px, four indexed parameter rows (`$(1)`–`$(4)`) with labels matching SciTE's `$(1)`–`$(4)` expansion model and `Set` / `Cancel` buttons.
- **Insert Abbreviation (`SCITE_DIALOG_ABBREV`):** ~320 × 130 px, single text/combo input with autocomplete hint from loaded `abbrev.properties`.
- **Find in Files (`SCITE_DIALOG_FIND_IN_FILES`):** ~460 × 250 px, aligned two-column label/field grid for `Find what`, `Files` filter (e.g. `*.cpp;*.h`), `Directory` (with native `Browse…` button), plus flag checkboxes (`Match case`, `Whole word`, `Subdirectories`) and `Find` / `Cancel` footer.
- **Find & Replace Fallback (`SCITE_DIALOG_FIND_REPLACE`):** ~420 × 210 px only when invoked explicitly as a standalone window rather than the docked inline strip.

## Elevation & Depth

Flat tonal architecture—zero `box-shadow` elevation on docked chrome bands. Depth is communicated purely through `1px` borders (`#cfd4dc`), surface shifts (`#f3f4f6` chrome vs `#ffffff` active tab/inputs), and a `2px` blue focus ring on active interactive controls (`0 0 0 2px rgba(9, 105, 218, 0.35)`).

### Shadow Vocabulary
- **None (flat chrome):** Toolbar, tab strip, inline Find/Replace strip, status bar, splitter, and dialog cards use `box-shadow: none` and `1px` hairline borders.
- **Focus Ring:** `0 0 0 2px rgba(9, 105, 218, 0.35)` applied only on `:focus-visible` (buttons/tabs/selects) or `:focus` (text inputs).

## Shapes

- **Compact Controls (4px radius):** Toolbar buttons, inline Find/Replace buttons, flag toggles, text inputs, selects, and dialog primary/secondary buttons.
- **Docked Bands & Tabs (0px radius):** Toolbar, tab strip, individual tabs, inline Find/Replace strip, splitter, and status bar sit flush edge-to-edge.
- **Status Indicator Dots (999px pill):** 7px dirty indicator dot on tabs and buffer summary.

## Components

### Toolbar (`38px`)
Compact single-row action strip mirroring core Classic SciTE commands without duplicating the full menu bar.
- **Default actions (left to right):** New, Open…, Save, Save As… | Undo, Redo | Cut, Copy, Paste | Find, Replace, Find in Files | Language selector, Compile/Build/Go indicator (Stop button visible when `jobState.running` is true), Output pane toggle | Optional quick-open path input (compact or collapsible when narrow).
- **Anatomy:** `24px` tall ghost buttons (`padding: 0 8px`, `4px` radius, `14px` stroke-1.4 monoline SVG icons, optional short label at wider widths ≥ 820px; icon-only with `title`/`aria-label` below 820px so controls never clip).
- **States:** Default transparent; Hover `#e5e7eb` fill + `#cfd4dc` border; Active `#d8dce2`; Toggled (`aria-pressed="true"`) `#ddf4ff` fill + `#80c2f7` border + `#0550ae` text; Disabled `#8c959f` text; Focus-visible blue ring.

### Tab Strip (`26px`)
Single-row document switcher bound to `SciteTabListPayload` (`scite-tab-list`).
- **Visibility:** Controlled by `chrome.showTabbar` (honoring `tabbar.visible` and `tabbar.hide.one`).
- **Tab anatomy:** `min-width: 88px`, `max-width: 200px`, `height: 26px`, `padding: 0 10px`, `1px solid #cfd4dc` right border. Contains optional `7px` `#9a6700` dirty dot (left), ellipsized filename, optional subtle `RO` tag for read-only buffers, and a `16×16px` close (`×`) button revealed on hover/active/focus-within.
- **States:** Inactive `#f3f4f6` bg / `#4b5563` text; Hover `#e5e7eb` bg / `#1f2328` text; Active `#ffffff` bg / `#1f2328` 600 text / `2px solid #0969da` top accent bar (or flush bottom seam into editor); Focus-visible inner blue ring.
- **Behavior:** Middle-click closes tab; Arrow Left/Right moves focus across tabs; full path shown in `title` tooltip.

### Inline Find/Replace Strip (`32px` Find / `62px` Replace)
Docked strip sitting flush above the status bar—never floating over `wEditor`—eliminating `WKWebView`/AppKit airspace conflicts.
- **Row 1 (Find, `32px`):** Text input (`flex: 1`, `max-width: 320px`, `height: 24px`, placeholder `Find…`), compact flag toggle chips (`Aa` Match case, `ab` Whole word, `a_` Word start, `.*` RegExp, `\\` Backslash, `↻` Wrap around — each `22px` tall, `aria-pressed`), Previous (`↑`), Next (`↓`), mode toggle chevron (`▸`/`▾` to expand Replace row), optional match status hint (`Not found` in `#b42318` / `Wrapped`), and Close (`×`, `Esc`).
- **Row 2 (Replace, `30px`, shown when Replace mode active):** Text input (`Replace with…`), `Replace` button, `Replace All` button, `In Selection` toggle chip (enabled only when a selection exists or `replace_all` context applies).
- **States:** No-match input receives `#b42318` border + `#fef3f2` background wash; toggled flag chips use `#ddf4ff` fill + `#80c2f7` border + `#0550ae` text; submitting `Enter` executes Find Next (`Shift+Enter` finds previous).

### Status Bar (`24px`)
Single compact readout strip matching classic SciTE's diagnostic density.
- **Left metadata segments:** `Ln <line>, Col <col>` (1-based) | Selection (`<n> ch` / `<n> ln`, shown when `selChars > 0`) | `INS`/`OVR` (`overwriteMode`) | Language | EOL (`LF`/`CRLF`/`CR`) | Encoding (`UTF-8`/`UTF-16LE`/`UTF-16BE`) | `RO` (when read-only) | `<lines>L · <bytes>B` | Active pane (`Editor`/`Output`).
- **Right status slot:** When a background job is running, shows a compact running badge (`Running: <commandLabel>`) with a clickable `Stop` action (`stop_execute`). Otherwise shows `lastError` (`#b42318`, 500), `statusText` (`#4b5563`), or `Ready · <ms> ms` (`#116329`).

### Child Dialog Windows
Consistent macOS utility-window anatomy across `GoLine`, `TabSize`, `Parameters`, `Abbrev`, and `FindInFiles`.
- **Structure:** `#ffffff` form body (`padding: 16px`, `gap: 10px`) paired with a `#f3f4f6` hairline-separated footer (`padding: 10px 16px`, right-aligned `Cancel` secondary button + single `#0969da` default confirm button).
- **Controls:** Labels right-aligned in fixed grid column (`font-weight: 500`, `12px`, `#4b5563`); `24px` tall `#ffffff` inputs with `1px solid #cfd4dc` border; standard native checkboxes; `12px` inline validation message in `#b42318` below invalid field (never modal alert boxes for simple range errors).
- **Keyboard:** First input autofocused on open; `Enter` submits default button; `Escape` cancels and returns native focus to the originating Scintilla pane (`wEditor` or `wOutput`).

### Pane Splitter (`5px`)
- Horizontal (`ns-resize`) by default; vertical (`ew-resize`) when `outputSplitVertical` is enabled.
- Resting `#cfd4dc` with beveled `#c2c8d1` / `#e1e4e8` edges; hover, drag, and focus-visible fill solid `#0969da`. Supports keyboard resizing via Arrow keys (`24px` step).

## Do's and Don'ts

### Do:
- **Do** dock every chrome band (toolbar, tab strip, inline Find/Replace strip, status bar) into the exact vertical/horizontal pixel budget and push updated `SciteRect` bounds to the **Native Editor Host** on every visibility change.
- **Do** keep `font-variant-numeric: tabular-nums` on the status bar (`11px`) so live cursor updates never cause horizontal shift.
- **Do** use native OS menus, `NSOpenPanel`/`NSSavePanel`, `NSAlert`, and `About`—and dedicated lightweight Tauri child windows for `GoLine`, `TabSize`, `Parameters`, `Abbrev`, and `FindInFiles`.
- **Do** provide complete hover, focus-visible, active, toggled, disabled, and error states on every control, using `#0969da` focus rings and `#b42318` error feedback.
- **Do** keep motion utilitarian and fast (`100–150ms` ease on hover/color changes only; zero layout animation when resizing native panes).

### Don't:
- **Don't** render HTML modal dialogs, popovers, or floating search bars over native `ScintillaView` panes (`WKWebView`/AppKit airspace conflict).
- **Don't** introduce drop shadows, frosted glass/blur, gradients, display fonts, or decorative marketing chrome inside Classic SciTE Mode.
- **Don't** route keystrokes, `SCN_CHARADDED`, or full document contents through React/Rust IPC to populate chrome controls or status readouts.
- **Don't** invent custom SciTE theme colors inside Classic SciTE Mode chrome—editor syntax and background themes come from Scintilla/Lexilla `.properties` files.
