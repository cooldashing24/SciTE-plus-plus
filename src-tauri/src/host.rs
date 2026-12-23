//! Safe main-thread-enforced Rust wrapper around the opaque `SciteHost*` C ABI.

use crate::events::{copy_scite_event, HostSnapshot, OwnedSciteEvent};
use crate::ffi::{
    self, SciteEvent, SciteHost, SciteHostConfig, SciteMacosWindow, ScitePane,
    ScitePlatformHandle, ScitePlatformKind, ScitePlatformWindow, SciteRect, SciteStatus,
    SCITE_HOST_ABI_VERSION,
};
use std::ffi::{c_void, CStr, CString};
use std::mem::size_of;
use std::panic::{catch_unwind, AssertUnwindSafe};
use std::sync::{mpsc, Arc, Mutex};
use std::time::Duration;
use tauri::{AppHandle, Emitter, Manager, WebviewUrl, WebviewWindowBuilder};

#[cfg(target_os = "macos")]
extern "C" {
    fn pthread_main_np() -> std::ffi::c_int;
}

const MAX_PROPERTY_VALUE_BYTES: usize = 1_048_576;

pub fn is_main_thread() -> bool {
    #[cfg(target_os = "macos")]
    unsafe {
        pthread_main_np() != 0
    }
    #[cfg(not(target_os = "macos"))]
    {
        true
    }
}

pub fn status_to_result(status: SciteStatus, last_error: &str) -> Result<(), String> {
    if status == SciteStatus::Ok {
        return Ok(());
    }
    let detail = last_error.trim();
    let label = match status {
        SciteStatus::Ok => unreachable!(),
        SciteStatus::ErrWrongThread => "wrong thread (scite_host_* requires main thread)",
        SciteStatus::ErrInvalidArg => "invalid argument",
        SciteStatus::ErrIo => "I/O error",
        SciteStatus::ErrUnsupported => "unsupported operation",
        SciteStatus::ErrInternal => "internal native host error",
        SciteStatus::ErrAbiMismatch => "ABI version/struct_size mismatch",
    };
    if detail.is_empty() {
        Err(label.to_string())
    } else {
        Err(format!("{label}: {detail}"))
    }
}

struct EventContext {
    app: AppHandle,
    snapshot: Arc<Mutex<HostSnapshot>>,
}

unsafe extern "C" fn on_scite_event(ev: *const SciteEvent, user_data: *mut c_void) {
    let _ = catch_unwind(AssertUnwindSafe(|| {
        if ev.is_null() || user_data.is_null() {
            return;
        }
        let Some(owned) = copy_scite_event(ev) else {
            return;
        };
        let ctx = &*(user_data as *const EventContext);
        if let Ok(mut snap) = ctx.snapshot.lock() {
            snap.apply_event(&owned);
        }
        emit_owned_event(&ctx.app, &owned);
    }));
}

#[derive(Debug, Clone, serde::Serialize, serde::Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct UiPrefs {
    pub tab_width: i32,
    pub indent_size: i32,
    pub use_tabs: bool,
    pub split_vertical: bool,
    pub show_output: bool,
    pub output_height: i32,
    pub output_width: i32,
}

impl From<ffi::SciteUiPrefs> for UiPrefs {
    fn from(p: ffi::SciteUiPrefs) -> Self {
        Self {
            tab_width: p.tab_width,
            indent_size: p.indent_size,
            use_tabs: p.use_tabs,
            split_vertical: p.split_vertical,
            show_output: p.show_output,
            output_height: p.output_height,
            output_width: p.output_width,
        }
    }
}

#[derive(Debug, Clone, serde::Serialize, serde::Deserialize)]
#[serde(rename_all = "camelCase")]
pub struct SavedWindowState {
    pub width: f64,
    pub height: f64,
    pub x: f64,
    pub y: f64,
}

fn window_state_path(app: &AppHandle) -> Option<std::path::PathBuf> {
    if let Some(env_user) = std::env::var_os("SciTE_USERHOME") {
        let p = std::path::PathBuf::from(env_user);
        if p.is_absolute() {
            return Some(p.join("scitepp_window.json"));
        }
    }
    let dir = app.path().app_data_dir().ok()?;
    Some(dir.join("scitepp_window.json"))
}

