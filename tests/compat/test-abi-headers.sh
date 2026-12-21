#!/bin/sh
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
REPO_ROOT=$(CDPATH= cd -- "$SCRIPT_DIR/../.." && pwd)
INC_DIR="$REPO_ROOT/native/common"
CC_BIN="${CC:-cc}"
CXX_BIN="${CXX:-c++}"

# 1. Pure C11 syntax-only checks on each header individually (zero platform headers/flags)
"$CC_BIN" -std=c11 -Wall -Wextra -Werror -Wpedantic -fsyntax-only -x c "$INC_DIR/editor_events.h"
"$CC_BIN" -std=c11 -Wall -Wextra -Werror -Wpedantic -fsyntax-only -I"$INC_DIR" -x c "$INC_DIR/editor_api.h"

# 2. Pure C11 contract check driver
"$CC_BIN" -std=c11 -Wall -Wextra -Werror -Wpedantic -fsyntax-only -I"$INC_DIR" "$SCRIPT_DIR/abi_headers_check.c"

# 3. C++20 include sanity check
"$CXX_BIN" -std=c++20 -Wall -Wextra -Werror -Wpedantic -fsyntax-only -I"$INC_DIR" -x c++ "$SCRIPT_DIR/abi_headers_check.c"

echo "PASS: test-abi-headers.sh (C11 standalone headers, C11 contract check, C++20 include check)"
