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
ARCHIVE_URL="https://example.invalid/$ARCHIVE_NAME"
FILE_URL=$(python3 -c 'import pathlib, sys; print(pathlib.Path(sys.argv[1]).resolve().as_uri())' "$ARCHIVE_PATH")

# Local curl shim verifying fetch-upstream.sh enforces HTTPS-only flags and
# serving the test archive from ORIGIN without network access.
FAKE_BIN="$WORK/bin"
mkdir -p "$FAKE_BIN"
cat > "$FAKE_BIN/curl" <<EOF
#!/bin/sh
set -eu
has_proto=0
has_redir=0
has_tls=0
has_sep=0
out=""
url=""
while [ \$# -gt 0 ]; do
  case "\$1" in
    --proto) [ "\${2:-}" = "=https" ] && has_proto=1; shift 2 ;;
    --proto-redir) [ "\${2:-}" = "=https" ] && has_redir=1; shift 2 ;;
    --tlsv1.2) has_tls=1; shift ;;
    --)
      has_sep=1
      shift
      if [ \$# -ne 1 ]; then
        echo "fake curl: expected exactly one URL after -- (got \$# args; flags like -o must precede --)" >&2
        exit 3
      fi
      url="\$1"
      shift
      ;;
    -o) out="\${2:-}"; shift 2 ;;
    -*) shift ;;
    *) url="\$1"; shift ;;
  esac
done
if [ "\$has_proto" -ne 1 ] || [ "\$has_redir" -ne 1 ] || [ "\$has_tls" -ne 1 ] || [ "\$has_sep" -ne 1 ] || [ -z "\$out" ]; then
  echo "fake curl: missing required security flags or output path" >&2
  exit 2
fi
case "\$url" in
  https://example.invalid/*)
    name="\${url#https://example.invalid/}"
    cp "$ORIGIN/\$name" "\$out"
    ;;
  *)
    echo "fake curl: unexpected url \$url" >&2
    exit 3
    ;;
esac
EOF
chmod +x "$FAKE_BIN/curl"
export PATH="$FAKE_BIN:$PATH"

write_manifest() {
  manifest_out="$1"
  sha="$2"
  url="$3"
  vendor_dir="${4:-third_party}"
  mkdir -p "$(dirname -- "$manifest_out")"
  cat > "$manifest_out" <<EOF
{
  "schemaVersion": 1,
  "vendorDir": "$vendor_dir",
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

# 6. Security checks: reject non-HTTPS URLs and unsafe vendorDir values
MANIFEST_HTTP="$WORK/manifest-http/upstream-manifest.json"
write_manifest "$MANIFEST_HTTP" "$GOOD_SHA" "http://example.invalid/$ARCHIVE_NAME"
if UPSTREAM_MANIFEST="$MANIFEST_HTTP" UPSTREAM_VENDOR_DIR="$WORK/vendor-http" "$FETCH_SCRIPT" >/dev/null 2>&1; then
  fail "expected non-zero exit for http:// URL"
fi

MANIFEST_FILE="$WORK/manifest-file/upstream-manifest.json"
write_manifest "$MANIFEST_FILE" "$GOOD_SHA" "$FILE_URL"
if UPSTREAM_MANIFEST="$MANIFEST_FILE" UPSTREAM_VENDOR_DIR="$WORK/vendor-file" "$FETCH_SCRIPT" >/dev/null 2>&1; then
  fail "expected non-zero exit for file:// URL"
fi

MANIFEST_TRAVERSAL="$WORK/manifest-trav/upstream-manifest.json"
write_manifest "$MANIFEST_TRAVERSAL" "$GOOD_SHA" "$ARCHIVE_URL" "../escape"
if UPSTREAM_MANIFEST="$MANIFEST_TRAVERSAL" "$FETCH_SCRIPT" >/dev/null 2>&1; then
  fail "expected non-zero exit for .. traversal vendorDir"
fi

MANIFEST_ABS="$WORK/manifest-abs/upstream-manifest.json"
write_manifest "$MANIFEST_ABS" "$GOOD_SHA" "$ARCHIVE_URL" "/tmp/abs-vendor"
if UPSTREAM_MANIFEST="$MANIFEST_ABS" "$FETCH_SCRIPT" >/dev/null 2>&1; then
  fail "expected non-zero exit for absolute vendorDir"
fi

echo "PASS: test-fetch-upstream.sh (clean fetch, cache hit, cache re-unpack, stale cleanup, download mismatch, cache mismatch, https/vendorDir checks, paths with spaces and ++)"