pub fn save_window_state(app: &AppHandle) {
    let Some(win) = app.get_webview_window("main") else {
        return;
    };
    let (Ok(size), Ok(pos)) = (win.inner_size(), win.outer_position()) else {
        return;
    };
    let scale = win.scale_factor().unwrap_or(1.0).max(0.5);
    let width = size.width as f64 / scale;
    let height = size.height as f64 / scale;
    if !(520.0..=7680.0).contains(&width) || !(360.0..=4320.0).contains(&height) {
        return;
    }
    let state = SavedWindowState {
        width: width.round(),
        height: height.round(),
        x: (pos.x as f64 / scale).round(),
        y: (pos.y as f64 / scale).round(),
    };
    let Some(path) = window_state_path(app) else {
        return;
    };
    let Some(parent) = path.parent() else {
        return;
    };
    if std::fs::create_dir_all(parent).is_err() {
        return;
    }
    let Ok(json) = serde_json::to_vec(&state) else {
        return;
    };
    let tmp = parent.join("scitepp_window.json.tmp");
    if std::fs::write(&tmp, json).is_ok() {
        #[cfg(unix)]
        {
            use std::os::unix::fs::PermissionsExt;
            let _ = std::fs::set_permissions(&tmp, std::fs::Permissions::from_mode(0o600));
        }
        let _ = std::fs::rename(&tmp, &path);
    }
}

pub fn restore_window_state(app: &AppHandle) {
    let Some(win) = app.get_webview_window("main") else {
        return;
    };
    let Some(path) = window_state_path(app) else {
        return;
    };
    let Ok(bytes) = std::fs::read(&path) else {
        return;
    };
    if bytes.len() > 4096 {
        return;
    }
    let Ok(state) = serde_json::from_slice::<SavedWindowState>(&bytes) else {
        return;
    };
    if !state.width.is_finite()
        || !state.height.is_finite()
        || !state.x.is_finite()
        || !state.y.is_finite()
        || !(520.0..=7680.0).contains(&state.width)
        || !(360.0..=4320.0).contains(&state.height)
    {
        return;
    }
    let _ = win.set_size(tauri::LogicalSize::new(state.width, state.height));
    // Only restore position when the saved origin intersects an active monitor.
    if let Ok(monitors) = win.available_monitors() {
        let on_screen = monitors.iter().any(|m| {
            let s = m.scale_factor().max(0.5);
            let mx = m.position().x as f64 / s;
            let my = m.position().y as f64 / s;
            let mw = m.size().width as f64 / s;
            let mh = m.size().height as f64 / s;
            state.x + state.width > mx + 60.0
                && state.x < mx + mw - 60.0
                && state.y >= my - 20.0
                && state.y < my + mh - 60.0
        });
        if on_screen {
            let _ = win.set_position(tauri::LogicalPosition::new(state.x, state.y));
        }
    }
}

pub fn open_tabsize_window(app: &AppHandle) -> Result<(), String> {
    if let Some(existing) = app.get_webview_window("tabsize") {
        let _ = existing.unminimize();
        let _ = existing.show();
        let _ = existing.set_focus();
        return Ok(());
    }
    let mut builder = WebviewWindowBuilder::new(
        app,
        "tabsize",
        WebviewUrl::App("index.html?dialog=tabsize".into()),
    )
    .title("Indentation Settings")
    .inner_size(340.0, 260.0)
    .resizable(false)
    .minimizable(false)
    .maximizable(false)
    .center();

    if let Some(parent) = app.get_webview_window("main") {
        builder = builder
            .parent(&parent)
            .map_err(|e| format!("failed to attach dialog parent window: {e}"))?;
    }
    builder
        .build()
        .map(|_| ())
        .map_err(|e| format!("failed to open Indentation Settings dialog: {e}"))
}

