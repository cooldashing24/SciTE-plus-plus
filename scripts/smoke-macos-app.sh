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

echo "==> Running static IPC invariant check (zero keystroke / buffer IPC)"
if grep -rnE 'scite_host_send_message|SCN_CHARADDED|keystroke|document_text|buffer_text' "$REPO_ROOT/src"; then
  echo "FAIL: forbidden keystroke/buffer IPC token found in src/" >&2
  exit 1
fi
if grep -rnE 'scite_host_send_message[[:space:]]*\(' "$REPO_ROOT/src-tauri/src" | grep -vE ':[[:space:]]*//|assert!|include_str!'; then
  echo "FAIL: scite_host_send_message declared/called in src-tauri/src/" >&2
  exit 1
fi
echo "    IPC invariant check passed"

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
