#!/bin/bash
# Run on the SFA14-11 as root, with the two stage5-bt files next to this script.
set -eu
cd "$(dirname "$0")"
native=com.apple.BlueTool
board=org.x1e.bluetool
dir=/Library/LaunchDaemons
restore() {
  launchctl bootout "system/$board" 2>/dev/null || true
  rm -f "$dir/$board.plist"
  launchctl enable "system/$native"
  launchctl print "system/$native" >/dev/null 2>&1 || launchctl bootstrap system "/System/Library/LaunchDaemons/$native.plist"
  launchctl kickstart -k system/com.apple.bluetoothd
}
case "${1:-install}" in
  restore) restore; exit ;;
  install) ;;
  *) echo "usage: $0 [install|restore]" >&2; exit 2 ;;
esac
sysctl -b debug.x1e_bt_stats | grep -q 'mode=4 status=2 err=0' || { echo 'Boot the Acer Bluetooth kernel first.' >&2; exit 1; }
test -c /dev/cu.BLTH
plutil -lint "$board.plist"
codesign --verify ./x1e-bluetool
launchctl bootout "system/$board" 2>/dev/null || true
install -d /usr/local/libexec
install -o root -g wheel -m 755 x1e-bluetool /usr/local/libexec/
install -o root -g wheel -m 644 "$board.plist" "$dir/"
trap restore ERR
launchctl disable "system/$native"
if launchctl print "system/$native" >/dev/null 2>&1; then
  launchctl bootout "system/$native"
fi
launchctl bootstrap system "$dir/$board.plist"
launchctl kickstart -k system/com.apple.bluetoothd
trap - ERR