fn emit_owned_event(app: &AppHandle, event: &OwnedSciteEvent) {
    match event {
        OwnedSciteEvent::TabListChanged(p) => {
            if let Some(reg) = app.try_state::<crate::menu::MenuRegistry>() {
                reg.rebuild_buffers(app, p);
            }
            let _ = app.emit("scite-tab-list", p);
        }
        OwnedSciteEvent::ActiveBufferChanged(p) => {
            let _ = app.emit("scite-active-buffer", p);
        }
        OwnedSciteEvent::DirtyChanged(p) => {
            let _ = app.emit("scite-dirty-changed", p);
        }
        OwnedSciteEvent::StatusText(p) => {
            let _ = app.emit("scite-status-text", p);
        }
        OwnedSciteEvent::CursorStatus(p) => {
            let _ = app.emit("scite-cursor-status", p);
        }
        OwnedSciteEvent::FocusChanged(p) => {
            let _ = app.emit("scite-focus-changed", p);
        }
        OwnedSciteEvent::ChromeVisibility(p) => {
            if let Some(reg) = app.try_state::<crate::menu::MenuRegistry>() {
                reg.apply_checked(crate::menu::IDM_TOGGLEOUTPUT, p.show_output);
            }
            let _ = app.emit("scite-chrome-visibility", p);
        }
        OwnedSciteEvent::MenuStateChanged(p) => {
            if let Some(reg) = app.try_state::<crate::menu::MenuRegistry>() {
                reg.apply_menu_state(p);
            }
            let _ = app.emit("scite-menu-state", p);
        }
        OwnedSciteEvent::OpenChildDialog(id) => {
            if *id == 2 {
                if let Err(err) = open_tabsize_window(app) {
                    let _ = app.emit(
                        "scite-error",
                        crate::events::HostError {
                            code: -1,
                            message: err,
                        },
                    );
                }
            }
            let _ = app.emit("scite-open-dialog", *id);
        }
        OwnedSciteEvent::JobStateChanged(p) => {
            if let Some(reg) = app.try_state::<crate::menu::MenuRegistry>() {
                reg.set_stop_enabled(p.running);
            }
            let _ = app.emit("scite-job-state", p);
        }
        OwnedSciteEvent::Error(p) => {
            let _ = app.emit("scite-error", p);
        }
    }
}

struct StoredHost {
    raw: *mut SciteHost,
    event_ctx: *mut EventContext,
}

// Safety: `raw` is only ever dereferenced on the OS main thread enforced by
// `HostManager::run_on_main_thread`.
unsafe impl Send for StoredHost {}

#[derive(Clone)]
pub struct HostManager {
    host: Arc<Mutex<Option<StoredHost>>>,
    snapshot: Arc<Mutex<HostSnapshot>>,
}

impl HostManager {
    pub fn new() -> Self {
        Self {
            host: Arc::new(Mutex::new(None)),
            snapshot: Arc::new(Mutex::new(HostSnapshot::default())),
        }
    }

    pub fn snapshot(&self) -> HostSnapshot {
        self.snapshot
            .lock()
            .map(|g| g.clone())
            .unwrap_or_default()
    }

    pub fn set_startup_ms(&self, ms: f64) {
        if let Ok(mut g) = self.snapshot.lock() {
            g.attached = true;
            g.startup_ms = Some(ms);
        }
    }

    /// Create and attach `SciteHost` on the OS main thread.
    ///
    /// # Safety
    /// Must be called on the OS main thread with valid AppKit window/webview pointers.
    pub unsafe fn create_and_attach_macos(
        &self,
        app: AppHandle,
        ns_window: *mut c_void,
        wk_webview: *mut c_void,
        default_home_override: Option<&str>,
    ) -> Result<(), String> {
        if !is_main_thread() {
            return Err("create_and_attach_macos must run on main thread".to_string());
        }
        if ns_window.is_null() {
            return Err("NSWindow pointer is null".to_string());
        }
        {
            let guard = self
                .host
                .lock()
                .map_err(|_| "host mutex poisoned".to_string())?;
            if guard.is_some() {
                return Err("native editor host is already attached".to_string());
            }
        }

        let default_home_c = match default_home_override {
            Some(s) if !s.is_empty() => Some(
                CString::new(s)
                    .map_err(|_| "default_home contains interior NUL byte".to_string())?,
            ),
            _ => None,
        };

        let ctx_box = Box::new(EventContext {
            app,
            snapshot: Arc::clone(&self.snapshot),
        });
        let ctx_ptr = Box::into_raw(ctx_box);

        let config = SciteHostConfig {
            abi_version: SCITE_HOST_ABI_VERSION,
            struct_size: size_of::<SciteHostConfig>() as u32,
            default_home_utf8: default_home_c
                .as_ref()
                .map_or(std::ptr::null(), |c| c.as_ptr()),
            user_home_utf8: std::ptr::null(),
            on_event: Some(on_scite_event),
            user_data: ctx_ptr as *mut c_void,
        };

        let mut raw_host: *mut SciteHost = std::ptr::null_mut();
        let create_status = ffi::scite_host_create(&config, &mut raw_host);
        if create_status != SciteStatus::Ok as i32 || raw_host.is_null() {
            let err = if !raw_host.is_null() {
                let msg = read_last_error(raw_host);
                ffi::scite_host_destroy(raw_host);
                msg
            } else {
                String::new()
            };
            drop(Box::from_raw(ctx_ptr));
            return status_to_result(decode_status(create_status), &err);
        }

        let win = ScitePlatformWindow {
            kind: ScitePlatformKind::Macos as i32,
            handle: ScitePlatformHandle {
                macos: SciteMacosWindow {
                    ns_window,
                    wk_webview,
                },
            },
        };
        let attach_status = ffi::scite_host_attach(raw_host, &win);
        if attach_status != SciteStatus::Ok as i32 {
            let msg = read_last_error(raw_host);
            let _ = ffi::scite_host_detach(raw_host);
            ffi::scite_host_destroy(raw_host);
            drop(Box::from_raw(ctx_ptr));
            return status_to_result(decode_status(attach_status), &msg);
        }

        if let Ok(mut guard) = self.host.lock() {
            if guard.is_some() {
                let _ = ffi::scite_host_detach(raw_host);
                ffi::scite_host_destroy(raw_host);
                drop(Box::from_raw(ctx_ptr));
                return Err("native editor host is already attached".to_string());
            }
            *guard = Some(StoredHost {
                raw: raw_host,
                event_ctx: ctx_ptr,
            });
        } else {
            let _ = ffi::scite_host_detach(raw_host);
            ffi::scite_host_destroy(raw_host);
            drop(Box::from_raw(ctx_ptr));
            return Err("host mutex poisoned".to_string());
        }

        Ok(())
    }

