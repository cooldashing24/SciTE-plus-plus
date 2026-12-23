mod events;
mod ffi;
mod host;
mod layout;
mod menu;

use crate::events::HostSnapshot;
use crate::host::{call_checked, open_tabsize_window, set_pane_rect_raw, HostManager, UiPrefs};
use crate::layout::{build_scite_rect, parse_pane, PaneRect};
use crate::menu::{LanguageEntry, MenuRegistry};
use std::ffi::CString;
use std::time::Instant;
use tauri::{AppHandle, Emitter, Manager, RunEvent, State, WindowEvent};

fn is_valid_language_name(name: &str) -> bool {
    !name.is_empty()
        && name.len() <= 64
        && name
            .bytes()
            .all(|b| b.is_ascii_alphanumeric() || matches!(b, b'.' | b'_' | b'+' | b'-'))
}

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
        call_checked(raw, ffi::scite_host_execute_command_id(raw, menu::IDM_SAVE))
    })
}

#[tauri::command]
async fn save_dialog(app: AppHandle, host: State<'_, HostManager>) -> Result<(), String> {
    host.with_host(&app, |raw| unsafe {
        call_checked(raw, ffi::scite_host_save_dialog(raw))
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
    if !is_valid_language_name(&name) {
        return Err("language name must be 1..64 ASCII chars matching [A-Za-z0-9._+-]".to_string());
    }
    let c_name =
        CString::new(name).map_err(|_| "language name contains interior NUL byte".to_string())?;
    host.with_host(&app, move |raw| unsafe {
        call_checked(raw, ffi::scite_host_set_language(raw, c_name.as_ptr()))
    })
}

#[tauri::command]
async fn get_languages(
    app: AppHandle,
    host: State<'_, HostManager>,
) -> Result<Vec<LanguageEntry>, String> {
    menu::load_languages(&app, &host)
}

#[tauri::command]
async fn compile_and_run(app: AppHandle, host: State<'_, HostManager>) -> Result<(), String> {
    host.with_host(&app, |raw| unsafe {
        call_checked(raw, ffi::scite_host_compile_and_run(raw))
    })
}

#[tauri::command]
async fn run_tool_index(
    index: i32,
    app: AppHandle,
    host: State<'_, HostManager>,
) -> Result<(), String> {
    if !(0..=99).contains(&index) {
        return Err("tool index must be between 0 and 99".to_string());
    }
    host.with_host(&app, move |raw| unsafe {
        call_checked(raw, ffi::scite_host_run_tool_index(raw, index))
    })
}

#[tauri::command]
async fn stop_execute(app: AppHandle, host: State<'_, HostManager>) -> Result<(), String> {
    host.with_host(&app, |raw| unsafe {
        call_checked(raw, ffi::scite_host_stop_execute(raw))
    })
}

#[derive(Debug, Clone, serde::Deserialize)]
#[serde(rename_all = "camelCase")]
struct FindInFilesRequest {
    find_text: String,
    directory: String,
    #[serde(default)]
    file_filter: String,
    #[serde(default)]
    match_case: bool,
    #[serde(default)]
    whole_word: bool,
    #[serde(default = "default_true")]
    recurse_subdirs: bool,
}

fn default_true() -> bool {
    true
}

#[tauri::command]
async fn find_in_files(
    params: FindInFilesRequest,
    app: AppHandle,
    host: State<'_, HostManager>,
) -> Result<(), String> {
    if params.find_text.is_empty() {
        return Err("findText must not be empty".to_string());
    }
    if params.directory.is_empty() {
        return Err("directory must not be empty".to_string());
    }
    let c_find = CString::new(params.find_text)
        .map_err(|_| "findText contains interior NUL byte".to_string())?;
    let c_dir = CString::new(params.directory)
        .map_err(|_| "directory contains interior NUL byte".to_string())?;
    let c_filter = CString::new(params.file_filter)
        .map_err(|_| "fileFilter contains interior NUL byte".to_string())?;
    let match_case = params.match_case;
    let whole_word = params.whole_word;
    let recurse_subdirs = params.recurse_subdirs;
    host.with_host(&app, move |raw| unsafe {
        let native_params = ffi::SciteFindInFilesParams {
            find_text: c_find.as_ptr(),
            directory: c_dir.as_ptr(),
            file_filter: c_filter.as_ptr(),
            match_case,
            whole_word,
            recurse_subdirs,
        };
        call_checked(raw, ffi::scite_host_find_in_files(raw, &native_params))
    })
}

#[tauri::command]
async fn goto_line(
    line: i64,
    app: AppHandle,
    host: State<'_, HostManager>,
) -> Result<(), String> {
    if line < 1 {
        return Err("line must be >= 1".to_string());
    }
    host.with_host(&app, move |raw| unsafe {
        call_checked(raw, ffi::scite_host_goto_line(raw, line))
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
        call_checked(raw, ffi::scite_host_focus_pane(raw, parsed_pane as i32))
    })
}

#[tauri::command]
async fn toggle_output(app: AppHandle, host: State<'_, HostManager>) -> Result<bool, String> {
    host.toggle_output(&app)
}

#[tauri::command]
async fn toggle_split_vertical(
    app: AppHandle,
    host: State<'_, HostManager>,
) -> Result<bool, String> {
    host.toggle_split_vertical(&app)
}

#[tauri::command]
async fn get_ui_prefs(app: AppHandle, host: State<'_, HostManager>) -> Result<UiPrefs, String> {
    host.get_ui_prefs(&app)
}

#[tauri::command]
async fn set_indentation(
    tab_width: i32,
    indent_size: i32,
    use_tabs: bool,
    app: AppHandle,
    host: State<'_, HostManager>,
) -> Result<UiPrefs, String> {
    host.set_indentation(&app, tab_width, indent_size, use_tabs)
}

#[tauri::command]
async fn set_output_size(
    vertical_split: bool,
    size_px: i32,
    app: AppHandle,
    host: State<'_, HostManager>,
) -> Result<(), String> {
    host.set_output_size(&app, vertical_split, size_px)
}

#[tauri::command]
async fn open_tabsize_dialog(app: AppHandle) -> Result<(), String> {
    open_tabsize_window(&app)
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

pub fn run() {
    let process_start = Instant::now();
    let host_manager = HostManager::new();
    let menu_registry = MenuRegistry::new();

    let app = tauri::Builder::default()
        .manage(host_manager.clone())
        .manage(menu_registry.clone())
        .setup(move |app| {
            let app_menu = menu::build_app_menu(app.handle(), &menu_registry)?;
            app.set_menu(app_menu)?;

            app.on_menu_event(|app, event| {
                menu::handle_menu_event(app, event.id().as_ref());
            });

            let window = app.get_webview_window("main").expect("main window missing");
            let app_handle = app.handle().clone();
            crate::host::restore_window_state(&app_handle);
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
                            menu::populate_dynamic_menus(&app_handle, &manager);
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
            activate_buffer,
            close_buffer,
            compile_and_run,
            find_in_files,
            focus_pane,
            get_host_state,
            get_languages,
            get_ui_prefs,
            goto_line,
            new_buffer,
            open_dialog,
            open_path,
            open_tabsize_dialog,
            run_tool_index,
            save,
            save_dialog,
            set_indentation,
            set_language,
            set_output_size,
            set_pane_rect,
            stop_execute,
            toggle_output,
            toggle_split_vertical,
        ])
        .build(tauri::generate_context!())
        .expect("error building SciTE++");

    app.run(|app_handle, event| match event {
        RunEvent::WindowEvent {
            event: WindowEvent::CloseRequested { api, .. },
            ..
        } => {
            let host = app_handle.state::<HostManager>();
            match menu::confirm_can_quit(app_handle, &host) {
                Ok(true) => {
                    crate::host::save_window_state(app_handle);
                }
                Ok(false) => {
                    api.prevent_close();
                }
                Err(err) => {
                    api.prevent_close();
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
        RunEvent::WindowEvent {
            event: WindowEvent::Destroyed,
            ..
        }
        | RunEvent::Exit => {
            crate::host::save_window_state(app_handle);
            app_handle.state::<HostManager>().detach_and_destroy(app_handle);
        }
        _ => {}
    });
}

#[cfg(test)]
mod tests {
    // Positive IPC allowlist:
    // - `scite_host_set_parameters` is intentionally NOT exposed to the WebView
    //   to prevent raw property injection into `command.*` or
    //   `ext.lua.startup.script`.
    // - `export_as`, `save_copy`, and `request_quit` remain scoped to native
    //   menu / window-lifecycle handlers rather than arbitrary WebView IPC.
    const ALLOWED_IPC_COMMANDS: &[&str] = &[
        "activate_buffer",
        "close_buffer",
        "compile_and_run",
        "find_in_files",
        "focus_pane",
        "get_host_state",
        "get_languages",
        "get_ui_prefs",
        "goto_line",
        "new_buffer",
        "open_dialog",
        "open_path",
        "open_tabsize_dialog",
        "run_tool_index",
        "save",
        "save_dialog",
        "set_indentation",
        "set_language",
        "set_output_size",
        "set_pane_rect",
        "stop_execute",
        "toggle_output",
        "toggle_split_vertical",
    ];

    fn extract_handler_commands(src: &str) -> Vec<&str> {
        let start = src
            .find("tauri::generate_handler![")
            .expect("generate_handler! macro not found");
        let body_start = start + "tauri::generate_handler![".len();
        let end = src[body_start..]
            .find(']')
            .map(|offset| body_start + offset)
            .expect("closing bracket for generate_handler! not found");
        let mut cmds: Vec<&str> = src[body_start..end]
            .split(',')
            .map(str::trim)
            .filter(|s| !s.is_empty())
            .collect();
        cmds.sort_unstable();
        cmds
    }

    #[test]
    fn ipc_handler_matches_exact_positive_allowlist() {
        let actual = extract_handler_commands(include_str!("lib.rs"));
        assert_eq!(
            actual, ALLOWED_IPC_COMMANDS,
            "generate_handler![] commands drifted from positive security allowlist"
        );
    }

    #[test]
    fn ffi_forbids_link_name_and_send_message() {
        for (line_no, line) in include_str!("ffi.rs").lines().enumerate() {
            let trimmed = line.trim_start();
            if trimmed.starts_with("//") {
                continue;
            }
            assert!(
                !trimmed.contains("#[link_name"),
                "forbidden #[link_name at ffi.rs:{}",
                line_no + 1
            );
            assert!(
                !trimmed.contains("scite_host_send_message"),
                "forbidden scite_host_send_message token at ffi.rs:{}",
                line_no + 1
            );
        }
    }
}
