#!/bin/sh
set -eu

# Runs upstream SciTE 5.7.0 (Linux/GTK) under xvfb-run as a differential oracle
# to emit normalized golden snapshots across all 5 Compatibility Suite categories.
#
# Usage:
#   tests/compat/oracle/run_gtk_oracle.sh <scite_gtk_bin> <out_dir> [repo_root]

if [ "$#" -lt 2 ]; then
  echo "Usage: $0 <scite_gtk_bin> <out_dir> [repo_root]" >&2
  exit 2
fi

SCITE_BIN="$1"
OUT_DIR="$2"
SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_ROOT="${3:-$(CDPATH= cd -- "$SCRIPT_DIR/../../.." && pwd)}"

if [ ! -x "$SCITE_BIN" ]; then
  echo "error: upstream SciTE binary not executable: $SCITE_BIN" >&2
  exit 1
fi

command -v xvfb-run >/dev/null 2>&1 || {
  echo "error: xvfb-run is required to run the upstream GTK SciTE oracle" >&2
  exit 1
}

SCITE_PROPS_DIR="$REPO_ROOT/third_party/scite/src"
FIXTURES_DIR="$REPO_ROOT/tests/compat/fixtures/languages"
PROBE_LUA="$SCRIPT_DIR/oracle_probe.lua"

rm -rf "$OUT_DIR"
mkdir -p "$OUT_DIR/languages"

WORK_DIR=$(mktemp -d "${TMPDIR:-/tmp}/scite-gtk-oracle.XXXXXX")
trap 'rm -rf "$WORK_DIR"' EXIT

# Base flags evaluated in ProcessCommandLine phase 0 (before CreateUI/session load):
# - disable single-instance IPC check
# - disable default session/recent/position auto-load/save
BASE_FLAGS="-check.if.already.open=0 -save.session=0 -save.recent=0 -save.position=0 -load.session.always=0"

run_scite_mode() {
  mode="$1"
  user_home="$2"
  shift 2

  if command -v timeout >/dev/null 2>&1; then
    env \
      SciTE_HOME="$SCITE_PROPS_DIR" \
      SciTE_USERHOME="$user_home" \
      ORACLE_MODE="$mode" \
      ORACLE_OUT_DIR="$OUT_DIR" \
      ORACLE_FIXTURES_DIR="$FIXTURES_DIR" \
      ORACLE_WORK_DIR="$WORK_DIR" \
      timeout 60 xvfb-run -a "$SCITE_BIN" $BASE_FLAGS "$@"
  else
    env \
      SciTE_HOME="$SCITE_PROPS_DIR" \
      SciTE_USERHOME="$user_home" \
      ORACLE_MODE="$mode" \
      ORACLE_OUT_DIR="$OUT_DIR" \
      ORACLE_FIXTURES_DIR="$FIXTURES_DIR" \
      ORACLE_WORK_DIR="$WORK_DIR" \
      xvfb-run -a "$SCITE_BIN" $BASE_FLAGS "$@"
  fi
}

# 1. Properties (clean upstream defaults + user override/expansion probes)
PROP_HOME="$WORK_DIR/home_props"
mkdir -p "$PROP_HOME"
cat >"$PROP_HOME/SciTEUser.properties" <<EOF
ext.lua.startup.script=$PROBE_LUA
oracle.base=from-user
oracle.override=user-value
oracle.expanded=hello-\$(oracle.base)
oracle.user_only=yes-user
EOF
run_scite_mode "properties" "$PROP_HOME" \
  "-open:$FIXTURES_DIR/sample.txt" \
  "-extender:OracleProperties"

# 2. Languages (15 upstream-enabled languages + plain/null baseline)
LANG_HOME="$WORK_DIR/home_langs"
mkdir -p "$LANG_HOME"
cat >"$LANG_HOME/SciTEUser.properties" <<EOF
ext.lua.startup.script=$PROBE_LUA
buffers=20
fold=1
EOF
run_scite_mode "languages" "$LANG_HOME" \
  "-open:$FIXTURES_DIR/sample.txt" \
  "-extender:OracleLanguages"