    pub fn with_host<F, R>(&self, app: &AppHandle, f: F) -> Result<R, String>
    where
        F: FnOnce(*mut SciteHost) -> Result<R, String> + Send + 'static,
        R: Send + 'static,
    {
        if is_main_thread() {
            return self.invoke_raw_on_main(f);
        }
        let manager = self.clone();
        let (tx, rx) = mpsc::sync_channel(1);
        app.run_on_main_thread(move || {
            let _ = tx.send(manager.invoke_raw_on_main(f));
        })
        .map_err(|e| format!("failed to dispatch to main thread: {e}"))?;
        rx.recv()
            .map_err(|_| "main thread dispatch dropped before replying".to_string())?
    }

    fn invoke_raw_on_main<F, R>(&self, f: F) -> Result<R, String>
    where
        F: FnOnce(*mut SciteHost) -> Result<R, String>,
    {
        let raw = {
            let guard = self
                .host
                .lock()
                .map_err(|_| "host mutex poisoned".to_string())?;
            guard
                .as_ref()
                .map(|stored| stored.raw)
                .ok_or_else(|| "native editor host is not attached".to_string())?
        };
        f(raw)
    }

    pub fn read_property(&self, app: &AppHandle, key: &str) -> Result<String, String> {
        let c_key =
            CString::new(key).map_err(|_| "property key contains interior NUL byte".to_string())?;
        self.with_host(app, move |raw| unsafe {
            let mut needed: usize = 0;
            let probe = ffi::scite_host_get_property(
                raw,
                c_key.as_ptr(),
                std::ptr::null_mut(),
                0,
                &mut needed,
            );
            call_checked(raw, probe)?;
            if needed == 0 {
                return Ok(String::new());
            }
            if needed > MAX_PROPERTY_VALUE_BYTES {
                return Err(format!(
                    "property value exceeds {MAX_PROPERTY_VALUE_BYTES}-byte limit ({needed} bytes)"
                ));
            }
            let mut buf = vec![0u8; needed];
            let status = ffi::scite_host_get_property(
                raw,
                c_key.as_ptr(),
                buf.as_mut_ptr() as *mut std::ffi::c_char,
                buf.len(),
                &mut needed,
            );
            call_checked(raw, status)?;
            if let Some(nul) = buf.iter().position(|&b| b == 0) {
                buf.truncate(nul);
            }
            Ok(String::from_utf8_lossy(&buf).into_owned())
        })
    }

    pub fn toggle_output(&self, app: &AppHandle) -> Result<bool, String> {
        self.with_host(app, |raw| unsafe {
            call_checked(
                raw,
                ffi::scite_host_execute_command_id(raw, crate::menu::IDM_TOGGLEOUTPUT),
            )
        })?;
        Ok(self.snapshot().chrome.show_output)
    }

    pub fn toggle_split_vertical(&self, app: &AppHandle) -> Result<bool, String> {
        self.with_host(app, |raw| unsafe {
            call_checked(
                raw,
                ffi::scite_host_execute_command_id(raw, crate::menu::IDM_SPLITVERTICAL),
            )
        })?;
        Ok(self.snapshot().chrome.output_split_vertical)
    }

    pub fn get_ui_prefs(&self, app: &AppHandle) -> Result<UiPrefs, String> {
        self.with_host(app, |raw| unsafe {
            let mut prefs = ffi::SciteUiPrefs::default();
            call_checked(raw, ffi::scite_host_get_ui_prefs(raw, &mut prefs))?;
            Ok(UiPrefs::from(prefs))
        })
    }

