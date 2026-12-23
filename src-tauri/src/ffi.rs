//! Raw C ABI declarations matching `native/common/editor_events.h` and
//! `native/common/editor_api.h` (`SCITE_HOST_ABI_VERSION == 1`).
//!
//! `scite_host_send_message` is intentionally NOT exposed to React IPC.

#![allow(dead_code)]

use std::ffi::{c_char, c_void};

pub const SCITE_HOST_ABI_VERSION: u32 = 1;

#[repr(C)]
pub struct SciteHost {
    _private: [u8; 0],
}

#[repr(i32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub enum SciteStatus {
    Ok = 0,
    ErrWrongThread = 1,
    ErrInvalidArg = 2,
    ErrIo = 3,
    ErrUnsupported = 4,
    ErrInternal = 5,
    ErrAbiMismatch = 6,
}

impl TryFrom<i32> for SciteStatus {
    type Error = i32;

    fn try_from(value: i32) -> Result<Self, i32> {
        match value {
            0 => Ok(Self::Ok),
            1 => Ok(Self::ErrWrongThread),
            2 => Ok(Self::ErrInvalidArg),
            3 => Ok(Self::ErrIo),
            4 => Ok(Self::ErrUnsupported),
            5 => Ok(Self::ErrInternal),
            6 => Ok(Self::ErrAbiMismatch),
            other => Err(other),
        }
    }
}

#[repr(i32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub enum ScitePane {
    None = 0,
    Editor = 1,
    Output = 2,
}

impl TryFrom<i32> for ScitePane {
    type Error = i32;

    fn try_from(value: i32) -> Result<Self, i32> {
        match value {
            0 => Ok(Self::None),
            1 => Ok(Self::Editor),
            2 => Ok(Self::Output),
            other => Err(other),
        }
    }
}

#[repr(i32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub enum SciteChildDialog {
    GoLine = 1,
    TabSize = 2,
    Parameters = 3,
    Abbrev = 4,
    FindInFiles = 5,
    FindReplace = 6,
}

