#!/bin/sh
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/../.." && pwd)
FETCH_SCRIPT="$REPO_ROOT/scripts/fetch-upstream.sh"

BASE_TMP=$(mktemp -d "${TMPDIR:-/tmp}/scite-fetch-test.XXXXXX")
trap 'rm -rf "$BASE_TMP"' EXIT

# Include spaces and "++" in all exercised paths.
WORK="$BASE_TMP/SciTE++ test dir"
ORIGIN="$WORK/origin src"
PKG_SRC="$WORK/pkg"
mkdir -p "$ORIGIN" "$PKG_SRC/sample"
printf 'hello upstream\n' > "$PKG_SRC/sample/hello.txt"

ARCHIVE_NAME="sample-1.0.0.tgz"
ARCHIVE_PATH="$ORIGIN/$ARCHIVE_NAME"
tar -czf "$ARCHIVE_PATH" -C "$PKG_SRC" sample

sha256_of() {
  if command -v shasum >/dev/null 2>&1; then
    shasum -a 256 "$1" | awk '{print $1}'
  elif command -v sha256sum >/dev/null 2>&1; then
    sha256sum "$1" | awk '{print $1}'
  else
    echo "error: neither shasum nor sha256sum available" >&2
    exit 1
  fi
}

GOOD_SHA=$(sha256_of "$ARCHIVE_PATH")
BAD_SHA="0000000000000000000000000000000000000000000000000000000000000000"
ARCHIVE_URL=$(python3 -c 'import pathlib, sys; print(pathlib.Path(sys.argv[1]).resolve().as_uri())' "$ARCHIVE_PATH")

write_manifest() {
  manifest_out="$1"
  sha="$2"
  url="$3"
  mkdir -p "$(dirname -- "$manifest_out")"
  cat > "$manifest_out" <<EOF
{
  "schemaVersion": 1,
  "vendorDir": "third_party",
  "components": {
    "sample": {
      "version": "1.0.0",
      "archive": "$ARCHIVE_NAME",
      "url": "$url",
      "sha256": "$sha"
    }
  },
  "patches": []
}
EOF
}

fail() {
  echo "FAIL: $1" >&2
  exit 1
}

# 1. Clean fetch into path with spaces and "++" (default cache inside vendor dir)
VENDOR_1="$WORK/vendor one++"
MANIFEST_1="$WORK/manifest one++/upstream-manifest.json"
write_manifest "$MANIFEST_1" "$GOOD_SHA" "$ARCHIVE_URL"

UPSTREAM_MANIFEST="$MANIFEST_1" UPSTREAM_VENDOR_DIR="$VENDOR_1" "$FETCH_SCRIPT" \
  || fail "clean fetch failed"

test -f "$VENDOR_1/sample/hello.txt" || fail "unpacked file missing after clean fetch"
GOT_CONTENT=$(cat "$VENDOR_1/sample/hello.txt")
test "$GOT_CONTENT" = "hello upstream" || fail "unexpected unpacked content: $GOT_CONTENT"
test -f "$VENDOR_1/.cache/$GOOD_SHA-$ARCHIVE_NAME" || fail "SHA-keyed cached archive missing under default .cache"

# 2. Repeat run hits cache even when origin archive is gone
rm -f "$ARCHIVE_PATH"
UPSTREAM_MANIFEST="$MANIFEST_1" UPSTREAM_VENDOR_DIR="$VENDOR_1" "$FETCH_SCRIPT" \
  || fail "cache-hit repeat run failed when origin removed"

# 3. Unpacks from separate cache dir when vendor dir is wiped
CACHE_2="$WORK/cache two++"
VENDOR_2="$WORK/vendor two++"
mkdir -p "$CACHE_2"
cp "$VENDOR_1/.cache/$GOOD_SHA-$ARCHIVE_NAME" "$CACHE_2/$GOOD_SHA-$ARCHIVE_NAME"

UPSTREAM_MANIFEST="$MANIFEST_1" UPSTREAM_VENDOR_DIR="$VENDOR_2" UPSTREAM_CACHE_DIR="$CACHE_2" "$FETCH_SCRIPT" \
  || fail "re-unpack from separate cache failed when origin removed"
test -f "$VENDOR_2/sample/hello.txt" || fail "unpacked file missing after cache re-unpack"

# 3b. Stamp mismatch removes stale files before unpacking
printf 'stale\n' > "$VENDOR_2/sample/stale.txt"
printf '0000\n' > "$VENDOR_2/.stamps/sample.sha256"
UPSTREAM_MANIFEST="$MANIFEST_1" UPSTREAM_VENDOR_DIR="$VENDOR_2" UPSTREAM_CACHE_DIR="$CACHE_2" "$FETCH_SCRIPT" \
  || fail "clean re-unpack on stamp mismatch failed"
test ! -e "$VENDOR_2/sample/stale.txt" || fail "stale file should have been removed before re-unpack"
test -f "$VENDOR_2/sample/hello.txt" || fail "unpacked file missing after stamp-mismatch re-unpack"

# 4. SHA-256 mismatch fails non-zero on fresh download and leaves no unpacked dir / cached bad archive
tar -czf "$ARCHIVE_PATH" -C "$PKG_SRC" sample
VENDOR_3="$WORK/vendor three++"
CACHE_3="$WORK/cache three++"
MANIFEST_3="$WORK/manifest three++/upstream-manifest.json"
write_manifest "$MANIFEST_3" "$BAD_SHA" "$ARCHIVE_URL"

if UPSTREAM_MANIFEST="$MANIFEST_3" UPSTREAM_VENDOR_DIR="$VENDOR_3" UPSTREAM_CACHE_DIR="$CACHE_3" "$FETCH_SCRIPT" >/dev/null 2>&1; then
  fail "expected non-zero exit on SHA-256 mismatch during download"
fi
test ! -e "$VENDOR_3/sample" || fail "unpacked dir should not exist after checksum mismatch"
test ! -e "$CACHE_3/$BAD_SHA-$ARCHIVE_NAME" || fail "corrupt downloaded archive should not remain in cache"

# 5. SHA-256 mismatch fails non-zero on corrupted cached archive
VENDOR_4="$WORK/vendor four++"
CACHE_4="$WORK/cache four++"
mkdir -p "$CACHE_4"
printf 'corrupted bytes\n' > "$CACHE_4/$GOOD_SHA-$ARCHIVE_NAME"

if UPSTREAM_MANIFEST="$MANIFEST_1" UPSTREAM_VENDOR_DIR="$VENDOR_4" UPSTREAM_CACHE_DIR="$CACHE_4" "$FETCH_SCRIPT" >/dev/null 2>&1; then
  fail "expected non-zero exit on corrupted cached archive"
fi
test ! -e "$VENDOR_4/sample" || fail "unpacked dir should not exist after cached checksum mismatch"

echo "PASS: test-fetch-upstream.sh (clean fetch, cache hit, cache re-unpack, stale cleanup, download mismatch, cache mismatch, paths with spaces and ++)"
