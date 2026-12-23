#!/usr/bin/env python3
"""Differential oracle comparator for SciTE++ Compatibility Suite goldens.

Compares two directories of normalized key=value `.golden` snapshots:
  - top-level: properties.golden, find_replace.golden, lua.golden, session.golden
  - languages/: <lang>.golden (16-language gate + plain/null baseline)

Any difference (changed value, missing key, extra key, missing file, extra file)
fails with a non-zero exit code unless explicitly allowlisted under a documented
EXC-NNN ID in docs/compatibility/exceptions.md.

Runs with Python 3 stdlib only (no GTK or third-party dependencies).
"""

from __future__ import annotations

import argparse
import pathlib
import re
import sys
import tempfile
from dataclasses import dataclass, field


EXC_DOC_RE = re.compile(r"`(EXC-\d{3,})`")
EXC_ID_RE = re.compile(r"^EXC-\d{3,}$")


@dataclass(frozen=True)
class AllowlistEntry:
    golden_id: str
    key: str
    exc_id: str
    reason: str
    line_no: int


@dataclass
class CompareSummary:
    files_compared: int = 0
    files_exact: int = 0
    files_allowlisted: int = 0
    allowlisted_diffs: list[str] = field(default_factory=list)
    unexpected_diffs: list[str] = field(default_factory=list)

    @property
    def ok(self) -> bool:
        return not self.unexpected_diffs


def load_documented_exceptions(doc_path: pathlib.Path) -> set[str]:
    if not doc_path.is_file():
        raise ValueError(f"missing exceptions doc: {doc_path}")
    text = doc_path.read_text(encoding="utf-8")
    ids = set(EXC_DOC_RE.findall(text))
    if not ids:
        raise ValueError(f"no EXC-NNN entries found in {doc_path}")
    return ids


def load_allowlist(
    allowlist_path: pathlib.Path, valid_excs: set[str]
) -> list[AllowlistEntry]:
    if not allowlist_path.is_file():
        raise ValueError(f"missing allowlist file: {allowlist_path}")
    entries: list[AllowlistEntry] = []
    for line_no, raw in enumerate(
        allowlist_path.read_text(encoding="utf-8").splitlines(), start=1
    ):
        line = raw.split("#", 1)[0].strip()
        if not line:
            continue
        parts = line.split(None, 3)
        if len(parts) < 3:
            raise ValueError(
                f"malformed allowlist line {line_no}: expected '<golden-id> <key|*> <EXC-NNN> [reason]'"
            )
        golden_id, key, exc_id = parts[0], parts[1], parts[2]
        reason = parts[3].strip() if len(parts) == 4 else ""
        if not EXC_ID_RE.match(exc_id):
            raise ValueError(
                f"allowlist line {line_no}: invalid exception ID '{exc_id}'"
            )
        if exc_id not in valid_excs:
            raise ValueError(
                f"allowlist line {line_no}: references undocumented exception {exc_id}"
            )
        entries.append(AllowlistEntry(golden_id, key, exc_id, reason, line_no))
    return entries


def parse_golden_text(text: str) -> dict[str, str]:
    snap: dict[str, str] = {}
    for raw in text.splitlines():
        line = raw.rstrip("\r")
        if not line or line.startswith("#"):
            continue
        if "=" not in line:
            continue
        key, val = line.split("=", 1)
        snap[key] = val
    return snap


def collect_golden_files(root: pathlib.Path) -> dict[str, tuple[str, pathlib.Path]]:
    """Return mapping: rel_posix_path -> (golden_id, abs_path)."""
    if not root.is_dir():
        raise ValueError(f"golden directory not found: {root}")
    found: dict[str, tuple[str, pathlib.Path]] = {}
    for path in sorted(root.rglob("*.golden")):
        if not path.is_file():
            continue
        rel = path.relative_to(root).as_posix()
        # Match lang_matrix_test.cpp convention: languages/cpp.golden -> "cpp"
        golden_id = path.stem
        found[rel] = (golden_id, path)
    return found


def find_allowlist_exc(
    allowlist: list[AllowlistEntry], golden_id: str, key: str
) -> str | None:
    for entry in allowlist:
        if entry.golden_id == golden_id and (entry.key == key or entry.key == "*"):
            return entry.exc_id
    return None


