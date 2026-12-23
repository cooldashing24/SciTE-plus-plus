//! Classic SciTE menu bar construction, dynamic Language/Buffers submenus,
//! and live `SCITE_EV_MENU_STATE_CHANGED` / `SCITE_EV_JOB_STATE_CHANGED` sync.

use crate::events::{HostError, MenuState, TabListState};
use crate::ffi;
use crate::host::{call_checked, HostManager};
use serde::Serialize;
use std::collections::HashMap;
use std::sync::{Arc, Mutex};
use tauri::menu::{CheckMenuItem, Menu, MenuItem, PredefinedMenuItem, Submenu};
use tauri::{AppHandle, Emitter, Manager};

pub const IDM_NEW: i32 = 101;
pub const IDM_OPEN: i32 = 102;
pub const IDM_OPENSELECTED: i32 = 103;
pub const IDM_REVERT: i32 = 104;
pub const IDM_CLOSE: i32 = 105;
pub const IDM_SAVE: i32 = 106;
pub const IDM_SAVEAS: i32 = 110;
pub const IDM_SAVEASHTML: i32 = 111;
pub const IDM_SAVEASRTF: i32 = 112;
pub const IDM_SAVEASPDF: i32 = 113;
pub const IDM_SAVEASTEX: i32 = 115;
pub const IDM_SAVEACOPY: i32 = 116;
pub const IDM_SAVEASXML: i32 = 117;
pub const IDM_COPYPATH: i32 = 118;
pub const IDM_QUIT: i32 = 140;
pub const IDM_ENCODING_DEFAULT: i32 = 150;
pub const IDM_ENCODING_UCS2BE: i32 = 151;
pub const IDM_ENCODING_UCS2LE: i32 = 152;
pub const IDM_ENCODING_UTF8: i32 = 153;
pub const IDM_ENCODING_UCOOKIE: i32 = 154;

pub const IDM_FINDNEXT: i32 = 211;
pub const IDM_FINDNEXTBACK: i32 = 212;
pub const IDM_LINEREVERSE: i32 = 218;
pub const IDM_BOOKMARK_NEXT: i32 = 221;
pub const IDM_BOOKMARK_TOGGLE: i32 = 222;
pub const IDM_BOOKMARK_PREV: i32 = 223;
pub const IDM_BOOKMARK_CLEARALL: i32 = 224;
pub const IDM_MATCHBRACE: i32 = 230;
pub const IDM_SELECTTOBRACE: i32 = 231;
pub const IDM_EXPAND: i32 = 235;
pub const IDM_TOGGLE_FOLDALL: i32 = 236;
pub const IDM_UPRCASE: i32 = 240;
pub const IDM_LWRCASE: i32 = 241;
pub const IDM_BLOCK_COMMENT: i32 = 243;
pub const IDM_STREAM_COMMENT: i32 = 244;
pub const IDM_BOX_COMMENT: i32 = 246;
pub const IDM_JOIN: i32 = 248;
pub const IDM_SPLIT: i32 = 249;
pub const IDM_DUPLICATE: i32 = 250;

pub const IDM_COMPILE: i32 = 301;
pub const IDM_BUILD: i32 = 302;
pub const IDM_GO: i32 = 303;
pub const IDM_STOPEXECUTE: i32 = 304;
pub const IDM_NEXTMSG: i32 = 306;
pub const IDM_PREVMSG: i32 = 307;
pub const IDM_CLEAN: i32 = 308;

