#!/bin/bash
# SPDX-License-Identifier: MIT
# Build on a Mac with Xcode. The target needs no compiler: copy the output folder there and run install.sh.
set -euo pipefail
src="$(cd "$(dirname "$0")" && pwd)"
out=${1:?output folder}
mkdir -p "$out"
xcrun clang++ -target arm64e-apple-macos27.0 -std=c++17 -O2 -fobjc-arc -Wall -Wno-deprecated-declarations \
    -framework Foundation -framework Metal "$src/x1e-metal-modules.mm" -o "$out/x1e-metal-modules"
codesign -f -s - "$out/x1e-metal-modules"
cp "$src/org.x1e.metal-modules.plist" "$src/install.sh" "$out/"