def compare_directories(
    expected_dir: pathlib.Path,
    actual_dir: pathlib.Path,
    allowlist: list[AllowlistEntry],
    expected_label: str = "expected",
    actual_label: str = "actual",
) -> CompareSummary:
    summary = CompareSummary()
    expected_files = collect_golden_files(expected_dir)
    actual_files = collect_golden_files(actual_dir)

    all_rels = sorted(set(expected_files) | set(actual_files))
    if not all_rels:
        summary.unexpected_diffs.append(
            f"no .golden files found in {expected_dir} or {actual_dir}"
        )
        return summary

    for rel in all_rels:
        summary.files_compared += 1
        in_exp = rel in expected_files
        in_act = rel in actual_files
        golden_id = (
            expected_files[rel][0] if in_exp else actual_files[rel][0]
        )

        if not in_exp:
            exc = find_allowlist_exc(allowlist, golden_id, "*")
            if exc:
                summary.files_allowlisted += 1
                summary.allowlisted_diffs.append(
                    f"{rel}: <file> missing in {expected_label}, present in {actual_label} (allowlisted {exc})"
                )
            else:
                summary.unexpected_diffs.append(
                    f"{rel}: unexpected extra file in {actual_label} (missing in {expected_label})"
                )
            continue

        if not in_act:
            exc = find_allowlist_exc(allowlist, golden_id, "*")
            if exc:
                summary.files_allowlisted += 1
                summary.allowlisted_diffs.append(
                    f"{rel}: <file> present in {expected_label}, missing in {actual_label} (allowlisted {exc})"
                )
            else:
                summary.unexpected_diffs.append(
                    f"{rel}: missing file in {actual_label} (present in {expected_label})"
                )
            continue

        exp_snap = parse_golden_text(
            expected_files[rel][1].read_text(encoding="utf-8")
        )
        act_snap = parse_golden_text(
            actual_files[rel][1].read_text(encoding="utf-8")
        )
        all_keys = sorted(set(exp_snap) | set(act_snap))

        file_has_unexpected = False
        file_has_allowlisted = False
        for key in all_keys:
            exp_val = exp_snap.get(key)
            act_val = act_snap.get(key)
            if exp_val == act_val:
                continue
            exc = find_allowlist_exc(allowlist, golden_id, key)
            ev = "<missing>" if exp_val is None else exp_val
            av = "<missing>" if act_val is None else act_val
            if exc:
                file_has_allowlisted = True
                summary.allowlisted_diffs.append(
                    f"{rel} [{key}]: {expected_label}={ev} {actual_label}={av} (allowlisted {exc})"
                )
            else:
                file_has_unexpected = True
                summary.unexpected_diffs.append(
                    f"{rel} [{key}]: {expected_label}={ev} {actual_label}={av}"
                )

        if not file_has_unexpected and not file_has_allowlisted:
            summary.files_exact += 1
        elif not file_has_unexpected and file_has_allowlisted:
            summary.files_allowlisted += 1

    return summary


def format_report(summary: CompareSummary) -> str:
    lines = [
        f"Oracle comparison: {summary.files_compared} files compared, "
        f"{summary.files_exact} exact, {summary.files_allowlisted} allowlisted, "
        f"{len(summary.unexpected_diffs)} unexpected diff(s)"
    ]
    if summary.allowlisted_diffs:
        lines.append("Allowlisted divergences:")
        for item in summary.allowlisted_diffs:
            lines.append(f"  [ALLOW] {item}")
    if summary.unexpected_diffs:
        lines.append("Unexpected diffs:")
        for item in summary.unexpected_diffs:
            lines.append(f"  [DIFF]  {item}")
    return "\n".join(lines) + "\n"


