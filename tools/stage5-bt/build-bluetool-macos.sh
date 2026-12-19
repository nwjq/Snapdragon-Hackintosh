#!/usr/bin/env bash
# Cross-compile x1e-bluetool (arm64, macOS 15+ ABI) -> build/stage5-bt/x1e-bluetool
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
SDK="${MACOS_SDK:-$(xcrun --sdk macosx --show-sdk-path)}"
OUT="$ROOT/build/stage5-bt"
mkdir -p "$OUT"
/usr/bin/clang -target arm64-apple-macos15.0 -isysroot "$SDK" -Os -Wall -Wextra -Werror -fblocks \
  -o "$OUT/x1e-bluetool" "$ROOT/tools/stage5-bt/x1e-bluetool.c"
file "$OUT/x1e-bluetool"
