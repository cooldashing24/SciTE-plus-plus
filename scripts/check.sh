#!/bin/sh
set -eu

# Single local verification entrypoint for SciTE++.
# Pass --with-app-smoke to also build and smoke-test SciTE++.app on macOS.

REPO_ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
cd "$REPO_ROOT"

WITH_APP_SMOKE=0
for arg in "$@"; do
  case "$arg" in
    --with-app-smoke) WITH_APP_SMOKE=1 ;;
    -h|--help)
      echo "Usage: $0 [--with-app-smoke]"
      exit 0
      ;;
    *)
      echo "Unknown option: $arg" >&2
      exit 2
      ;;
  esac
done

echo "==> Manifest fetch/verify tests"
./tests/compat/test-fetch-upstream.sh

echo "==> Fetch pinned upstream sources"
./scripts/fetch-upstream.sh

echo "==> Pure-C11 ABI header check"
./tests/compat/test-abi-headers.sh

echo "==> Platform isolation check (native/common/)"
./tests/compat/test-platform-isolation.sh

echo "==> IPC positive allowlist sync check"
./tests/compat/test-ipc-allowlist.sh

echo "==> No unseeded rand() check (tests/compat/ & native/common/)"
./tests/compat/test-no-std-rand.sh

echo "==> Headless Release build & Compatibility Suite"
cmake -S native -B build/headless -DCMAKE_BUILD_TYPE=Release -DSCITE_HOST_BACKEND=headless -DSCITE_BUILD_TESTS=ON
cmake --build build/headless --parallel
ctest --test-dir build/headless --output-on-failure

echo "==> Headless ASan+UBSan build & Compatibility Suite"
cmake -S native -B build/headless-asan -DCMAKE_BUILD_TYPE=Debug -DSCITE_HOST_BACKEND=headless -DSCITE_BUILD_TESTS=ON \
  -DCMAKE_CXX_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" \
  -DCMAKE_C_FLAGS="-fsanitize=address,undefined -fno-omit-frame-pointer" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=address,undefined"
cmake --build build/headless-asan --parallel
ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1 \
  ctest --test-dir build/headless-asan --output-on-failure

if [ "$(uname -s)" = "Darwin" ]; then
  echo "==> macOS Native Editor Host build & smoke test"
  cmake -S native -B build/macos -DCMAKE_BUILD_TYPE=Release -DSCITE_HOST_BACKEND=macos -DSCITE_BUILD_TESTS=ON
  cmake --build build/macos --parallel
  ctest --test-dir build/macos --output-on-failure
fi

echo "==> Frontend typecheck & build"
pnpm exec tsc --noEmit && pnpm build

echo "==> Rust clippy & unit tests"
(cd src-tauri && cargo clippy --all-targets -- -D warnings && cargo test)

if [ "$WITH_APP_SMOKE" -eq 1 ]; then
  echo "==> Tauri macOS .app bundle & smoke check"
  pnpm tauri build --debug --bundles app
  ./scripts/smoke-macos-app.sh
fi

echo "PASS: scripts/check.sh"