    pub fn set_indentation(
        &self,
        app: &AppHandle,
        tab_width: i32,
        indent_size: i32,
        use_tabs: bool,
    ) -> Result<UiPrefs, String> {
        if !(1..=64).contains(&tab_width) || !(1..=64).contains(&indent_size) {
            return Err("tab width and indent size must be between 1 and 64".to_string());
        }
        let prefs = self.with_host(app, move |raw| unsafe {
            call_checked(
                raw,
                ffi::scite_host_set_indentation(raw, tab_width, indent_size, use_tabs),
            )?;
            let mut out = ffi::SciteUiPrefs::default();
            call_checked(raw, ffi::scite_host_get_ui_prefs(raw, &mut out))?;
            Ok(UiPrefs::from(out))
        })?;
        let _ = app.emit("scite-ui-prefs-changed", &prefs);
        Ok(prefs)
    }

    pub fn set_output_size(
        &self,
        app: &AppHandle,
        vertical_split: bool,
        size_px: i32,
    ) -> Result<(), String> {
        if !(40..=65536).contains(&size_px) {
            return Err("output size must be between 40 and 65536".to_string());
        }
        self.with_host(app, move |raw| unsafe {
            call_checked(
                raw,
                ffi::scite_host_set_output_size(raw, vertical_split, size_px),
            )
        })
    }

    /// Detach views (removing KVO/notification observers) and destroy `SciteHost`.
    /// Idempotent and safe to call on window close or app exit.
    pub fn detach_and_destroy(&self, app: &AppHandle) {
        let manager = self.clone();
        if is_main_thread() {
            manager.detach_and_destroy_inner();
        } else {
            let (tx, rx) = mpsc::sync_channel(1);
            if app
                .run_on_main_thread(move || {
                    manager.detach_and_destroy_inner();
                    let _ = tx.send(());
                })
                .is_ok()
            {
                let _ = rx.recv_timeout(Duration::from_secs(5));
            }
        }
    }

    fn detach_and_destroy_inner(&self) {
        let stored = self.host.lock().ok().and_then(|mut g| g.take());
        if let Some(s) = stored {
            unsafe {
                let _ = ffi::scite_host_detach(s.raw);
                ffi::scite_host_destroy(s.raw);
                if !s.event_ctx.is_null() {
                    drop(Box::from_raw(s.event_ctx));
                }
            }
            if let Ok(mut snap) = self.snapshot.lock() {
                snap.attached = false;
            }
        }
    }
}

fn decode_status(raw: i32) -> SciteStatus {
    SciteStatus::try_from(raw).unwrap_or(SciteStatus::ErrInternal)
}

pub unsafe fn read_last_error(raw: *const SciteHost) -> String {
    let ptr = ffi::scite_host_last_error(raw);
    if ptr.is_null() {
        String::new()
    } else {
        CStr::from_ptr(ptr).to_string_lossy().into_owned()
    }
}

pub unsafe fn call_checked(raw: *mut SciteHost, raw_status: i32) -> Result<(), String> {
    let status = decode_status(raw_status);
    if status == SciteStatus::Ok {
        Ok(())
    } else {
        let msg = read_last_error(raw);
        status_to_result(status, &msg)
    }
}

pub unsafe fn set_pane_rect_raw(
    raw: *mut SciteHost,
    pane: ScitePane,
    rect: SciteRect,
    visible: bool,
) -> Result<(), String> {
    call_checked(
        raw,
        ffi::scite_host_set_pane_rect(raw, pane as i32, &rect, visible),
    )
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn maps_every_scite_status_cleanly() {
        assert_eq!(status_to_result(SciteStatus::Ok, ""), Ok(()));
        assert!(status_to_result(SciteStatus::ErrWrongThread, "")
            .unwrap_err()
            .contains("main thread"));
        assert!(status_to_result(SciteStatus::ErrInvalidArg, "bad path")
            .unwrap_err()
            .contains("bad path"));
        assert!(status_to_result(SciteStatus::ErrIo, "ENOENT")
            .unwrap_err()
            .contains("ENOENT"));
        assert!(status_to_result(SciteStatus::ErrUnsupported, "")
            .unwrap_err()
            .contains("unsupported"));
        assert!(status_to_result(SciteStatus::ErrInternal, "boom")
            .unwrap_err()
            .contains("boom"));
        assert!(status_to_result(SciteStatus::ErrAbiMismatch, "")
            .unwrap_err()
            .contains("ABI"));
    }
}
