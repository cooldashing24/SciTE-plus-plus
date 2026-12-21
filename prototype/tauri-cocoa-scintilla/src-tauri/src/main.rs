#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

use serde::Serialize;
use std::ffi::{c_char, c_void, CStr, CString};
use std::sync::{Mutex, OnceLock};
use std::time::Instant;
use tauri::menu::{Menu, MenuItem, PredefinedMenuItem, Submenu};
use tauri::{AppHandle, Emitter, Manager};

#[repr(C)]
struct HostStateEvent {
    file_path: *const c_char,
    lexer_name: *const c_char,
    dirty: bool,
    editor_focused: bool,
    byte_length: i64,
    line_count: i64,
    appkit_x: f64,
    appkit_y: f64,
    appkit_w: f64,
    appkit_h: f64,
    content_flipped: bool,
    last_error: *const c_char,
}

type HostStateCallback = extern "C" fn(*const HostStateEvent, *mut c_void);

extern "C" {
    fn host_attach(
        ns_window: *mut c_void,
        wk_webview: *mut c_void,
        cb: HostStateCallback,
        user_data: *mut c_void,
    ) -> bool;
    fn host_set_container_rect(
        x: f64,
        y: f64,
        width: f64,
        height: f64,
        viewport_w: f64,
        viewport_h: f64,
    );
    fn host_set_lexer(lexer_name: *const c_char);
    fn host_focus_editor();
    fn host_find_next(query: *const c_char);
    fn host_open_dialog();
    fn host_save_dialog();
    fn host_save_current();
}

#[derive(Clone, Serialize)]
#[serde(rename_all = "camelCase")]
struct HostStatePayload {
    file_path: String,
    lexer_name: String,
    dirty: bool,
    editor_focused: bool,
    byte_length: i64,
    line_count: i64,
    appkit_x: f64,
    appkit_y: f64,
    appkit_w: f64,
    appkit_h: f64,
    content_flipped: bool,
    last_error: String,
}

static PROCESS_START: OnceLock<Instant> = OnceLock::new();
static STARTUP_MS: OnceLock<f64> = OnceLock::new();
static APP_HANDLE: OnceLock<AppHandle> = OnceLock::new();
static LAST_STATE: OnceLock<Mutex<Option<HostStatePayload>>> = OnceLock::new();

unsafe fn cstr_to_string(ptr: *const c_char) -> String {
    if ptr.is_null() {
        String::new()
    } else {
        CStr::from_ptr(ptr).to_string_lossy().into_owned()
    }
}

extern "C" fn on_host_state(ev: *const HostStateEvent, _user_data: *mut c_void) {
    if ev.is_null() {
        return;
    }
    let payload = unsafe {
        let e = &*ev;
        HostStatePayload {
            file_path: cstr_to_string(e.file_path),
            lexer_name: cstr_to_string(e.lexer_name),
            dirty: e.dirty,
            editor_focused: e.editor_focused,
            byte_length: e.byte_length,
            line_count: e.line_count,
            appkit_x: e.appkit_x,
            appkit_y: e.appkit_y,
            appkit_w: e.appkit_w,
            appkit_h: e.appkit_h,
            content_flipped: e.content_flipped,
            last_error: cstr_to_string(e.last_error),
        }
    };
    if let Some(m) = LAST_STATE.get() {
        if let Ok(mut g) = m.lock() {
            *g = Some(payload.clone());
        }
    }
    if let Some(app) = APP_HANDLE.get() {
        let _ = app.emit("host-state", payload);
    }
}

#[tauri::command]
fn set_container_rect(x: f64, y: f64, width: f64, height: f64, viewport_w: f64, viewport_h: f64) {
    unsafe {
        host_set_container_rect(x, y, width, height, viewport_w, viewport_h);
    }
}

#[tauri::command]
fn set_lexer(name: String) {
    if let Ok(c) = CString::new(name) {
        unsafe { host_set_lexer(c.as_ptr()) };
    }
}

#[tauri::command]
fn focus_editor() {
    unsafe { host_focus_editor() };
}

#[tauri::command]
fn find_next(query: String) {
    if let Ok(c) = CString::new(query) {
        unsafe { host_find_next(c.as_ptr()) };
    }
}

#[tauri::command]
fn open_file() {
    unsafe { host_open_dialog() };
}

#[tauri::command]
fn save_file() {
    unsafe { host_save_current() };
}

#[tauri::command]
fn save_file_as() {
    unsafe { host_save_dialog() };
}

#[tauri::command]
fn get_startup_ms() -> Option<f64> {
    STARTUP_MS.get().copied()
}

fn main() {
    let _ = PROCESS_START.set(Instant::now());
    let _ = LAST_STATE.set(Mutex::new(None));

    tauri::Builder::default()
        .setup(|app| {
            let _ = APP_HANDLE.set(app.handle().clone());

            // PredefinedMenuItem routes Edit actions via nil-targeted macOS responder chain
            let app_menu = Submenu::with_items(
                app,
                "SciTE Prototype",
                true,
                &[
                    &PredefinedMenuItem::about(app, None, None)?,
                    &PredefinedMenuItem::separator(app)?,
                    &PredefinedMenuItem::hide(app, None)?,
                    &PredefinedMenuItem::quit(app, None)?,
                ],
            )?;

            let open_item = MenuItem::with_id(app, "open", "Open…", true, Some("CmdOrCtrl+O"))?;
            let save_item = MenuItem::with_id(app, "save", "Save", true, Some("CmdOrCtrl+S"))?;
            let save_as_item =
                MenuItem::with_id(app, "save_as", "Save As…", true, Some("CmdOrCtrl+Shift+S"))?;

            let file_menu = Submenu::with_items(
                app,
                "File",
                true,
                &[&open_item, &save_item, &save_as_item],
            )?;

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
                ],
            )?;

            let menu = Menu::with_items(app, &[&app_menu, &file_menu, &edit_menu])?;
            app.set_menu(menu)?;

            app.on_menu_event(|_app, event| match event.id().as_ref() {
                "open" => unsafe { host_open_dialog() },
                "save" => unsafe { host_save_current() },
                "save_as" => unsafe { host_save_dialog() },
                _ => {}
            });

            let window = app.get_webview_window("main").expect("main window missing");
            let app_handle = app.handle().clone();
            window.with_webview(move |webview| {
                #[cfg(target_os = "macos")]
                {
                    let ok = unsafe {
                        host_attach(
                            webview.ns_window(),
                            webview.inner(),
                            on_host_state,
                            std::ptr::null_mut(),
                        )
                    };
                    if let Some(start) = PROCESS_START.get() {
                        let elapsed = start.elapsed().as_secs_f64() * 1000.0;
                        let _ = STARTUP_MS.set(elapsed);
                        println!(
                            "[prototype] host_attach={} startup_to_attach={:.2}ms pid={}",
                            ok,
                            elapsed,
                            std::process::id()
                        );
                        let _ = app_handle.emit("host-ready", elapsed);
                    }
                    if !ok {
                        eprintln!("[prototype] ERROR: host_attach failed");
                    }
                }
            })?;

            Ok(())
        })
        .invoke_handler(tauri::generate_handler![
            set_container_rect,
            set_lexer,
            focus_editor,
            find_next,
            open_file,
            save_file,
            save_file_as,
            get_startup_ms,
        ])
        .run(tauri::generate_context!())
        .expect("error running tauri prototype");
}