pub const IDM_SPLITVERTICAL: i32 = 401;
pub const IDM_VIEWSPACE: i32 = 402;
pub const IDM_VIEWEOL: i32 = 403;
pub const IDM_VIEWGUIDES: i32 = 404;
pub const IDM_SELMARGIN: i32 = 405;
pub const IDM_FOLDMARGIN: i32 = 406;
pub const IDM_LINENUMBERMARGIN: i32 = 407;
pub const IDM_VIEWTOOLBAR: i32 = 408;
pub const IDM_TOGGLEOUTPUT: i32 = 409;
pub const IDM_VIEWTABBAR: i32 = 410;
pub const IDM_VIEWSTATUSBAR: i32 = 411;
pub const IDM_WRAP: i32 = 414;
pub const IDM_WRAPOUTPUT: i32 = 415;
pub const IDM_READONLY: i32 = 416;
pub const IDM_CLEAROUTPUT: i32 = 420;
pub const IDM_SWITCHPANE: i32 = 421;
pub const IDM_EOL_CRLF: i32 = 430;
pub const IDM_EOL_CR: i32 = 431;
pub const IDM_EOL_LF: i32 = 432;
pub const IDM_EOL_CONVERT: i32 = 433;
pub const IDM_TABSIZE: i32 = 440;
pub const IDM_MONOFONT: i32 = 450;
pub const IDM_OPENLOCALPROPERTIES: i32 = 460;
pub const IDM_OPENUSERPROPERTIES: i32 = 461;
pub const IDM_OPENGLOBALPROPERTIES: i32 = 462;
pub const IDM_OPENABBREVPROPERTIES: i32 = 463;
pub const IDM_OPENDIRECTORYPROPERTIES: i32 = 465;

pub const IDM_PREVFILE: i32 = 501;
pub const IDM_NEXTFILE: i32 = 502;
pub const IDM_CLOSEALL: i32 = 503;
pub const IDM_SAVEALL: i32 = 504;

pub const IDM_ABOUT: i32 = 902;
pub const IDM_FULLSCREEN: i32 = 961;

pub const IDM_BUFFER: i32 = 1200;
pub const IDM_LANGUAGE: i32 = 1400;

const BUFFERS_STATIC_COUNT: usize = 5; // Prev, Next, Close All, Save All, Separator
const MAX_LANGUAGE_MENU_ITEMS: usize = 100;

#[derive(Debug, Clone, PartialEq, Eq, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct LanguageEntry {
    pub menu_index: i32,
    pub idm_id: i32,
    pub label: String,
    pub extension: String,
}

fn strip_mnemonic(raw: &str) -> String {
    raw.chars().filter(|&ch| ch != '&').collect()
}

/// Parse upstream SciTE `menu.language` (`label|ext|key|` triplets).
///
/// Mirrors `SciTEBase::ReadPropertiesInitial()` + `SetLanguageMenu()` in
/// `third_party/scite/src/SciTEProps.cxx`: `menu_index` preserves the exact
/// 0-based `languageMenu` index (including skipped `#`-commented entries) so
/// `IDM_LANGUAGE + menu_index` matches C++ `SetOverrideLanguage`.
pub fn parse_menu_language(raw: &str) -> Vec<LanguageEntry> {
    let parts: Vec<&str> = raw.split('|').collect();
    let mut out = Vec::new();
    let mut i = 0;
    let mut menu_index: usize = 0;

    while i < parts.len() && menu_index < MAX_LANGUAGE_MENU_ITEMS {
        let raw_label = parts[i];
        if raw_label.is_empty() {
            break;
        }
        let ext = parts.get(i + 1).copied().unwrap_or("");
        i += 3;

        if !raw_label.starts_with('#') {
            let label = strip_mnemonic(raw_label);
            if !label.is_empty() {
                out.push(LanguageEntry {
                    menu_index: menu_index as i32,
                    idm_id: IDM_LANGUAGE + menu_index as i32,
                    label,
                    extension: ext.to_string(),
                });
            }
        }
        menu_index += 1;
    }

    out
}

#[derive(Clone)]
enum TrackedItem {
    Plain(MenuItem<tauri::Wry>),
    Check(CheckMenuItem<tauri::Wry>),
}

impl TrackedItem {
    fn set_enabled(&self, enabled: bool) {
        match self {
            Self::Plain(item) => {
                let _ = item.set_enabled(enabled);
            }
            Self::Check(item) => {
                let _ = item.set_enabled(enabled);
            }
        }
    }

    fn set_checked(&self, checked: bool) {
        if let Self::Check(item) = self {
            let _ = item.set_checked(checked);
        }
    }
}

#[derive(Default)]
struct MenuRegistryInner {
    items: HashMap<i32, TrackedItem>,
    compile_and_run_item: Option<MenuItem<tauri::Wry>>,
    job_running: bool,
    last_states: HashMap<i32, MenuState>,
    language_submenu: Option<Submenu<tauri::Wry>>,
    buffers_submenu: Option<Submenu<tauri::Wry>>,
    dynamic_lang_ids: Vec<i32>,
    dynamic_buffer_ids: Vec<i32>,
}

