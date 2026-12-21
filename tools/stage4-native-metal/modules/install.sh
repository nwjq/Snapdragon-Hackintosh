#!/bin/bash
# SPDX-License-Identifier: MIT
# Run on the target as root, once. Later macOS updates are handled at boot.
set -euo pipefail
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
[[ $EUID == 0 ]] || { echo "sudo bash $0" >&2; exit 2; }
src="$(cd "$(dirname "$0")" && pwd)"
label=org.x1e.metal-modules
codesign --verify --strict "$src/x1e-metal-modules"
plutil -lint "$src/$label.plist"
if launchctl print "system/$label" >/dev/null 2>&1; then launchctl bootout "system/$label"; fi
install -d /usr/local/libexec
install -m 755 "$src/x1e-metal-modules" /usr/local/libexec/
install -m 644 "$src/$label.plist" /Library/LaunchDaemons/
launchctl bootstrap system "/Library/LaunchDaemons/$label.plist"
