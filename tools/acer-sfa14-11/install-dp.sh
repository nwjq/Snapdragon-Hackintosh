#!/bin/bash
# Install on the SFA14-11. Only profiles with x1e-dp-auto set request a link.
set -euo pipefail
cd "$(dirname "$0")"
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
[[ $EUID = 0 ]] || { echo "Run as root" >&2; exit 1; }
[[ " $(sysctl -n kern.bootargs) " == *" acer-panel=2 "* ]] || { echo "Expected Acer panel profile" >&2; exit 1; }
label=org.x1e.dp0
plist=/Library/LaunchDaemons/$label.plist
binary=/usr/local/libexec/x1e-dp0d
case "${1:-install}" in
    install) plutil -lint "$label.plist"; codesign --verify x1e-dp0d ;;
    remove) ;;
    *) echo "Usage: $0 [install|remove]" >&2; exit 2 ;;
esac
if launchctl print "system/$label" >/dev/null 2>&1; then
    if (( $(sysctl -n debug.x1e_dp0_port) & 256 )); then
        echo "Disconnect the active external monitor before replacing its service" >&2
        exit 1
    fi
    launchctl bootout "system/$label"
fi
if [[ ${1:-} == remove ]]; then
    rm -f "$plist" "$binary"
    exit
fi
install -d -o root -g wheel -m 755 /usr/local/libexec
install -o root -g wheel -m 755 x1e-dp0d "$binary"
install -o root -g wheel -m 644 "$label.plist" "$plist"
launchctl bootstrap system "$plist"