#[derive(Clone, Default)]
pub struct MenuRegistry {
    inner: Arc<Mutex<MenuRegistryInner>>,
}

impl MenuRegistry {
    pub fn new() -> Self {
        Self::default()
    }

    fn register_plain(&self, id: i32, item: &MenuItem<tauri::Wry>) {
        if let Ok(mut g) = self.inner.lock() {
            g.items.insert(id, TrackedItem::Plain(item.clone()));
            if let Some(state) = g.last_states.get(&id).cloned() {
                let _ = item.set_enabled(state.enabled);
            }
        }
    }

    fn register_check(&self, id: i32, item: &CheckMenuItem<tauri::Wry>) {
        if let Ok(mut g) = self.inner.lock() {
            g.items.insert(id, TrackedItem::Check(item.clone()));
            if let Some(state) = g.last_states.get(&id).cloned() {
                let _ = item.set_checked(state.checked);
                let _ = item.set_enabled(state.enabled);
            }
        }
    }

    fn register_compile_and_run(&self, item: &MenuItem<tauri::Wry>) {
        if let Ok(mut g) = self.inner.lock() {
            let _ = item.set_enabled(!g.job_running);
            g.compile_and_run_item = Some(item.clone());
        }
    }

    fn set_dynamic_submenus(
        &self,
        language_submenu: Submenu<tauri::Wry>,
        buffers_submenu: Submenu<tauri::Wry>,
    ) {
        if let Ok(mut g) = self.inner.lock() {
            g.language_submenu = Some(language_submenu);
            g.buffers_submenu = Some(buffers_submenu);
        }
    }

    pub fn apply_menu_state(&self, state: &MenuState) {
        let item = if let Ok(mut g) = self.inner.lock() {
            g.last_states.insert(state.menu_id, state.clone());
            g.items.get(&state.menu_id).cloned()
        } else {
            return;
        };
        if let Some(tracked) = item {
            if state.removed {
                tracked.set_enabled(false);
                tracked.set_checked(false);
            } else {
                tracked.set_checked(state.checked);
                tracked.set_enabled(state.enabled);
            }
        }
    }

    pub fn apply_checked(&self, menu_id: i32, checked: bool) {
        let item = if let Ok(mut g) = self.inner.lock() {
            let entry = g.last_states.entry(menu_id).or_insert(MenuState {
                menu_id,
                checked,
                enabled: true,
                removed: false,
            });
            entry.checked = checked;
            g.items.get(&menu_id).cloned()
        } else {
            return;
        };
        if let Some(tracked) = item {
            tracked.set_checked(checked);
        }
    }

    pub fn set_stop_enabled(&self, running: bool) {
        let (stop_item, compile_and_run_item) = if let Ok(mut g) = self.inner.lock() {
            g.job_running = running;
            let entry = g
                .last_states
                .entry(IDM_STOPEXECUTE)
                .or_insert(MenuState {
                    menu_id: IDM_STOPEXECUTE,
                    checked: false,
                    enabled: running,
                    removed: false,
                });
            entry.enabled = running;
            (
                g.items.get(&IDM_STOPEXECUTE).cloned(),
                g.compile_and_run_item.clone(),
            )
        } else {
            return;
        };
        if let Some(tracked) = stop_item {
            tracked.set_enabled(running);
        }
        if let Some(item) = compile_and_run_item {
            let _ = item.set_enabled(!running);
        }
    }

    pub fn rebuild_languages(&self, app: &AppHandle, entries: &[LanguageEntry]) {
        let submenu = if let Ok(mut g) = self.inner.lock() {
            let old_ids = std::mem::take(&mut g.dynamic_lang_ids);
            for old_id in old_ids {
                g.items.remove(&old_id);
            }
            g.language_submenu.clone()
        } else {
            return;
        };
        let Some(submenu) = submenu else {
            return;
        };

        while let Ok(items) = submenu.items() {
            if items.is_empty() {
                break;
            }
            if submenu.remove_at(items.len() - 1).is_err() {
                break;
            }
        }

        let mut added = Vec::with_capacity(entries.len());
        for entry in entries {
            let id_str = entry.idm_id.to_string();
            if let Ok(item) = CheckMenuItem::with_id(app, id_str, &entry.label, true, false, None::<&str>) {
                if submenu.append(&item).is_ok() {
                    added.push((entry.idm_id, item));
                }
            }
        }

        if let Ok(mut g) = self.inner.lock() {
            for (idm_id, item) in added {
                if let Some(state) = g.last_states.get(&idm_id).cloned() {
                    let _ = item.set_checked(state.checked);
                    let _ = item.set_enabled(state.enabled);
                }
                g.items.insert(idm_id, TrackedItem::Check(item));
                g.dynamic_lang_ids.push(idm_id);
            }
        }
    }