#[repr(i32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub enum ScitePlatformKind {
    Macos = 1,
    Windows = 2,
    Linux = 3,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct SciteMacosWindow {
    pub ns_window: *mut c_void,
    pub wk_webview: *mut c_void,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct SciteWindowsWindow {
    pub hwnd: *mut c_void,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct SciteLinuxGtkWindow {
    pub gtk_window: *mut c_void,
    pub gtk_container: *mut c_void,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub union ScitePlatformHandle {
    pub macos: SciteMacosWindow,
    pub windows: SciteWindowsWindow,
    pub linux_gtk: SciteLinuxGtkWindow,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct SciteKeyValue {
    pub key: *const c_char,
    pub value: *const c_char,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct SciteFindInFilesParams {
    pub find_text: *const c_char,
    pub directory: *const c_char,
    pub file_filter: *const c_char,
    pub match_case: bool,
    pub whole_word: bool,
    pub recurse_subdirs: bool,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct ScitePlatformWindow {
    pub kind: i32,
    pub handle: ScitePlatformHandle,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct SciteTabInfo {
    pub index: i32,
    pub title: *const c_char,
    pub file_path: *const c_char,
    pub dirty: bool,
    pub read_only: bool,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct SciteTabListPayload {
    pub items: *const SciteTabInfo,
    pub count: usize,
    pub active_index: i32,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct SciteActiveBufferPayload {
    pub index: i32,
    pub file_path: *const c_char,
    pub title: *const c_char,
    pub language: *const c_char,
    pub encoding: *const c_char,
    pub eol_mode: *const c_char,
    pub read_only: bool,
    pub dirty: bool,
    pub overwrite_mode: bool,
    pub line_count: i64,
    pub byte_length: i64,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct SciteCursorStatusPayload {
    pub line: i64,
    pub column: i64,
    pub sel_chars: i64,
    pub sel_lines: i64,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct SciteChromeVisibilityPayload {
    pub show_toolbar: bool,
    pub show_tabbar: bool,
    pub show_statusbar: bool,
    pub show_output: bool,
    pub output_split_vertical: bool,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct SciteMenuStatePayload {
    pub menu_id: i32,
    pub checked: bool,
    pub enabled: bool,
    pub removed: bool,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct SciteJobStatePayload {
    pub running: bool,
    pub command_label: *const c_char,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct SciteErrorPayload {
    pub code: i32,
    pub message: *const c_char,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct SciteDirtyChangedPayload {
    pub index: i32,
    pub dirty: bool,
}

#[repr(i32)]
#[derive(Debug, Copy, Clone, PartialEq, Eq)]
pub enum SciteEventKind {
    TabListChanged = 1,
    ActiveBufferChanged = 2,
    DirtyChanged = 3,
    StatusText = 4,
    CursorStatus = 5,
    FocusChanged = 6,
    ChromeVisibility = 7,
    MenuStateChanged = 8,
    OpenChildDialog = 9,
    JobStateChanged = 10,
    Error = 11,
}

impl TryFrom<i32> for SciteEventKind {
    type Error = i32;

    fn try_from(value: i32) -> Result<Self, i32> {
        match value {
            1 => Ok(Self::TabListChanged),
            2 => Ok(Self::ActiveBufferChanged),
            3 => Ok(Self::DirtyChanged),
            4 => Ok(Self::StatusText),
            5 => Ok(Self::CursorStatus),
            6 => Ok(Self::FocusChanged),
            7 => Ok(Self::ChromeVisibility),
            8 => Ok(Self::MenuStateChanged),
            9 => Ok(Self::OpenChildDialog),
            10 => Ok(Self::JobStateChanged),
            11 => Ok(Self::Error),
            other => Err(other),
        }
    }
}

#[repr(C)]
#[derive(Copy, Clone)]
pub union SciteEventData {
    pub tab_list: SciteTabListPayload,
    pub active_buffer: SciteActiveBufferPayload,
    pub dirty_changed: SciteDirtyChangedPayload,
    pub status_text: *const c_char,
    pub cursor_status: SciteCursorStatusPayload,
    pub focused_pane: i32,
    pub chrome_visibility: SciteChromeVisibilityPayload,
    pub menu_state: SciteMenuStatePayload,
    pub dialog: i32,
    pub job_state: SciteJobStatePayload,
    pub error: SciteErrorPayload,
}

#[repr(C)]
#[derive(Copy, Clone)]
pub struct SciteEvent {
    pub struct_size: u32,
    pub kind: i32,
    pub data: SciteEventData,
}

pub type SciteEventCallback = Option<unsafe extern "C" fn(*const SciteEvent, *mut c_void)>;

#[repr(C)]
#[derive(Copy, Clone)]
pub struct SciteHostConfig {
    pub abi_version: u32,
    pub struct_size: u32,
    pub default_home_utf8: *const c_char,
    pub user_home_utf8: *const c_char,
    pub on_event: SciteEventCallback,
    pub user_data: *mut c_void,
}

#[repr(C)]
#[derive(Debug, Copy, Clone)]
pub struct SciteRect {
    pub x: f64,
    pub y: f64,
    pub width: f64,
    pub height: f64,
    pub viewport_w: f64,
    pub viewport_h: f64,
}

#[repr(C)]
#[derive(Debug, Copy, Clone, Default)]
pub struct SciteUiPrefs {
    pub tab_width: i32,
    pub indent_size: i32,
    pub use_tabs: bool,
    pub split_vertical: bool,
    pub show_output: bool,
    pub output_height: i32,
    pub output_width: i32,
}

extern "C" {
    pub fn scite_host_create(
        config: *const SciteHostConfig,
        out_host: *mut *mut SciteHost,
    ) -> i32;
    pub fn scite_host_attach(
        host: *mut SciteHost,
        window: *const ScitePlatformWindow,
    ) -> i32;
    pub fn scite_host_detach(host: *mut SciteHost) -> i32;
    pub fn scite_host_destroy(host: *mut SciteHost);

    pub fn scite_host_set_pane_rect(
        host: *mut SciteHost,
        pane: i32,
        rect: *const SciteRect,
        visible: bool,
    ) -> i32;
    pub fn scite_host_focus_pane(host: *mut SciteHost, pane: i32) -> i32;

    pub fn scite_host_new_buffer(host: *mut SciteHost) -> i32;
    pub fn scite_host_open_path(host: *mut SciteHost, path_utf8: *const c_char) -> i32;
    pub fn scite_host_open_dialog(host: *mut SciteHost) -> i32;
    pub fn scite_host_save(host: *mut SciteHost) -> i32;
    pub fn scite_host_save_as_path(host: *mut SciteHost, path_utf8: *const c_char) -> i32;
    pub fn scite_host_save_dialog(host: *mut SciteHost) -> i32;
    pub fn scite_host_save_copy(host: *mut SciteHost, path_utf8: *const c_char) -> i32;
    pub fn scite_host_export_as(
        host: *mut SciteHost,
        format: i32,
        path_utf8: *const c_char,
    ) -> i32;
    pub fn scite_host_close_buffer(host: *mut SciteHost, index: i32) -> i32;
    pub fn scite_host_activate_buffer(host: *mut SciteHost, index: i32) -> i32;

    pub fn scite_host_execute_command_id(host: *mut SciteHost, idm_cmd_id: i32) -> i32;
    pub fn scite_host_run_tool_index(host: *mut SciteHost, tool_index: i32) -> i32;
    pub fn scite_host_stop_execute(host: *mut SciteHost) -> i32;
    pub fn scite_host_compile_and_run(host: *mut SciteHost) -> i32;
    pub fn scite_host_set_language(
        host: *mut SciteHost,
        language_name: *const c_char,
    ) -> i32;

    pub fn scite_host_find_in_files(
        host: *mut SciteHost,
        params: *const SciteFindInFilesParams,
    ) -> i32;
    pub fn scite_host_goto_line(host: *mut SciteHost, line_1based: i64) -> i32;
    pub fn scite_host_set_tab_size(
        host: *mut SciteHost,
        tab_width: i32,
        use_tabs: bool,
    ) -> i32;
    pub fn scite_host_set_indentation(
        host: *mut SciteHost,
        tab_width: i32,
        indent_size: i32,
        use_tabs: bool,
    ) -> i32;
    pub fn scite_host_set_output_size(
        host: *mut SciteHost,
        vertical_split: bool,
        size_px: i32,
    ) -> i32;
    pub fn scite_host_get_ui_prefs(host: *mut SciteHost, out_prefs: *mut SciteUiPrefs) -> i32;
    pub fn scite_host_adjust_zoom(host: *mut SciteHost, delta: i32) -> i32;
    pub fn scite_host_set_parameters(
        host: *mut SciteHost,
        pairs: *const SciteKeyValue,
        count: usize,
    ) -> i32;

    pub fn scite_host_get_property(
        host: *mut SciteHost,
        key_utf8: *const c_char,
        out_buf: *mut c_char,
        cap: usize,
        out_needed: *mut usize,
    ) -> i32;
    pub fn scite_host_localize_string(
        host: *mut SciteHost,
        key_utf8: *const c_char,
        out_buf: *mut c_char,
        cap: usize,
        out_needed: *mut usize,
    ) -> i32;

    pub fn scite_host_request_quit(host: *mut SciteHost, out_allow_quit: *mut bool) -> i32;

    pub fn scite_host_last_error(host: *const SciteHost) -> *const c_char;
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::mem::{align_of, offset_of, size_of};

    #[test]
    fn ffi_struct_layouts_match_c11_abi() {
        assert_eq!((size_of::<SciteHostConfig>(), align_of::<SciteHostConfig>()), (40, 8));
        assert_eq!((size_of::<ScitePlatformWindow>(), align_of::<ScitePlatformWindow>()), (24, 8));
        assert_eq!((size_of::<SciteRect>(), align_of::<SciteRect>()), (48, 8));
        assert_eq!((size_of::<SciteEvent>(), align_of::<SciteEvent>()), (80, 8));
        assert_eq!(offset_of!(SciteEvent, data), 8);
        assert_eq!((size_of::<SciteTabInfo>(), align_of::<SciteTabInfo>()), (32, 8));
        assert_eq!((size_of::<SciteActiveBufferPayload>(), align_of::<SciteActiveBufferPayload>()), (72, 8));
        assert_eq!((size_of::<SciteCursorStatusPayload>(), align_of::<SciteCursorStatusPayload>()), (32, 8));
        assert_eq!((size_of::<SciteChromeVisibilityPayload>(), align_of::<SciteChromeVisibilityPayload>()), (5, 1));
        assert_eq!((size_of::<SciteMenuStatePayload>(), align_of::<SciteMenuStatePayload>()), (8, 4));
        assert_eq!((size_of::<SciteJobStatePayload>(), align_of::<SciteJobStatePayload>()), (16, 8));
        assert_eq!((size_of::<SciteErrorPayload>(), align_of::<SciteErrorPayload>()), (16, 8));
        assert_eq!((size_of::<SciteUiPrefs>(), align_of::<SciteUiPrefs>()), (20, 4));
        assert_eq!(
            (
                size_of::<SciteFindInFilesParams>(),
                align_of::<SciteFindInFilesParams>()
            ),
            (32, 8)
        );
    }
}