def run_self_test(exceptions_doc: pathlib.Path) -> int:
    failures: list[str] = []

    def expect(cond: bool, msg: str) -> None:
        if not cond:
            failures.append(msg)

    valid_excs = load_documented_exceptions(exceptions_doc)
    expect("EXC-004" in valid_excs, "exceptions.md must document EXC-004")
    expect("EXC-005" in valid_excs, "exceptions.md must document EXC-005")

    with tempfile.TemporaryDirectory(prefix="scitepp-oracle-selftest-") as td:
        root = pathlib.Path(td)
        exp_dir = root / "exp"
        act_dir = root / "act"
        (exp_dir / "languages").mkdir(parents=True)
        (act_dir / "languages").mkdir(parents=True)

        (exp_dir / "properties.golden").write_text(
            "# header\n"
            "tabsize=8\n"
            "background.open.size=\n"
            "properties.local.enable=\n",
            encoding="utf-8",
        )
        (act_dir / "properties.golden").write_text(
            "# header\n"
            "tabsize=8\n"
            "background.open.size=100000000\n"
            "properties.local.enable=0\n",
            encoding="utf-8",
        )
        (exp_dir / "languages" / "cpp.golden").write_text(
            "id=cpp\nlexer=cpp\n", encoding="utf-8"
        )
        (act_dir / "languages" / "cpp.golden").write_text(
            "id=cpp\nlexer=cpp\n", encoding="utf-8"
        )

        # 1. Exact match passes
        exact = compare_directories(exp_dir, exp_dir, [])
        expect(exact.ok, "exact match should pass")
        expect(exact.files_exact == 2, f"expected 2 exact files, got {exact.files_exact}")

        # 2. Unallowlisted diff fails
        unallowed = compare_directories(exp_dir, act_dir, [])
        expect(not unallowed.ok, "unallowlisted diff should fail")
        expect(
            len(unallowed.unexpected_diffs) == 2,
            f"expected 2 unexpected diffs, got {unallowed.unexpected_diffs}",
        )

        # 3. Allowlisted diff with documented EXC-004/EXC-005 passes
        ok_allow = root / "ok.allowlist"
        ok_allow.write_text(
            "# valid allowlist\n"
            "properties background.open.size EXC-004 intentional\n"
            "properties properties.local.enable EXC-005 intentional\n",
            encoding="utf-8",
        )
        entries = load_allowlist(ok_allow, valid_excs)
        allowed = compare_directories(exp_dir, act_dir, entries)
        expect(allowed.ok, f"allowlisted diff should pass: {allowed.unexpected_diffs}")
        expect(
            allowed.files_allowlisted == 1 and len(allowed.allowlisted_diffs) == 2,
            "expected 1 allowlisted file with 2 diffs",
        )

        # 4. Undocumented EXC-999 rejected
        bad_allow = root / "bad.allowlist"
        bad_allow.write_text(
            "properties background.open.size EXC-999 bogus exception\n",
            encoding="utf-8",
        )
        try:
            load_allowlist(bad_allow, valid_excs)
            expect(False, "EXC-999 must be rejected")
        except ValueError as exc:
            expect("EXC-999" in str(exc), f"unexpected error: {exc}")

        # 5. Malformed allowlist line rejected
        malformed = root / "malformed.allowlist"
        malformed.write_text("properties only_two\n", encoding="utf-8")
        try:
            load_allowlist(malformed, valid_excs)
            expect(False, "malformed allowlist line must be rejected")
        except ValueError as exc:
            expect("malformed" in str(exc), f"unexpected error: {exc}")

        # 6. Extra/missing file fails unless wildcard allowlisted
        (act_dir / "extra.golden").write_text("k=v\n", encoding="utf-8")
        extra_fail = compare_directories(exp_dir, act_dir, entries)
        expect(not extra_fail.ok, "unexpected extra file must fail")

        wildcard_allow = root / "wildcard.allowlist"
        wildcard_allow.write_text(
            "properties * EXC-004 wildcard test\n"
            "extra * EXC-005 wildcard extra file\n",
            encoding="utf-8",
        )
        wc_entries = load_allowlist(wildcard_allow, valid_excs)
        wc_ok = compare_directories(exp_dir, act_dir, wc_entries)
        expect(wc_ok.ok, f"wildcard allowlist should pass: {wc_ok.unexpected_diffs}")

    if failures:
        for f in failures:
            print(f"FAIL [self-test]: {f}", file=sys.stderr)
        return 1
    print("oracle_compare_selftest: PASS (6/6 checks)")
    return 0


def main(argv: list[str] | None = None) -> int:
    repo_root = pathlib.Path(__file__).resolve().parents[3]
    default_allowlist = repo_root / "tests/compat/golden/exceptions.allowlist"
    default_exceptions = repo_root / "docs/compatibility/exceptions.md"

    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--expected", type=pathlib.Path, help="Expected / upstream golden dir")
    parser.add_argument("--actual", type=pathlib.Path, help="Actual / SciTE++ golden dir")
    parser.add_argument(
        "--expected-label", default="expected", help="Label for expected side in diff output"
    )
    parser.add_argument(
        "--actual-label", default="actual", help="Label for actual side in diff output"
    )
    parser.add_argument(
        "--allowlist", type=pathlib.Path, default=default_allowlist, help="Path to exceptions.allowlist"
    )
    parser.add_argument(
        "--exceptions-doc", type=pathlib.Path, default=default_exceptions, help="Path to exceptions.md"
    )
    parser.add_argument(
        "--diff-dir", type=pathlib.Path, default=None, help="Directory to write diff report on failure"
    )
    parser.add_argument(
        "--self-test", action="store_true", help="Run built-in positive/negative self-tests"
    )
    args = parser.parse_args(argv)

    try:
        if args.self_test:
            return run_self_test(args.exceptions_doc)
        if not args.expected or not args.actual:
            parser.error("--expected and --actual are required unless --self-test is set")

        valid_excs = load_documented_exceptions(args.exceptions_doc)
        allowlist = load_allowlist(args.allowlist, valid_excs)
        summary = compare_directories(
            args.expected,
            args.actual,
            allowlist,
            expected_label=args.expected_label,
            actual_label=args.actual_label,
        )
        report = format_report(summary)
        sys.stdout.write(report)
        if not summary.ok and args.diff_dir is not None:
            args.diff_dir.mkdir(parents=True, exist_ok=True)
            (args.diff_dir / "oracle-diff.txt").write_text(report, encoding="utf-8")
        return 0 if summary.ok else 1
    except ValueError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