    pub fn rebuild_buffers(&self, app: &AppHandle, tabs: &TabListState) {
        let submenu = if let Ok(mut g) = self.inner.lock() {
            let old_ids = std::mem::take(&mut g.dynamic_buffer_ids);
            for old_id in old_ids {
                g.items.remove(&old_id);
            }
            g.buffers_submenu.clone()
        } else {
            return;
        };
        let Some(submenu) = submenu else {
            return;
        };

        while let Ok(items) = submenu.items() {
            if items.len() <= BUFFERS_STATIC_COUNT {
                break;
            }
            if submenu.remove_at(items.len() - 1).is_err() {
                break;
            }
        }

        let mut added = Vec::with_capacity(tabs.items.len());
        for tab in &tabs.items {
            if tab.index < 0 || tab.index >= 100 {
                continue;
            }
            let idm_id = IDM_BUFFER + tab.index;
            let title = if tab.dirty {
                format!("• {}", tab.title)
            } else {
                tab.title.clone()
            };
            let checked = tab.index == tabs.active_index;
            if let Ok(item) =
                CheckMenuItem::with_id(app, idm_id.to_string(), title, true, checked, None::<&str>)
            {
                if submenu.append(&item).is_ok() {
                    added.push((idm_id, item));
                }
            }
        }

        if let Ok(mut g) = self.inner.lock() {
            for (idm_id, item) in added {
                g.items.insert(idm_id, TrackedItem::Check(item));
                g.dynamic_buffer_ids.push(idm_id);
            }
        }
    }
}

fn plain_item(
    app: &AppHandle,
    reg: &MenuRegistry,
    id: i32,
    label: &str,
    enabled: bool,
    accel: Option<&str>,
) -> tauri::Result<MenuItem<tauri::Wry>> {
    let item = MenuItem::with_id(app, id.to_string(), label, enabled, accel)?;
    reg.register_plain(id, &item);
    Ok(item)
}

fn check_item(
    app: &AppHandle,
    reg: &MenuRegistry,
    id: i32,
    label: &str,
    checked: bool,
    accel: Option<&str>,
) -> tauri::Result<CheckMenuItem<tauri::Wry>> {
    let item = CheckMenuItem::with_id(app, id.to_string(), label, true, checked, accel)?;
    reg.register_check(id, &item);
    Ok(item)
}

