#!/bin/bash
# Build on the control Mac. Copy AcerCapture.app to the Acer before running.
set -euo pipefail
cd "$(dirname "$0")/../.."
app=build/acer-sfa14-11/AcerCapture.app
mkdir -p "$app/Contents/MacOS"
python3 - "$app/Contents/Info.plist" <<'PY'
import plistlib
import sys

with open(sys.argv[1], "wb") as f:
    plistlib.dump(dict(
        CFBundleExecutable="AcerCapture", CFBundleIdentifier="local.acer.capture",
        CFBundleName="AcerCapture", CFBundleVersion="1", CFBundlePackageType="APPL",
        NSCameraUsageDescription="检查宏碁内置摄像头的视频帧，不保存画面。"
    ), f)
PY
swiftc -O -target arm64-apple-macos14.0 tools/acer-sfa14-11/check-capture.swift \
  -o "$app/Contents/MacOS/AcerCapture"
codesign -s - -f "$app"
