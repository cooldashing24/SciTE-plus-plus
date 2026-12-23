#!/bin/sh
set -eu

# Deterministic guardrail: keep Rust IPC positive allowlist in sync between
# src-tauri/src/lib.rs and scripts/smoke-macos-app.sh, and forbid raw
# scite_host_send_message / #[link_name] in src-tauri/src/ffi.rs.

REPO_ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)

python3 - "$REPO_ROOT" <<'PY'
import ast
import pathlib
import re
import sys

root = pathlib.Path(sys.argv[1])
lib_rs = (root / "src-tauri/src/lib.rs").read_text(encoding="utf-8")
smoke_sh = (root / "scripts/smoke-macos-app.sh").read_text(encoding="utf-8")
ffi_rs = (root / "src-tauri/src/ffi.rs").read_text(encoding="utf-8")

def extract_rust_list(src: str, pattern: str, label: str) -> list[str]:
    m = re.search(pattern, src, re.DOTALL)
    if not m:
        raise SystemExit(f"FAIL: {label} not found in src-tauri/src/lib.rs")
    items = [
        item.strip().strip('"')
        for item in m.group(1).split(",")
        if item.strip()
    ]
    return sorted(items)

handler_cmds = extract_rust_list(
    lib_rs, r"tauri::generate_handler!\[(.*?)\]", "generate_handler![]"
)
allowlist_cmds = extract_rust_list(
    lib_rs,
    r"ALLOWED_IPC_COMMANDS\s*:\s*&\[&str\]\s*=\s*&\[(.*?)\];",
    "ALLOWED_IPC_COMMANDS",
)

m_smoke = re.search(r"expected_cmds\s*=\s*(\[.*?\])", smoke_sh, re.DOTALL)
if not m_smoke:
    raise SystemExit("FAIL: expected_cmds not found in scripts/smoke-macos-app.sh")
smoke_cmds = sorted(ast.literal_eval(m_smoke.group(1)))

if handler_cmds != allowlist_cmds:
    raise SystemExit(
        f"FAIL: generate_handler![] != ALLOWED_IPC_COMMANDS\n"
        f"  handler={handler_cmds}\n  allowlist={allowlist_cmds}"
    )

if allowlist_cmds != smoke_cmds:
    raise SystemExit(
        f"FAIL: ALLOWED_IPC_COMMANDS != scripts/smoke-macos-app.sh expected_cmds\n"
        f"  lib.rs={allowlist_cmds}\n  smoke-macos-app.sh={smoke_cmds}"
    )

for lineno, line in enumerate(ffi_rs.splitlines(), start=1):
    stripped = line.lstrip()
    if stripped.startswith("//"):
        continue
    if "link_name" in stripped or "scite_host_send_message" in stripped:
        raise SystemExit(
            f"FAIL: forbidden FFI token in src-tauri/src/ffi.rs:{lineno}: {line.strip()}"
        )

print(f"PASS: test-ipc-allowlist.sh ({len(allowlist_cmds)} commands in sync)")
PY