pub fn build_app_menu(app: &AppHandle, reg: &MenuRegistry) -> tauri::Result<Menu<tauri::Wry>> {
    let app_quit = MenuItem::with_id(app, "quit", "Quit SciTE++", true, Some("CmdOrCtrl+Q"))?;
    let app_menu = Submenu::with_items(
        app,
        "SciTE++",
        true,
        &[
            &PredefinedMenuItem::about(app, None, None)?,
            &PredefinedMenuItem::separator(app)?,
            &PredefinedMenuItem::hide(app, None)?,
            &PredefinedMenuItem::hide_others(app, None)?,
            &PredefinedMenuItem::show_all(app, None)?,
            &PredefinedMenuItem::separator(app)?,
            &app_quit,
        ],
    )?;

    // File
    let encoding_menu = Submenu::with_items(
        app,
        "Encoding",
        true,
        &[
            &check_item(app, reg, IDM_ENCODING_DEFAULT, "Code Page Property", false, None)?,
            &check_item(app, reg, IDM_ENCODING_UCS2BE, "UTF-16 Big Endian", false, None)?,
            &check_item(app, reg, IDM_ENCODING_UCS2LE, "UTF-16 Little Endian", false, None)?,
            &check_item(app, reg, IDM_ENCODING_UTF8, "UTF-8 with BOM", false, None)?,
            &check_item(app, reg, IDM_ENCODING_UCOOKIE, "UTF-8", true, None)?,
        ],
    )?;
    let export_menu = Submenu::with_items(
        app,
        "Export",
        true,
        &[
            &plain_item(app, reg, IDM_SAVEASHTML, "As HTML…", true, None)?,
            &plain_item(app, reg, IDM_SAVEASRTF, "As RTF…", true, None)?,
            &plain_item(app, reg, IDM_SAVEASPDF, "As PDF…", true, None)?,
            &plain_item(app, reg, IDM_SAVEASTEX, "As LaTeX…", true, None)?,
            &plain_item(app, reg, IDM_SAVEASXML, "As XML…", true, None)?,
        ],
    )?;
    let file_menu = Submenu::with_items(
        app,
        "File",
        true,
        &[
            &plain_item(app, reg, IDM_NEW, "New", true, Some("CmdOrCtrl+N"))?,
            &plain_item(app, reg, IDM_OPEN, "Open…", true, Some("CmdOrCtrl+O"))?,
            &plain_item(app, reg, IDM_OPENSELECTED, "Open Selected Filename", true, None)?,
            &plain_item(app, reg, IDM_REVERT, "Revert", true, None)?,
            &plain_item(app, reg, IDM_CLOSE, "Close", true, Some("CmdOrCtrl+W"))?,
            &PredefinedMenuItem::separator(app)?,
            &plain_item(app, reg, IDM_SAVE, "Save", true, Some("CmdOrCtrl+S"))?,
            &plain_item(app, reg, IDM_SAVEAS, "Save As…", true, Some("CmdOrCtrl+Shift+S"))?,
            &plain_item(app, reg, IDM_SAVEACOPY, "Save a Copy…", true, None)?,
            &plain_item(app, reg, IDM_COPYPATH, "Copy Path", true, None)?,
            &PredefinedMenuItem::separator(app)?,
            &encoding_menu,
            &export_menu,
            &PredefinedMenuItem::separator(app)?,
            &plain_item(app, reg, IDM_QUIT, "Quit", true, None)?,
        ],
    )?;

    // Edit: keep PredefinedMenuItem so Cmd+C/V/X/A/Z route through the
    // nil-targeted responder chain in both ScintillaView and React inputs.
    let edit_menu = Submenu::with_items(
        app,
        "Edit",
        true,
        &[
            &PredefinedMenuItem::undo(app, None)?,
            &PredefinedMenuItem::redo(app, None)?,
            &PredefinedMenuItem::separator(app)?,
            &PredefinedMenuItem::cut(app, None)?,
            &PredefinedMenuItem::copy(app, None)?,
            &PredefinedMenuItem::paste(app, None)?,
            &PredefinedMenuItem::select_all(app, None)?,
            &PredefinedMenuItem::separator(app)?,
            &plain_item(app, reg, IDM_DUPLICATE, "Duplicate", true, None)?,
            &plain_item(app, reg, IDM_JOIN, "Join", true, None)?,
            &plain_item(app, reg, IDM_SPLIT, "Split", true, None)?,
            &plain_item(app, reg, IDM_UPRCASE, "Make Uppercase", true, None)?,
            &plain_item(app, reg, IDM_LWRCASE, "Make Lowercase", true, None)?,
            &plain_item(app, reg, IDM_LINEREVERSE, "Reverse Selected Lines", true, None)?,
            &PredefinedMenuItem::separator(app)?,
            &plain_item(app, reg, IDM_BLOCK_COMMENT, "Block Comment", true, None)?,
            &plain_item(app, reg, IDM_STREAM_COMMENT, "Stream Comment", true, None)?,
            &plain_item(app, reg, IDM_BOX_COMMENT, "Box Comment", true, None)?,
            &PredefinedMenuItem::separator(app)?,
            &plain_item(app, reg, IDM_MATCHBRACE, "Match Brace", true, None)?,
            &plain_item(app, reg, IDM_SELECTTOBRACE, "Select to Brace", true, None)?,
            &plain_item(app, reg, IDM_EXPAND, "Toggle Current Fold", true, None)?,
            &plain_item(app, reg, IDM_TOGGLE_FOLDALL, "Toggle All Folds", true, None)?,
        ],
    )?;

    // Search
    let bookmarks_menu = Submenu::with_items(
        app,
        "Bookmarks",
        true,
        &[
            &plain_item(app, reg, IDM_BOOKMARK_TOGGLE, "Toggle Bookmark", true, None)?,
            &plain_item(app, reg, IDM_BOOKMARK_NEXT, "Next Bookmark", true, None)?,
            &plain_item(app, reg, IDM_BOOKMARK_PREV, "Previous Bookmark", true, None)?,
            &plain_item(app, reg, IDM_BOOKMARK_CLEARALL, "Clear All Bookmarks", true, None)?,
        ],
    )?;
    let search_menu = Submenu::with_items(
        app,
        "Search",
        true,
        &[
            &plain_item(app, reg, IDM_FINDNEXT, "Find Next", true, Some("F3"))?,
            &plain_item(app, reg, IDM_FINDNEXTBACK, "Find Previous", true, Some("Shift+F3"))?,
            &PredefinedMenuItem::separator(app)?,
            &bookmarks_menu,
        ],
    )?;

    // View
    let view_menu = Submenu::with_items(
        app,
        "View",
        true,
        &[
            &check_item(app, reg, IDM_LINENUMBERMARGIN, "Line Numbers", false, None)?,
            &check_item(app, reg, IDM_VIEWSPACE, "Whitespace", false, None)?,
            &check_item(app, reg, IDM_VIEWEOL, "End of Line", false, None)?,
            &check_item(app, reg, IDM_VIEWGUIDES, "Indentation Guides", false, None)?,
            &check_item(app, reg, IDM_SELMARGIN, "Selection Margin", false, None)?,
            &check_item(app, reg, IDM_FOLDMARGIN, "Fold Margin", false, None)?,
            &PredefinedMenuItem::separator(app)?,
            &check_item(app, reg, IDM_VIEWTOOLBAR, "Tool Bar", true, None)?,
            &check_item(app, reg, IDM_VIEWTABBAR, "Tab Bar", false, None)?,
            &check_item(app, reg, IDM_VIEWSTATUSBAR, "Status Bar", true, None)?,
            &check_item(app, reg, IDM_TOGGLEOUTPUT, "Output", false, Some("F8"))?,
            &check_item(app, reg, IDM_SPLITVERTICAL, "Vertical Split", false, None)?,
            &PredefinedMenuItem::separator(app)?,
            &MenuItem::with_id(app, "zoom_in", "Zoom In", true, Some("CmdOrCtrl+="))?,
            &MenuItem::with_id(app, "zoom_out", "Zoom Out", true, Some("CmdOrCtrl+-"))?,
            &MenuItem::with_id(app, "zoom_reset", "Reset Zoom", true, Some("CmdOrCtrl+0"))?,
            &PredefinedMenuItem::separator(app)?,
            &plain_item(app, reg, IDM_FULLSCREEN, "Full Screen", true, None)?,
        ],
    )?;

    // Tools
    let compile_and_run_item =
        MenuItem::with_id(app, "compile_and_run", "Compile & Run", true, Some("CmdOrCtrl+R"))?;
    reg.register_compile_and_run(&compile_and_run_item);
    let tools_menu = Submenu::with_items(
        app,
        "Tools",
        true,
        &[
            &plain_item(app, reg, IDM_COMPILE, "Compile", true, Some("CmdOrCtrl+F7"))?,
            &plain_item(app, reg, IDM_BUILD, "Build", true, Some("F7"))?,
            &plain_item(app, reg, IDM_CLEAN, "Clean", true, None)?,
            &plain_item(app, reg, IDM_GO, "Run / Go", true, Some("F5"))?,
            &compile_and_run_item,
            &plain_item(app, reg, IDM_STOPEXECUTE, "Stop Executing", false, Some("CmdOrCtrl+."))?,
            &PredefinedMenuItem::separator(app)?,
            &plain_item(app, reg, IDM_NEXTMSG, "Next Message", true, Some("F4"))?,
            &plain_item(app, reg, IDM_PREVMSG, "Previous Message", true, Some("Shift+F4"))?,
            &plain_item(app, reg, IDM_CLEAROUTPUT, "Clear Output", true, Some("Shift+F5"))?,
            &plain_item(app, reg, IDM_SWITCHPANE, "Switch Pane", true, None)?,
        ],
    )?;

    // Options
    let eol_menu = Submenu::with_items(
        app,
        "Line End Characters",
        true,
        &[
            &check_item(app, reg, IDM_EOL_CRLF, "CR + LF", false, None)?,
            &check_item(app, reg, IDM_EOL_CR, "CR", false, None)?,
            &check_item(app, reg, IDM_EOL_LF, "LF", true, None)?,
            &PredefinedMenuItem::separator(app)?,
            &plain_item(app, reg, IDM_EOL_CONVERT, "Convert Line End Characters", true, None)?,
        ],
    )?;
    let options_menu = Submenu::with_items(
        app,
        "Options",
        true,
        &[
            &check_item(app, reg, IDM_WRAP, "Wrap", false, None)?,
            &check_item(app, reg, IDM_WRAPOUTPUT, "Wrap Output", false, None)?,
            &check_item(app, reg, IDM_READONLY, "Read-Only", false, None)?,
            &eol_menu,
            &check_item(app, reg, IDM_MONOFONT, "Use Monospaced Font", false, None)?,
            &plain_item(
                app,
                reg,
                IDM_TABSIZE,
                "Change Indentation Settings…",
                true,
                None,
            )?,
            &PredefinedMenuItem::separator(app)?,
            &plain_item(app, reg, IDM_OPENLOCALPROPERTIES, "Open Local Properties", true, None)?,
            &plain_item(
                app,
                reg,
                IDM_OPENDIRECTORYPROPERTIES,
                "Open Directory Properties",
                true,
                None,
            )?,
            &plain_item(app, reg, IDM_OPENUSERPROPERTIES, "Open User Properties", true, None)?,
            &plain_item(
                app,
                reg,
                IDM_OPENGLOBALPROPERTIES,
                "Open Global Properties",
                true,
                None,
            )?,
            &plain_item(app, reg, IDM_OPENABBREVPROPERTIES, "Open Abbreviations", true, None)?,
        ],
    )?;

    // Language (dynamically populated from `menu.language` after host attach)
    let language_menu = Submenu::with_items(app, "Language", true, &[])?;

    // Buffers (static commands + dynamic open tabs)
    let buffers_menu = Submenu::with_items(
        app,
        "Buffers",
        true,
        &[
            &plain_item(app, reg, IDM_PREVFILE, "Previous", true, None)?,
            &plain_item(app, reg, IDM_NEXTFILE, "Next", true, None)?,
            &plain_item(app, reg, IDM_CLOSEALL, "Close All", true, None)?,
            &plain_item(app, reg, IDM_SAVEALL, "Save All", true, None)?,
            &PredefinedMenuItem::separator(app)?,
        ],
    )?;

    reg.set_dynamic_submenus(language_menu.clone(), buffers_menu.clone());

    // Help
    let help_menu = Submenu::with_items(
        app,
        "Help",
        true,
        &[&PredefinedMenuItem::about(app, Some("About SciTE++"), None)?],
    )?;

    Menu::with_items(
        app,
        &[
            &app_menu,
            &file_menu,
            &edit_menu,
            &search_menu,
            &view_menu,
            &tools_menu,
            &options_menu,
            &language_menu,
            &buffers_menu,
            &help_menu,
        ],
    )
}

