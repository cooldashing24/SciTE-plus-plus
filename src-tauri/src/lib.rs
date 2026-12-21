mod events;
mod ffi;
mod host;
mod layout;

use crate::events::HostSnapshot;
use crate::host::{call_checked, set_pane_rect_raw, HostManager};
use crate::layout::{build_scite_rect, parse_pane, PaneRect};
use std::ffi::CString;
use std::time::Instant;
use tauri::menu::{Menu, MenuItem, PredefinedMenuItem, Submenu};
use tauri::{AppHandle, Emitter, Manager, RunEvent, State, WindowEvent};

#[tauri::command]
async fn new_buffer(app: AppHandle, host: State<'_, HostManager>) -> Result<(), String> {
    host.with_host(&app, |raw| unsafe {
        call_checked(raw, ffi::scite_host_new_buffer(raw))
    })
}

#[tauri::command]
async fn open_dialog(app: AppHandle, host: State<'_, HostManager>) -> Result<(), String> {
    host.with_host(&app, |raw| unsafe {
        call_checked(raw, ffi::scite_host_open_dialog(raw))
    })
}

#[tauri::command]
async fn open_path(
    path: String,
    app: AppHandle,
    host: State<'_, HostManager>,
) -> Result<(), String> {
    let c_path = CString::new(path).map_err(|_| "path contains interior NUL byte".to_string())?;
    host.with_host(&app, move |raw| unsafe {
        call_checked(raw, ffi::scite_host_open_path(raw, c_path.as_ptr()))
    })
}

#[tauri::command]
async fn save(app: AppHandle, host: State<'_, HostManager>) -> Result<(), String> {
    host.with_host(&app, |raw| unsafe {
        call_checked(raw, ffi::scite_host_save(raw))
    })
}

#[tauri::command]
async fn save_dialog(app: AppHandle, host: State<'_, HostManager>) -> Result<(), String> {
    host.with_host(&app, |raw| unsafe {
        call_checked(raw, ffi::scite_host_save_dialog(raw))
    })
}

#[tauri::command]
async fn save_as_path(
    path: String,
    app: AppHandle,
    host: State<'_, HostManager>,
) -> Result<(), String> {
    let c_path = CString::new(path).map_err(|_| "path contains interior NUL byte".to_string())?;
    host.with_host(&app, move |raw| unsafe {
        call_checked(raw, ffi::scite_host_save_as_path(raw, c_path.as_ptr()))
    })
}

#[tauri::command]
async fn close_buffer(
    index: i32,
    app: AppHandle,
    host: State<'_, HostManager>,
) -> Result<(), String> {
    host.with_host(&app, move |raw| unsafe {
        call_checked(raw, ffi::scite_host_close_buffer(raw, index))
    })
}

#[tauri::command]
async fn activate_buffer(
    index: i32,
    app: AppHandle,
    host: State<'_, HostManager>,
) -> Result<(), String> {
    host.with_host(&app, move |raw| unsafe {
        call_checked(raw, ffi::scite_host_activate_buffer(raw, index))
    })
}

#[tauri::command]
async fn set_language(
    name: String,
    app: AppHandle,
    host: State<'_, HostManager>,
) -> Result<(), String> {
    let c_name =
        CString::new(name).map_err(|_| "language name contains interior NUL byte".to_string())?;
    host.with_host(&app, move |raw| unsafe {
        call_checked(raw, ffi::scite_host_set_language(raw, c_name.as_ptr()))
    })
}

#[tauri::command]
async fn set_pane_rect(
    pane: String,
    rect: PaneRect,
    visible: bool,
    app: AppHandle,
    host: State<'_, HostManager>,
) -> Result<(), String> {
    let parsed_pane = parse_pane(&pane)?;
    let scite_rect = build_scite_rect(
        rect.x,
        rect.y,
        rect.width,
        rect.height,
        rect.viewport_w,
        rect.viewport_h,
    )?;
    host.with_host(&app, move |raw| unsafe {
        set_pane_rect_raw(raw, parsed_pane, scite_rect, visible)
    })
}

