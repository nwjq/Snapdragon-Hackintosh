#!/usr/bin/env bash
# 编译 x1e-absentd（arm64，macOS 15+ ABI），产物 build/stage4-absentd/x1e-absentd。装到目标机用同目录的 install.sh。
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
SDK="${MACOS_SDK:-$(xcrun --sdk macosx --show-sdk-path)}"
OUT="$ROOT/build/stage4-absentd"
mkdir -p "$OUT"
/usr/bin/clang -target arm64-apple-macos15.0 -isysroot "$SDK" -Os -Wall -Wextra -Werror -fblocks \
  -framework CoreFoundation -o "$OUT/x1e-absentd" "$ROOT/tools/stage4-absentd/absentd.c"
file "$OUT/x1e-absentd"
