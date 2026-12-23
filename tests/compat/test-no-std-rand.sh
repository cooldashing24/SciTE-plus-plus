#!/bin/sh
set -eu

# Deterministic guardrail: ban unseeded std::rand() / rand() in tests/compat/
# and native/common/ (use getpid() + atomic counter for temp directories).

REPO_ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/../.." && pwd)

python3 - "$REPO_ROOT" <<'PY'
import pathlib
import re
import sys

root = pathlib.Path(sys.argv[1])
targets = [root / "tests/compat", root / "native/common"]
exts = {".h", ".hpp", ".c", ".cpp", ".cc", ".cxx", ".mm"}
token_re = re.compile(
    r'("(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\')|(/\*[\s\S]*?\*/|//[^\n]*)'
)
rand_re = re.compile(r"\b(?:std::)?rand\s*\(")

def strip_comments(text: str) -> str:
    def repl(match: re.Match) -> str:
        if match.group(1) is not None:
            return match.group(1)
        return re.sub(r"[^\n]", " ", match.group(2))
    return token_re.sub(repl, text)

violations = []
checked = 0
for base in targets:
    for path in sorted(base.rglob("*")):
        if not path.is_file() or path.suffix not in exts:
            continue
        checked += 1
        cleaned = strip_comments(path.read_text(encoding="utf-8"))
        for lineno, line in enumerate(cleaned.splitlines(), start=1):
            if rand_re.search(line):
                violations.append(f"{path.relative_to(root)}:{lineno}: {line.strip()}")

if violations:
    print("FAIL: unseeded rand() found (use getpid() + atomic counter):", file=sys.stderr)
    for v in violations:
        print(f"  {v}", file=sys.stderr)
    sys.exit(1)

print(f"PASS: test-no-std-rand.sh ({checked} files checked)")
PY