#[tauri::command]
async fn focus_pane(
    pane: String,
    app: AppHandle,
    host: State<'_, HostManager>,
) -> Result<(), String> {
    let parsed_pane = parse_pane(&pane)?;
    host.with_host(&app, move |raw| unsafe {
        call_checked(raw, ffi::scite_host_focus_pane(raw, parsed_pane))
    })
}

#[tauri::command]
async fn toggle_output(app: AppHandle, host: State<'_, HostManager>) -> Result<bool, String> {
    host.toggle_output(&app)
}

#[tauri::command]
fn get_host_state(host: State<'_, HostManager>) -> HostSnapshot {
    host.snapshot()
}

fn resolve_default_home_override(app: &AppHandle) -> Option<String> {
    // Honor explicit $SciTE_HOME by passing NULL to scite_host_create.
    if let Some(val) = std::env::var_os("SciTE_HOME") {
        if !val.is_empty() {
            return None;
        }
    }
    let res_dir = app.path().resource_dir().ok()?;
    let props_dir = res_dir.join("properties");
    if props_dir.join("SciTEGlobal.properties").is_file() {
        props_dir.to_str().map(|s| s.to_string())
    } else {
        None
    }
}

fn build_app_menu(app: &AppHandle) -> tauri::Result<Menu<tauri::Wry>> {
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
            &PredefinedMenuItem::quit(app, None)?,
        ],
    )?;

    let new_item = MenuItem::with_id(app, "new", "New", true, Some("CmdOrCtrl+N"))?;
    let open_item = MenuItem::with_id(app, "open", "Open…", true, Some("CmdOrCtrl+O"))?;
    let save_item = MenuItem::with_id(app, "save", "Save", true, Some("CmdOrCtrl+S"))?;
    let save_as_item =
        MenuItem::with_id(app, "save_as", "Save As…", true, Some("CmdOrCtrl+Shift+S"))?;

    let file_menu = Submenu::with_items(
        app,
        "File",
        true,
        &[&new_item, &open_item, &save_item, &save_as_item],
    )?;

    // nil-targeted responder chain via muda::PredefinedMenuItem so Cmd+C/V/X/A/Z
    // work identically in both native Scintilla panes and focused React inputs.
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

    let toggle_output_item =
        MenuItem::with_id(app, "toggle_output", "Toggle Output Pane", true, Some("F8"))?;
    let view_menu = Submenu::with_items(app, "View", true, &[&toggle_output_item])?;

    Menu::with_items(app, &[&app_menu, &file_menu, &edit_menu, &view_menu])
}

