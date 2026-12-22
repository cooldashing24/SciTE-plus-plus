#!/bin/sh
set -eu

# Deterministic guardrail: native/common/ must contain zero Objective-C, AppKit,
# Win32, or GTK includes/types/syntax outside comments.

REPO_ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)
TARGET_DIR="${PLATFORM_ISOLATION_DIR:-$REPO_ROOT/native/common}"

if [ ! -d "$TARGET_DIR" ]; then
  echo "ERROR: directory not found: $TARGET_DIR" >&2
  exit 1
fi

python3 - "$TARGET_DIR" <<'PY'
import pathlib
import re
import sys

root = pathlib.Path(sys.argv[1])
exts = {".h", ".hpp", ".c", ".cpp", ".cc", ".cxx"}

# Strip C/C++ comments while preserving newlines and string literals.
token_re = re.compile(
    r'("(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\')|(/\*[\s\S]*?\*/|//[^\n]*)'
)

def strip_comments(text: str) -> str:
    def repl(match: re.Match) -> str:
        if match.group(1) is not None:
            return match.group(1)
        return re.sub(r"[^\n]", " ", match.group(2))
    return token_re.sub(repl, text)

patterns = [
    ("Objective-C #import", re.compile(r"^\s*#\s*import\b")),
    ("Apple framework include", re.compile(r'#\s*include\s*[<"](Cocoa|AppKit|Foundation|CoreGraphics|QuartzCore|CoreText)/')),
    ("Win32 include", re.compile(r'#\s*include\s*[<"](windows|winuser|commctrl|shellapi)\.h[>"]', re.IGNORECASE)),
    ("GTK/GLib include", re.compile(r'#\s*include\s*[<"](gtk/|gdk/|glib\.h)')),
    ("Objective-C declaration", re.compile(r"^\s*@(interface|implementation|protocol|autoreleasepool|try|catch)\b")),
    ("Platform view/window type", re.compile(r"\b(ScintillaView|NSWindow|NSView|NSObject|NSString|HWND|HDC|GtkWidget|GtkWindow)\b")),
]

# Note: C ABI structs store opaque void* fields named ns_window/hwnd/gtk_window;
# those snake_case field names intentionally do not match the patterns above.
violations = []
checked = 0

for path in sorted(root.rglob("*")):
    if not path.is_file() or path.suffix not in exts:
        continue
    checked += 1
    cleaned = strip_comments(path.read_text(encoding="utf-8"))
    for lineno, line in enumerate(cleaned.splitlines(), start=1):
        for label, pat in patterns:
            if pat.search(line):
                violations.append(f"{path.relative_to(root)}:{lineno}: {label}: {line.strip()}")

if checked == 0:
    print(f"ERROR: no source/header files found under {root}", file=sys.stderr)
    sys.exit(1)

if violations:
    print("FAIL: platform isolation violation(s) in native/common/:", file=sys.stderr)
    for v in violations:
        print(f"  {v}", file=sys.stderr)
    sys.exit(1)

print(f"PASS: test-platform-isolation.sh ({checked} files checked under {root.name}/)")
PY
