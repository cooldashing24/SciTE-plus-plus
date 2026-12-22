//! Owned Rust copies of borrowed `SciteEvent` payloads.
//!
//! Invariant: every borrowed C string or slice pointer inside `SciteEvent` is
//! copied immediately during the synchronous callback. No raw keystrokes,
//! `SCN_CHARADDED`, or document buffer contents exist in these types.

use crate::ffi::{SciteEvent, SciteEventKind, ScitePane};
use serde::Serialize;
use std::ffi::{c_char, CStr};
use std::mem::size_of;

#[derive(Debug, Clone, Copy, PartialEq, Eq, Serialize)]
#[serde(rename_all = "lowercase")]
pub enum PaneKind {
    None,
    Editor,
    Output,
}

impl From<ScitePane> for PaneKind {
    fn from(value: ScitePane) -> Self {
        match value {
            ScitePane::Editor => Self::Editor,
            ScitePane::Output => Self::Output,
            ScitePane::None => Self::None,
        }
    }
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct TabInfo {
    pub index: i32,
    pub title: String,
    pub file_path: String,
    pub dirty: bool,
    pub read_only: bool,
}

#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct TabListState {
    pub items: Vec<TabInfo>,
    pub active_index: i32,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct ActiveBufferState {
    pub index: i32,
    pub file_path: String,
    pub title: String,
    pub language: String,
    pub encoding: String,
    pub eol_mode: String,
    pub read_only: bool,
    pub dirty: bool,
    pub overwrite_mode: bool,
    pub line_count: i64,
    pub byte_length: i64,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct DirtyChanged {
    pub index: i32,
    pub dirty: bool,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct CursorStatus {
    pub line: i64,
    pub column: i64,
    pub sel_chars: i64,
    pub sel_lines: i64,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct ChromeVisibility {
    pub show_toolbar: bool,
    pub show_tabbar: bool,
    pub show_statusbar: bool,
    pub show_output: bool,
    pub output_split_vertical: bool,
}

impl Default for ChromeVisibility {
    fn default() -> Self {
        Self {
            show_toolbar: true,
            show_tabbar: false,
            show_statusbar: true,
            show_output: false,
            output_split_vertical: false,
        }
    }
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct MenuState {
    pub menu_id: i32,
    pub checked: bool,
    pub enabled: bool,
    pub removed: bool,
}

#[derive(Debug, Clone, Default, PartialEq, Eq, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct JobState {
    pub running: bool,
    pub command_label: String,
}

#[derive(Debug, Clone, PartialEq, Eq, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct HostError {
    pub code: i32,
    pub message: String,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub enum OwnedSciteEvent {
    TabListChanged(TabListState),
    ActiveBufferChanged(ActiveBufferState),
    DirtyChanged(DirtyChanged),
    StatusText(String),
    CursorStatus(CursorStatus),
    FocusChanged(PaneKind),
    ChromeVisibility(ChromeVisibility),
    MenuStateChanged(MenuState),
    OpenChildDialog(i32),
    JobStateChanged(JobState),
    Error(HostError),
}

#[derive(Debug, Clone, Serialize)]
#[serde(rename_all = "camelCase")]
pub struct HostSnapshot {
    pub attached: bool,
    pub startup_ms: Option<f64>,
    pub tabs: TabListState,
    pub active_buffer: Option<ActiveBufferState>,
    pub cursor: Option<CursorStatus>,
    pub focused_pane: PaneKind,
    pub chrome: ChromeVisibility,
    pub job: JobState,
    pub status_text: String,
    pub last_error: String,
}

impl Default for HostSnapshot {
    fn default() -> Self {
        Self {
            attached: false,
            startup_ms: None,
            tabs: TabListState::default(),
            active_buffer: None,
            cursor: None,
            focused_pane: PaneKind::None,
            chrome: ChromeVisibility::default(),
            job: JobState::default(),
            status_text: String::new(),
            last_error: String::new(),
        }
    }
}

impl HostSnapshot {
    pub fn apply_event(&mut self, event: &OwnedSciteEvent) {
        match event {
            OwnedSciteEvent::TabListChanged(tabs) => self.tabs = tabs.clone(),
            OwnedSciteEvent::ActiveBufferChanged(buf) => {
                self.active_buffer = Some(buf.clone());
                self.last_error.clear();
            }
            OwnedSciteEvent::DirtyChanged(dirty) => {
                if let Some(buf) = self.active_buffer.as_mut() {
                    if buf.index == dirty.index {
                        buf.dirty = dirty.dirty;
                    }
                }
                for item in &mut self.tabs.items {
                    if item.index == dirty.index {
                        item.dirty = dirty.dirty;
                    }
                }
            }
            OwnedSciteEvent::StatusText(text) => self.status_text = text.clone(),
            OwnedSciteEvent::CursorStatus(cursor) => self.cursor = Some(cursor.clone()),
            OwnedSciteEvent::FocusChanged(pane) => self.focused_pane = *pane,
            OwnedSciteEvent::ChromeVisibility(chrome) => self.chrome = chrome.clone(),
            OwnedSciteEvent::JobStateChanged(job) => self.job = job.clone(),
            OwnedSciteEvent::Error(err) => self.last_error = err.message.clone(),
            OwnedSciteEvent::MenuStateChanged(_) | OwnedSciteEvent::OpenChildDialog(_) => {}
        }
    }
}

unsafe fn copy_cstr(ptr: *const c_char) -> String {
    if ptr.is_null() {
        return String::new();
    }
    CStr::from_ptr(ptr).to_string_lossy().into_owned()
}

/// Immediately copy a borrowed `*const SciteEvent` into an owned Rust value.
///
/// # Safety
/// `event` must either be null or point to a valid `SciteEvent` initialized by
/// the C host for the duration of this call.
pub unsafe fn copy_scite_event(event: *const SciteEvent) -> Option<OwnedSciteEvent> {
    if event.is_null() {
        return None;
    }
    let ev = &*event;
    if ev.struct_size as usize != size_of::<SciteEvent>() {
        return None;
    }

    let kind = SciteEventKind::try_from(ev.kind).ok()?;

    Some(match kind {
        SciteEventKind::TabListChanged => {
            let payload = ev.data.tab_list;
            let mut items = Vec::new();
            if !payload.items.is_null() && payload.count > 0 {
                const MAX_TAB_COUNT: usize = 4096;
                let byte_len = payload
                    .count
                    .checked_mul(size_of::<crate::ffi::SciteTabInfo>());
                if payload.count > MAX_TAB_COUNT
                    || !byte_len.is_some_and(|n| n <= isize::MAX as usize)
                {
                    return None;
                }
                let slice = std::slice::from_raw_parts(payload.items, payload.count);
                items.reserve(slice.len());
                for item in slice {
                    items.push(TabInfo {
                        index: item.index,
                        title: copy_cstr(item.title),
                        file_path: copy_cstr(item.file_path),
                        dirty: item.dirty,
                        read_only: item.read_only,
                    });
                }
            }
            OwnedSciteEvent::TabListChanged(TabListState {
                items,
                active_index: payload.active_index,
            })
        }
        SciteEventKind::ActiveBufferChanged => {
            let p = ev.data.active_buffer;
            OwnedSciteEvent::ActiveBufferChanged(ActiveBufferState {
                index: p.index,
                file_path: copy_cstr(p.file_path),
                title: copy_cstr(p.title),
                language: copy_cstr(p.language),
                encoding: copy_cstr(p.encoding),
                eol_mode: copy_cstr(p.eol_mode),
                read_only: p.read_only,
                dirty: p.dirty,
                overwrite_mode: p.overwrite_mode,
                line_count: p.line_count,
                byte_length: p.byte_length,
            })
        }
        SciteEventKind::DirtyChanged => {
            let p = ev.data.dirty_changed;
            OwnedSciteEvent::DirtyChanged(DirtyChanged {
                index: p.index,
                dirty: p.dirty,
            })
        }
        SciteEventKind::StatusText => OwnedSciteEvent::StatusText(copy_cstr(ev.data.status_text)),
        SciteEventKind::CursorStatus => {
            let p = ev.data.cursor_status;
            OwnedSciteEvent::CursorStatus(CursorStatus {
                line: p.line,
                column: p.column,
                sel_chars: p.sel_chars,
                sel_lines: p.sel_lines,
            })
        }
        SciteEventKind::FocusChanged => {
            let pane = ScitePane::try_from(ev.data.focused_pane).unwrap_or(ScitePane::None);
            OwnedSciteEvent::FocusChanged(pane.into())
        }
        SciteEventKind::ChromeVisibility => {
            let p = ev.data.chrome_visibility;
            OwnedSciteEvent::ChromeVisibility(ChromeVisibility {
                show_toolbar: p.show_toolbar,
                show_tabbar: p.show_tabbar,
                show_statusbar: p.show_statusbar,
                show_output: p.show_output,
                output_split_vertical: p.output_split_vertical,
            })
        }
        SciteEventKind::MenuStateChanged => {
            let p = ev.data.menu_state;
            OwnedSciteEvent::MenuStateChanged(MenuState {
                menu_id: p.menu_id,
                checked: p.checked,
                enabled: p.enabled,
                removed: p.removed,
            })
        }
        SciteEventKind::OpenChildDialog => OwnedSciteEvent::OpenChildDialog(ev.data.dialog),
        SciteEventKind::JobStateChanged => {
            let p = ev.data.job_state;
            OwnedSciteEvent::JobStateChanged(JobState {
                running: p.running,
                command_label: copy_cstr(p.command_label),
            })
        }
        SciteEventKind::Error => {
            let p = ev.data.error;
            OwnedSciteEvent::Error(HostError {
                code: p.code,
                message: copy_cstr(p.message),
            })
        }
    })
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::ffi::{
        SciteActiveBufferPayload, SciteChromeVisibilityPayload, SciteCursorStatusPayload,
        SciteDirtyChangedPayload, SciteErrorPayload, SciteEventData, SciteStatus, SciteTabInfo,
        SciteTabListPayload,
    };
    use std::ffi::CString;

    #[test]
    fn rejects_null_mismatched_struct_size_and_unknown_discriminants() {
        unsafe {
            assert_eq!(copy_scite_event(std::ptr::null()), None);
            let bad = SciteEvent {
                struct_size: 4,
                kind: SciteEventKind::StatusText as i32,
                data: SciteEventData {
                    status_text: std::ptr::null(),
                },
            };
            assert_eq!(copy_scite_event(&bad), None);

            let unknown_kind = SciteEvent {
                struct_size: size_of::<SciteEvent>() as u32,
                kind: 999,
                data: SciteEventData {
                    status_text: std::ptr::null(),
                },
            };
            assert_eq!(copy_scite_event(&unknown_kind), None);

            let unknown_pane = SciteEvent {
                struct_size: size_of::<SciteEvent>() as u32,
                kind: SciteEventKind::FocusChanged as i32,
                data: SciteEventData { focused_pane: 999 },
            };
            assert_eq!(
                copy_scite_event(&unknown_pane),
                Some(OwnedSciteEvent::FocusChanged(PaneKind::None))
            );

            let dummy = SciteTabInfo {
                index: 0,
                title: std::ptr::null(),
                file_path: std::ptr::null(),
                dirty: false,
                read_only: false,
            };
            let huge_tabs = SciteEvent {
                struct_size: size_of::<SciteEvent>() as u32,
                kind: SciteEventKind::TabListChanged as i32,
                data: SciteEventData {
                    tab_list: SciteTabListPayload {
                        items: &dummy,
                        count: 5000,
                        active_index: 0,
                    },
                },
            };
            assert_eq!(copy_scite_event(&huge_tabs), None);
        }
    }

    #[test]
    fn copies_tab_list_into_owned_memory() {
        let mut title = b"main.cpp\0".to_vec();
        let mut path = b"/tmp/SciTE++ Project/main.cpp\0".to_vec();
        let item = SciteTabInfo {
            index: 0,
            title: title.as_ptr() as *const c_char,
            file_path: path.as_ptr() as *const c_char,
            dirty: true,
            read_only: false,
        };
        let ev = SciteEvent {
            struct_size: size_of::<SciteEvent>() as u32,
            kind: SciteEventKind::TabListChanged as i32,
            data: SciteEventData {
                tab_list: SciteTabListPayload {
                    items: &item,
                    count: 1,
                    active_index: 0,
                },
            },
        };

        let copied = unsafe { copy_scite_event(&ev) }.expect("tab list should copy");
        // Mutate the borrowed source buffers to prove Rust owns independent copies.
        title[0] = b'X';
        path[1] = b'Z';

        assert_eq!(
            copied,
            OwnedSciteEvent::TabListChanged(TabListState {
                items: vec![TabInfo {
                    index: 0,
                    title: "main.cpp".to_string(),
                    file_path: "/tmp/SciTE++ Project/main.cpp".to_string(),
                    dirty: true,
                    read_only: false,
                }],
                active_index: 0,
            })
        );
    }

    #[test]
    fn copies_active_buffer_metadata_and_handles_null_strings() {
        let lang = CString::new("rust").unwrap();
        let eol = CString::new("LF").unwrap();
        let enc = CString::new("UTF-8").unwrap();
        let ev = SciteEvent {
            struct_size: size_of::<SciteEvent>() as u32,
            kind: SciteEventKind::ActiveBufferChanged as i32,
            data: SciteEventData {
                active_buffer: SciteActiveBufferPayload {
                    index: 1,
                    file_path: std::ptr::null(),
                    title: std::ptr::null(),
                    language: lang.as_ptr(),
                    encoding: enc.as_ptr(),
                    eol_mode: eol.as_ptr(),
                    read_only: false,
                    dirty: true,
                    overwrite_mode: false,
                    line_count: 12,
                    byte_length: 256,
                },
            },
        };

        let copied = unsafe { copy_scite_event(&ev) }.expect("active buffer should copy");
        let OwnedSciteEvent::ActiveBufferChanged(buf) = copied else {
            panic!("wrong variant");
        };
        assert_eq!(buf.index, 1);
        assert_eq!(buf.file_path, "");
        assert_eq!(buf.title, "");
        assert_eq!(buf.language, "rust");
        assert_eq!(buf.encoding, "UTF-8");
        assert_eq!(buf.eol_mode, "LF");
        assert!(buf.dirty);
        assert_eq!(buf.line_count, 12);
        assert_eq!(buf.byte_length, 256);

        // Verify JSON payload shape contains metadata only — zero document content.
        let json = serde_json::to_value(&buf).unwrap();
        assert!(json.get("text").is_none());
        assert!(json.get("content").is_none());
        assert!(json.get("keystroke").is_none());
    }

    #[test]
    fn snapshot_applies_dirty_cursor_chrome_focus_and_error() {
        let mut snap = HostSnapshot::default();
        snap.apply_event(&OwnedSciteEvent::TabListChanged(TabListState {
            items: vec![TabInfo {
                index: 0,
                title: "a.py".into(),
                file_path: "/tmp/a.py".into(),
                dirty: false,
                read_only: false,
            }],
            active_index: 0,
        }));
        snap.apply_event(&OwnedSciteEvent::ActiveBufferChanged(ActiveBufferState {
            index: 0,
            file_path: "/tmp/a.py".into(),
            title: "a.py".into(),
            language: "python".into(),
            encoding: "UTF-8".into(),
            eol_mode: "LF".into(),
            read_only: false,
            dirty: false,
            overwrite_mode: false,
            line_count: 5,
            byte_length: 80,
        }));

        let dirty_ev = SciteEvent {
            struct_size: size_of::<SciteEvent>() as u32,
            kind: SciteEventKind::DirtyChanged as i32,
            data: SciteEventData {
                dirty_changed: SciteDirtyChangedPayload {
                    index: 0,
                    dirty: true,
                },
            },
        };
        snap.apply_event(&unsafe { copy_scite_event(&dirty_ev) }.unwrap());
        assert!(snap.active_buffer.as_ref().unwrap().dirty);
        assert!(snap.tabs.items[0].dirty);

        let cursor_ev = SciteEvent {
            struct_size: size_of::<SciteEvent>() as u32,
            kind: SciteEventKind::CursorStatus as i32,
            data: SciteEventData {
                cursor_status: SciteCursorStatusPayload {
                    line: 3,
                    column: 7,
                    sel_chars: 4,
                    sel_lines: 1,
                },
            },
        };
        snap.apply_event(&unsafe { copy_scite_event(&cursor_ev) }.unwrap());
        assert_eq!(snap.cursor.as_ref().unwrap().line, 3);
        assert_eq!(snap.cursor.as_ref().unwrap().column, 7);

        let chrome_ev = SciteEvent {
            struct_size: size_of::<SciteEvent>() as u32,
            kind: SciteEventKind::ChromeVisibility as i32,
            data: SciteEventData {
                chrome_visibility: SciteChromeVisibilityPayload {
                    show_toolbar: true,
                    show_tabbar: false,
                    show_statusbar: true,
                    show_output: true,
                    output_split_vertical: false,
                },
            },
        };
        snap.apply_event(&unsafe { copy_scite_event(&chrome_ev) }.unwrap());
        assert!(snap.chrome.show_output);

        let err_msg = CString::new("open failed").unwrap();
        let err_ev = SciteEvent {
            struct_size: size_of::<SciteEvent>() as u32,
            kind: SciteEventKind::Error as i32,
            data: SciteEventData {
                error: SciteErrorPayload {
                    code: SciteStatus::ErrIo as i32,
                    message: err_msg.as_ptr(),
                },
            },
        };
        snap.apply_event(&unsafe { copy_scite_event(&err_ev) }.unwrap());
        assert_eq!(snap.last_error, "open failed");
    }
}
