#!/bin/bash
# Build the arm64 daemon locally, using the same sources as the universal build.
set -euo pipefail
cd "$(dirname "$0")/../.."
src=tools/stage1-kc/native-video
out=build/acer-sfa14-11-video
mkdir -p "$out"
xcrun clang++ -arch arm64 -std=c++20 -fobjc-arc -O2 -Wall -Wextra \
    -Wno-deprecated-declarations -I"$src" -I"$src/daemon" \
    -framework Foundation -framework IOKit -framework CoreMedia \
    -framework CoreVideo -framework VideoToolbox \
    "$src/daemon/x1e_vt_encoderd.mm" -o "$out/x1e-vt-encoderd"
codesign -f -s - "$out/x1e-vt-encoderd"
cp "$src/daemon/com.x1e.vt-encoderd.plist" tools/acer-sfa14-11/install-video.sh "$out/"
plutil -lint "$out/com.x1e.vt-encoderd.plist"