# 2b. Rust (EXC-004: opt out of upstream imports.exclude in SciTEUser.properties)
RUST_HOME="$WORK_DIR/home_rust"
mkdir -p "$RUST_HOME"
cat >"$RUST_HOME/SciTEUser.properties" <<EOF
ext.lua.startup.script=$PROBE_LUA
buffers=20
fold=1
imports.exclude=
EOF
run_scite_mode "languages_rust" "$RUST_HOME" \
  "-open:$FIXTURES_DIR/sample.rs" \
  "-extender:OracleLanguages"

# 3. Find / Replace
FIND_HOME="$WORK_DIR/home_find"
mkdir -p "$FIND_HOME"
cat >"$FIND_HOME/SciTEUser.properties" <<EOF
ext.lua.startup.script=$PROBE_LUA
EOF
run_scite_mode "find_replace" "$FIND_HOME" \
  "-open:$FIXTURES_DIR/sample.txt" \
  "-extender:OracleFindReplace"

# 4. Lua 5.3.4
LUA_HOME="$WORK_DIR/home_lua"
LUA_DOC="$WORK_DIR/lua_sample.txt"
mkdir -p "$LUA_HOME"
printf 'hello alpha world\n' >"$LUA_DOC"
cat >"$LUA_HOME/SciTEUser.properties" <<EOF
ext.lua.startup.script=$PROBE_LUA
EOF
run_scite_mode "lua" "$LUA_HOME" \
  "-open:$LUA_DOC" \
  "-extender:OracleLua"

# 5. Session round-trip (two-process save + reload)
SESS_HOME="$WORK_DIR/home_session"
SESS_WORK="$WORK_DIR/session_work"
mkdir -p "$SESS_HOME" "$SESS_WORK"
cat >"$SESS_HOME/SciTEUser.properties" <<EOF
ext.lua.startup.script=$PROBE_LUA
buffers=10
fold=1
session.bookmarks=1
session.folds=1
EOF

cat >"$SESS_WORK/first file.cpp" <<'EOF'
// header
int alpha() {
    int x = 1;
    return x;
}
int beta() {
    return 2;
}
EOF

cat >"$SESS_WORK/second file.py" <<'EOF'
def greet():
    msg = "hi"
    return msg
EOF

env \
  SciTE_HOME="$SCITE_PROPS_DIR" \
  SciTE_USERHOME="$SESS_HOME" \
  ORACLE_MODE="session" \
  ORACLE_OUT_DIR="$OUT_DIR" \
  ORACLE_FIXTURES_DIR="$FIXTURES_DIR" \
  ORACLE_WORK_DIR="$SESS_WORK" \
  timeout 60 xvfb-run -a "$SCITE_BIN" $BASE_FLAGS \
  "-open:$SESS_WORK/first file.cpp" \
  "-extender:OracleSessionPrepFirst" \
  "-open:$SESS_WORK/second file.py" \
  "-extender:OracleSessionPrepSecond" \
  "-menucommand:1200" \
  "-savesession:$SESS_WORK/workspace.session" \
  "-extender:OracleSessionDumpAndExit"

env \
  SciTE_HOME="$SCITE_PROPS_DIR" \
  SciTE_USERHOME="$SESS_HOME" \
  ORACLE_MODE="session" \
  ORACLE_OUT_DIR="$OUT_DIR" \
  ORACLE_FIXTURES_DIR="$FIXTURES_DIR" \
  ORACLE_WORK_DIR="$SESS_WORK" \
  timeout 60 xvfb-run -a "$SCITE_BIN" $BASE_FLAGS \
  "-loadsession:$SESS_WORK/workspace.session" \
  "-extender:OracleSessionVerifyReload"

# Sanity check: ensure all expected golden files exist
for expected in properties.golden find_replace.golden lua.golden session.golden; do
  if [ ! -s "$OUT_DIR/$expected" ]; then
    echo "error: upstream GTK oracle did not produce $OUT_DIR/$expected" >&2
    exit 1
  fi
done
LANG_COUNT=$(find "$OUT_DIR/languages" -maxdepth 1 -name '*.golden' | wc -l | tr -d ' ')
if [ "$LANG_COUNT" -ne 17 ]; then
  echo "error: expected 17 language goldens, got $LANG_COUNT" >&2
  exit 1
fi

echo "PASS: upstream GTK SciTE oracle generated all golden snapshots in $OUT_DIR"
