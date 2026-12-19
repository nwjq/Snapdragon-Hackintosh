#!/bin/bash
# Build on the controller. Install the resulting driver on the Acer only.
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
src="$root/tools/stage1-kc/native-audio/hal"
out="$root/build/acer-sfa14-11-audio/X1EAudio.driver"
mkdir -p "$out/Contents/MacOS"
cp "$src/Info.plist" "$out/Contents/Info.plist"
xcrun clang -O2 -Wall -Wextra -Werror -bundle -arch arm64e -arch arm64 \
  -mmacosx-version-min=14.0 -DX1E_ACER_SFA14_11=1 \
  -framework CoreAudio -framework CoreFoundation -framework IOKit \
  "$src/X1EAudioPlugIn.c" -o "$out/Contents/MacOS/X1EAudio"
codesign --force --sign - --timestamp=none "$out"
codesign --verify --strict "$out"
echo "$out"