pub fn load_languages(app: &AppHandle, host: &HostManager) -> Result<Vec<LanguageEntry>, String> {
    let raw = host.read_property(app, "menu.language")?;
    Ok(parse_menu_language(&raw))
}

pub fn populate_dynamic_menus(app: &AppHandle, host: &HostManager) {
    if let Some(reg) = app.try_state::<MenuRegistry>() {
        match load_languages(app, host) {
            Ok(langs) => reg.rebuild_languages(app, &langs),
            Err(err) => {
                let _ = app.emit(
                    "scite-error",
                    HostError {
                        code: -1,
                        message: err,
                    },
                );
            }
        }
        let snap = host.snapshot();
        reg.rebuild_buffers(app, &snap.tabs);
        reg.set_stop_enabled(snap.job.running);
    }
}

/// Returns `true` if quitting is allowed (no dirty buffers, or user saved/discarded
/// all dirty buffers via native `NSAlert` prompts).
pub fn confirm_can_quit(app: &AppHandle, host: &HostManager) -> Result<bool, String> {
    let allow = host.with_host(app, |raw| unsafe {
        let mut can_quit = false;
        call_checked(raw, ffi::scite_host_request_quit(raw, &mut can_quit))?;
        if can_quit {
            return Ok(true);
        }
        // Prompt per dirty buffer through upstream SaveAllBuffers + native NSAlert.
        call_checked(raw, ffi::scite_host_execute_command_id(raw, IDM_CLOSEALL))?;
        let mut after_close = false;
        call_checked(raw, ffi::scite_host_request_quit(raw, &mut after_close))?;
        Ok(after_close)
    })?;
    Ok(allow)
}

