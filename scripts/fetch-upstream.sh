#!/bin/sh
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)

MANIFEST_PATH="${UPSTREAM_MANIFEST:-$REPO_ROOT/upstream-manifest.json}"

if [ ! -f "$MANIFEST_PATH" ]; then
  echo "error: manifest not found: $MANIFEST_PATH" >&2
  exit 1
fi

command -v python3 >/dev/null 2>&1 || { echo "error: python3 is required to parse upstream-manifest.json" >&2; exit 1; }
command -v curl >/dev/null 2>&1 || { echo "error: curl is required" >&2; exit 1; }
command -v tar >/dev/null 2>&1 || { echo "error: tar is required" >&2; exit 1; }

compute_sha256() {
  if command -v shasum >/dev/null 2>&1; then
    shasum -a 256 "$1" | awk '{print $1}'
  elif command -v sha256sum >/dev/null 2>&1; then
    sha256sum "$1" | awk '{print $1}'
  else
    echo "error: neither shasum nor sha256sum found" >&2
    return 1
  fi
}

if [ -n "${UPSTREAM_VENDOR_DIR:-}" ]; then
  VENDOR_DIR="$UPSTREAM_VENDOR_DIR"
else
  MANIFEST_VENDOR_DIR=$(python3 -c '
import json, pathlib, sys
with open(sys.argv[1], "r", encoding="utf-8") as f:
    data = json.load(f)
v = data.get("vendorDir", "third_party")
if not isinstance(v, str) or not v:
    raise SystemExit("invalid vendorDir in manifest")
p = pathlib.PurePosixPath(v)
if v.startswith("/") or "\\" in v or ".." in p.parts:
    raise SystemExit(f"unsafe vendorDir in manifest: {v!r}")
print(v)
' "$MANIFEST_PATH")
  VENDOR_DIR="$REPO_ROOT/$MANIFEST_VENDOR_DIR"
fi

CACHE_DIR="${UPSTREAM_CACHE_DIR:-$VENDOR_DIR/.cache}"
STAMP_DIR="$VENDOR_DIR/.stamps"

mkdir -p "$VENDOR_DIR" "$CACHE_DIR" "$STAMP_DIR"

TMP_DIR=$(mktemp -d "${TMPDIR:-/tmp}/scite-fetch.XXXXXX")
trap 'rm -rf "$TMP_DIR"' EXIT

ENTRIES_FILE="$TMP_DIR/entries.tsv"
python3 -c '
import json, re, sys
with open(sys.argv[1], "r", encoding="utf-8") as f:
    data = json.load(f)
components = data.get("components")
if not isinstance(components, dict) or not components:
    raise SystemExit("manifest has no components")
sha_re = re.compile(r"^[0-9a-f]{64}$")
name_re = re.compile(r"^[A-Za-z0-9._-]+$")
for name, meta in components.items():
    if not name_re.match(name) or name in (".", ".."):
        raise SystemExit(f"invalid component name: {name!r}")
    archive = meta.get("archive", "")
    url = meta.get("url", "")
    sha = meta.get("sha256", "")
    if not isinstance(archive, str) or not name_re.match(archive) or archive in (".", ".."):
        raise SystemExit(f"invalid archive name for {name}: {archive!r}")
    if not isinstance(url, str) or not url.startswith("https://") or "\t" in url or "\n" in url or "\r" in url:
        raise SystemExit(f"invalid url for {name}: must start with https:// (got {url!r})")
    if not isinstance(sha, str) or not sha_re.match(sha):
        raise SystemExit(f"invalid sha256 for {name}: {sha!r}")
    print(f"{name}\t{archive}\t{url}\t{sha}")
' "$MANIFEST_PATH" > "$ENTRIES_FILE"

TAB=$(printf '\t')

while IFS="$TAB" read -r name archive url expected_sha; do
  cache_file="$CACHE_DIR/$expected_sha-$archive"
  stamp_file="$STAMP_DIR/$name.sha256"
  component_dir="$VENDOR_DIR/$name"

  if [ -f "$cache_file" ]; then
    actual_sha=$(compute_sha256 "$cache_file")
    if [ "$actual_sha" != "$expected_sha" ]; then
      echo "error: SHA-256 mismatch for cached $name ($archive): expected $expected_sha, got $actual_sha" >&2
      exit 1
    fi
    echo "cached: $name ($archive)"
  else
    tmp_archive="$TMP_DIR/$archive.part"
    echo "downloading: $name ($archive)"
    curl -fsSL --proto '=https' --proto-redir '=https' --tlsv1.2 -- "$url" -o "$tmp_archive"
    actual_sha=$(compute_sha256 "$tmp_archive")
    if [ "$actual_sha" != "$expected_sha" ]; then
      rm -f "$tmp_archive"
      echo "error: SHA-256 mismatch for downloaded $name ($archive): expected $expected_sha, got $actual_sha" >&2
      exit 1
    fi
    mv -f "$tmp_archive" "$cache_file"
    echo "verified: $name ($archive)"
  fi

  if [ -d "$component_dir" ] && [ -f "$stamp_file" ] && [ "$(cat "$stamp_file")" = "$expected_sha" ]; then
    echo "up-to-date: $name"
  else
    rm -rf "$component_dir"
    tar -xzf "$cache_file" -C "$VENDOR_DIR"
    printf '%s\n' "$expected_sha" > "$stamp_file"
    echo "unpacked: $name -> $component_dir"
  fi
done < "$ENTRIES_FILE"
