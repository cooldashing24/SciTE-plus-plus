//! Safe main-thread-enforced Rust wrapper around the opaque `SciteHost*` C ABI.

use crate::events::{copy_scite_event, HostSnapshot, OwnedSciteEvent};
use crate::ffi::{
    self, SciteEvent, SciteHost, SciteHostConfig, SciteMacosWindow, ScitePane,
    ScitePlatformHandle, ScitePlatformKind, ScitePlatformWindow, SciteRect, SciteStatus,
    SCITE_HOST_ABI_VERSION,
};
use std::ffi::{c_void, CStr, CString};
use std::mem::size_of;
use std::sync::{mpsc, Arc, Mutex};
use tauri::{AppHandle, Emitter};

#[cfg(target_os = "macos")]
extern "C" {
    fn pthread_main_np() -> std::ffi::c_int;
}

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
}

fn emit_owned_event(app: &AppHandle, event: &OwnedSciteEvent) {
    match event {
        OwnedSciteEvent::TabListChanged(p) => {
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
            let _ = app.emit("scite-chrome-visibility", p);
        }
        OwnedSciteEvent::MenuStateChanged(p) => {
            let _ = app.emit("scite-menu-state", p);
        }
        OwnedSciteEvent::OpenChildDialog(id) => {
            let _ = app.emit("scite-open-dialog", *id);
        }
        OwnedSciteEvent::JobStateChanged(p) => {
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
        if create_status != SciteStatus::Ok || raw_host.is_null() {
            let err = if !raw_host.is_null() {
                let msg = read_last_error(raw_host);
                ffi::scite_host_destroy(raw_host);
                msg
            } else {
                String::new()
            };
            drop(Box::from_raw(ctx_ptr));
            return status_to_result(create_status, &err);
        }

        let win = ScitePlatformWindow {
            kind: ScitePlatformKind::Macos,
            handle: ScitePlatformHandle {
                macos: SciteMacosWindow {
                    ns_window,
                    wk_webview,
                },
            },
        };
        let attach_status = ffi::scite_host_attach(raw_host, &win);
        if attach_status != SciteStatus::Ok {
            let msg = read_last_error(raw_host);
            ffi::scite_host_detach(raw_host);
            ffi::scite_host_destroy(raw_host);
            drop(Box::from_raw(ctx_ptr));
            return status_to_result(attach_status, &msg);
        }

        if let Ok(mut guard) = self.host.lock() {
            if guard.is_some() {
                ffi::scite_host_detach(raw_host);
                ffi::scite_host_destroy(raw_host);
                drop(Box::from_raw(ctx_ptr));
                return Err("native editor host is already attached".to_string());
            }
            *guard = Some(StoredHost {
                raw: raw_host,
                event_ctx: ctx_ptr,
            });
        } else {
            ffi::scite_host_detach(raw_host);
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

    pub fn toggle_output(&self, app: &AppHandle) -> Result<bool, String> {
        let show = {
            let mut snap = self
                .snapshot
                .lock()
                .map_err(|_| "snapshot mutex poisoned".to_string())?;
            snap.chrome.show_output = !snap.chrome.show_output;
            snap.chrome.show_output
        };
        let chrome = self.snapshot().chrome;
        let _ = app.emit("scite-chrome-visibility", &chrome);
        if !show {
            let _ = self.with_host(app, |raw| {
                unsafe {
                    call_checked(raw, ffi::scite_host_focus_pane(raw, ScitePane::Editor))
                }
            });
        }
        Ok(show)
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
                let _ = rx.recv();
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

pub unsafe fn read_last_error(raw: *const SciteHost) -> String {
    let ptr = ffi::scite_host_last_error(raw);
    if ptr.is_null() {
        String::new()
    } else {
        CStr::from_ptr(ptr).to_string_lossy().into_owned()
    }
}

pub unsafe fn call_checked(raw: *mut SciteHost, status: SciteStatus) -> Result<(), String> {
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
    call_checked(raw, ffi::scite_host_set_pane_rect(raw, pane, &rect, visible))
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