pub fn handle_menu_event(app: &AppHandle, id: &str) {
    let host = app.state::<HostManager>();
    let result = match id {
        "quit" | "140" => match confirm_can_quit(app, &host) {
            Ok(true) => {
                app.exit(0);
                Ok(())
            }
            Ok(false) => Ok(()),
            Err(err) => Err(err),
        },
        "compile_and_run" => host.with_host(app, |raw| unsafe {
            call_checked(raw, ffi::scite_host_compile_and_run(raw))
        }),
        "zoom_in" => host.with_host(app, |raw| unsafe {
            call_checked(raw, ffi::scite_host_adjust_zoom(raw, 1))
        }),
        "zoom_out" => host.with_host(app, |raw| unsafe {
            call_checked(raw, ffi::scite_host_adjust_zoom(raw, -1))
        }),
        "zoom_reset" => host.with_host(app, |raw| unsafe {
            call_checked(raw, ffi::scite_host_adjust_zoom(raw, 0))
        }),
        "409" => host.toggle_output(app).map(|_| ()),
        "961" => {
            if let Some(win) = app.get_webview_window("main") {
                win.is_fullscreen()
                    .and_then(|fs| win.set_fullscreen(!fs))
                    .map_err(|e| format!("failed to toggle fullscreen: {e}"))
            } else {
                Ok(())
            }
        }
        other => match other.parse::<i32>() {
            Ok(IDM_ABOUT) => Ok(()),
            Ok(idm_cmd_id) => host.with_host(app, move |raw| unsafe {
                call_checked(raw, ffi::scite_host_execute_command_id(raw, idm_cmd_id))
            }),
            Err(_) => Ok(()),
        },
    };

    if let Err(err) = result {
        let _ = app.emit(
            "scite-error",
            HostError {
                code: -1,
                message: err,
            },
        );
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn parses_menu_language_triplets_preserving_raw_indices() {
        let sample = "&C / C++|c||#Hidden|hid||C&#|cs||Java&Script|js|$(keyJS)|Text|txt||";
        let entries = parse_menu_language(sample);
        assert_eq!(entries.len(), 4);
        assert_eq!(
            entries[0],
            LanguageEntry {
                menu_index: 0,
                idm_id: 1400,
                label: "C / C++".to_string(),
                extension: "c".to_string(),
            }
        );
        // Index 1 was commented out (#Hidden), so C# keeps raw index 2 (1402).
        assert_eq!(
            entries[1],
            LanguageEntry {
                menu_index: 2,
                idm_id: 1402,
                label: "C#".to_string(),
                extension: "cs".to_string(),
            }
        );
        assert_eq!(entries[2].label, "JavaScript");
        assert_eq!(entries[2].extension, "js");
        assert_eq!(entries[2].idm_id, 1403);
        assert_eq!(entries[3].label, "Text");
        assert_eq!(entries[3].extension, "txt");
        assert_eq!(entries[3].idm_id, 1404);
    }

    #[test]
    fn handles_empty_and_truncated_menu_language() {
        assert!(parse_menu_language("").is_empty());
        assert!(parse_menu_language("|||").is_empty());
        let partial = "Python|py";
        let entries = parse_menu_language(partial);
        assert_eq!(entries.len(), 1);
        assert_eq!(entries[0].label, "Python");
        assert_eq!(entries[0].extension, "py");
    }
}
