#!/bin/sh
set -eu

REPO_ROOT="$(CDPATH= cd -- "$(dirname "$0")/.." && pwd)"
APP_BUNDLE="${1:-$REPO_ROOT/src-tauri/target/debug/bundle/macos/SciTE++.app}"

if [ ! -d "$APP_BUNDLE" ]; then
  echo "FAIL: .app bundle not found at $APP_BUNDLE" >&2
  exit 1
fi

PLIST="$APP_BUNDLE/Contents/Info.plist"
RESOURCES="$APP_BUNDLE/Contents/Resources"
EXECUTABLE="$APP_BUNDLE/Contents/MacOS/scite-plus-plus"

echo "==> Checking Info.plist metadata"
BUNDLE_ID="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleIdentifier' "$PLIST")"
BUNDLE_NAME="$(/usr/libexec/PlistBuddy -c 'Print :CFBundleName' "$PLIST")"
echo "    CFBundleIdentifier=$BUNDLE_ID"
echo "    CFBundleName=$BUNDLE_NAME"
if [ "$BUNDLE_ID" != "io.github.cooldashing24.scitepp" ]; then
  echo "FAIL: unexpected CFBundleIdentifier: $BUNDLE_ID" >&2
  exit 1
fi
if [ "$BUNDLE_NAME" != "SciTE++" ]; then
  echo "FAIL: unexpected CFBundleName: $BUNDLE_NAME" >&2
  exit 1
fi

echo "==> Checking bundled Scintilla Cocoa cursor/info-bar assets & properties"
for asset in mac_cursor_busy.tiff mac_cursor_flipped.tiff info_bar_bg.tiff; do
  if [ ! -f "$RESOURCES/$asset" ]; then
    echo "FAIL: missing required cursor/resource: $RESOURCES/$asset" >&2
    exit 1
  fi
  echo "    found: $asset"
done
if [ ! -f "$RESOURCES/properties/SciTEGlobal.properties" ]; then
  echo "FAIL: missing bundled SciTEGlobal.properties under $RESOURCES/properties/" >&2
  exit 1
fi
echo "    found: properties/SciTEGlobal.properties"

echo "==> Running static IPC allowlist & FFI invariant check"
python3 - "$REPO_ROOT" <<'PY'
import pathlib, re, sys

root = pathlib.Path(sys.argv[1])
expected_cmds = [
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
]

lib_rs = (root / "src-tauri/src/lib.rs").read_text(encoding="utf-8")
m = re.search(r"tauri::generate_handler!\[(.*?)\]", lib_rs, re.DOTALL)
if not m:
    raise SystemExit("FAIL: generate_handler![] not found in src-tauri/src/lib.rs")
actual_cmds = sorted(c.strip() for c in m.group(1).split(",") if c.strip())
if actual_cmds != expected_cmds:
    raise SystemExit(
        f"FAIL: generate_handler![] drifted from positive allowlist:\n"
        f"  expected={expected_cmds}\n  actual={actual_cmds}"
    )

ffi_rs = (root / "src-tauri/src/ffi.rs").read_text(encoding="utf-8")
for lineno, line in enumerate(ffi_rs.splitlines(), start=1):
    stripped = line.lstrip()
    if stripped.startswith("//"):
        continue
    if "#[link_name" in stripped:
        raise SystemExit(f"FAIL: forbidden #[link_name at ffi.rs:{lineno}")
    if "scite_host_send_message" in stripped:
        raise SystemExit(f"FAIL: forbidden scite_host_send_message at ffi.rs:{lineno}")

forbidden_re = re.compile(r"scite_host_send_message|SCN_CHARADDED|keystroke|document_text|buffer_text|scite_host_get_property|save_as_path")
for src_file in sorted((root / "src").rglob("*")):
    if src_file.is_file() and src_file.suffix in {".ts", ".tsx", ".js", ".jsx"}:
        text = src_file.read_text(encoding="utf-8")
        hit = forbidden_re.search(text)
        if hit:
            raise SystemExit(f"FAIL: forbidden IPC token {hit.group(0)!r} in {src_file.relative_to(root)}")
print("    IPC positive allowlist & FFI check passed")
PY

echo "==> Launching SciTE++.app smoke check"
if [ ! -x "$EXECUTABLE" ]; then
  echo "FAIL: executable not found or not executable: $EXECUTABLE" >&2
  exit 1
fi

LOG_FILE="$(mktemp -t scitepp-smoke.XXXXXX)"
cleanup() {
  if [ -n "${APP_PID:-}" ] && kill -0 "$APP_PID" 2>/dev/null; then
    kill -TERM "$APP_PID" 2>/dev/null || true
    wait "$APP_PID" 2>/dev/null || true
  fi
  rm -f "$LOG_FILE"
}
trap cleanup EXIT

"$EXECUTABLE" >"$LOG_FILE" 2>&1 &
APP_PID=$!

# Wait up to 8s for host_attach=ok log line, then let it stay alive briefly.
ATTACHED=0
for _ in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16; do
  if ! kill -0 "$APP_PID" 2>/dev/null; then
    echo "FAIL: SciTE++ exited prematurely" >&2
    cat "$LOG_FILE" >&2
    exit 1
  fi
  if grep -q 'host_attach=ok' "$LOG_FILE"; then
    ATTACHED=1
    break
  fi
  sleep 0.5
done

sleep 1.5
if ! kill -0 "$APP_PID" 2>/dev/null; then
  echo "FAIL: SciTE++ crashed after attach" >&2
  cat "$LOG_FILE" >&2
  exit 1
fi

kill -TERM "$APP_PID" 2>/dev/null || true
wait "$APP_PID" 2>/dev/null || true
APP_PID=""

echo "==> Captured stdout/stderr:"
cat "$LOG_FILE"

if [ "$ATTACHED" -ne 1 ]; then
  echo "FAIL: did not observe '[scite++] host_attach=ok' in app output" >&2
  exit 1
fi

for bad in \
  "Wait cursor is invalid" \
  "Reverse arrow cursor is invalid" \
  "Background image for info bar is invalid" \
  "ERROR: host_attach failed" \
  "panicked at"; do
  if grep -q "$bad" "$LOG_FILE"; then
    echo "FAIL: forbidden warning/error found in app output: $bad" >&2
    exit 1
  fi
done

echo "PASS: SciTE++.app smoke check succeeded"