pub fn run() {
    let process_start = Instant::now();
    let host_manager = HostManager::new();

    let app = tauri::Builder::default()
        .manage(host_manager.clone())
        .setup(move |app| {
            let menu = build_app_menu(app.handle())?;
            app.set_menu(menu)?;

            app.on_menu_event(|app, event| {
                let host = app.state::<HostManager>();
                let result = match event.id().as_ref() {
                    "new" => host.with_host(app, |raw| unsafe {
                        call_checked(raw, ffi::scite_host_new_buffer(raw))
                    }),
                    "open" => host.with_host(app, |raw| unsafe {
                        call_checked(raw, ffi::scite_host_open_dialog(raw))
                    }),
                    "save" => {
                        let has_path = host
                            .snapshot()
                            .active_buffer
                            .as_ref()
                            .map(|b| !b.file_path.is_empty())
                            .unwrap_or(false);
                        host.with_host(app, move |raw| unsafe {
                            if has_path {
                                call_checked(raw, ffi::scite_host_save(raw))
                            } else {
                                call_checked(raw, ffi::scite_host_save_dialog(raw))
                            }
                        })
                    }
                    "save_as" => host.with_host(app, |raw| unsafe {
                        call_checked(raw, ffi::scite_host_save_dialog(raw))
                    }),
                    "toggle_output" => host.toggle_output(app).map(|_| ()),
                    _ => Ok(()),
                };
                if let Err(err) = result {
                    let _ = app.emit(
                        "scite-error",
                        events::HostError {
                            code: -1,
                            message: err,
                        },
                    );
                }
            });

            let window = app.get_webview_window("main").expect("main window missing");
            let app_handle = app.handle().clone();
            let manager = host_manager.clone();
            let default_home = resolve_default_home_override(&app_handle);

            window.with_webview(move |webview| {
                #[cfg(target_os = "macos")]
                {
                    let res = unsafe {
                        manager.create_and_attach_macos(
                            app_handle.clone(),
                            webview.ns_window(),
                            webview.inner(),
                            default_home.as_deref(),
                        )
                    };
                    match res {
                        Ok(()) => {
                            let elapsed_ms = process_start.elapsed().as_secs_f64() * 1000.0;
                            manager.set_startup_ms(elapsed_ms);
                            println!(
                                "[scite++] host_attach=ok startup_to_attach={:.2}ms pid={}",
                                elapsed_ms,
                                std::process::id()
                            );
                            let _ = app_handle.emit("host-ready", elapsed_ms);
                        }
                        Err(err) => {
                            eprintln!("[scite++] ERROR: host_attach failed: {err}");
                            let _ = app_handle.emit(
                                "scite-error",
                                events::HostError {
                                    code: -1,
                                    message: err,
                                },
                            );
                        }
                    }
                }
            })?;

            Ok(())
        })
        .invoke_handler(tauri::generate_handler![
            new_buffer,
            open_dialog,
            open_path,
            save,
            save_dialog,
            save_as_path,
            close_buffer,
            activate_buffer,
            set_language,
            set_pane_rect,
            focus_pane,
            toggle_output,
            get_host_state,
        ])
        .build(tauri::generate_context!())
        .expect("error building SciTE++");

    app.run(|app_handle, event| match event {
        RunEvent::WindowEvent {
            event: WindowEvent::Destroyed,
            ..
        }
        | RunEvent::Exit => {
            app_handle.state::<HostManager>().detach_and_destroy(app_handle);
        }
        _ => {}
    });
}

#[cfg(test)]
mod tests {
    const FORBIDDEN_IPC_TOKENS: &[&str] = &[
        "scite_host_send_message",
        "send_message",
        "SCN_CHARADDED",
        "char_added",
        "keystroke",
        "document_text",
        "buffer_text",
        "get_text",
        "set_text",
    ];

    #[test]
    fn ipc_handler_allowlist_forbids_keystroke_and_buffer_commands() {
        let src = include_str!("lib.rs");
        let start = src
            .find("tauri::generate_handler![")
            .expect("generate_handler! macro not found");
        let end = src[start..]
            .find(']')
            .map(|offset| start + offset)
            .expect("closing bracket for generate_handler! not found");
        let handler_block = &src[start..=end];

        for forbidden in FORBIDDEN_IPC_TOKENS {
            assert!(
                !handler_block.contains(forbidden),
                "forbidden IPC token '{forbidden}' found inside generate_handler!: {handler_block}"
            );
        }

        // Verify raw FFI send_message is not declared/called anywhere in ffi.rs
        // (ignoring comments and allowing arbitrary whitespace before '(').
        for (line_no, line) in include_str!("ffi.rs").lines().enumerate() {
            let trimmed = line.trim_start();
            if trimmed.starts_with("//") {
                continue;
            }
            if let Some(pos) = trimmed.find("scite_host_send_message") {
                let after = trimmed[pos + "scite_host_send_message".len()..].trim_start();
                assert!(
                    !after.starts_with('('),
                    "forbidden scite_host_send_message call/decl at ffi.rs:{}",
                    line_no + 1
                );
            }
        }
    }
}
