#!/bin/bash
# Run on the Acer with a copy of the machine's original VPU firmware.
set -euo pipefail
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
[[ $EUID == 0 && $# == 1 && -s "$1" ]] || { echo "sudo bash $0 qcvss8380.mbn" >&2; exit 2; }
ioreg -p IODeviceTree -l -w0 | grep -F 'Acer SFA14-11 Keyboard' >/dev/null
sysctl -n debug.x1e_vtpv_status | grep 'pub=1 en=1' >/dev/null
src="$(cd "$(dirname "$0")" && pwd)"
base=/private/var/firmware/qcom/x1e80100
fw=$base/ACER/SFA14-11
label=com.x1e.vt-encoderd
plist=/Library/LaunchDaemons/$label.plist
codesign --verify --strict "$src/x1e-vt-encoderd"
plutil -lint "$src/$label.plist"
install -d "$fw" "$base/LENOVO" /usr/local/libexec
# The current video driver shares the old firmware path with the audio driver.
if [[ ! -e "$base/LENOVO/83ED" ]]; then ln -s ../ACER/SFA14-11 "$base/LENOVO/83ED"; fi
[[ "$base/LENOVO/83ED" -ef "$fw" ]]
if ! cmp -s "$1" "$fw/qcvss8380.mbn"; then install -m 644 "$1" "$fw/qcvss8380.mbn"; fi
if launchctl print "system/$label" >/dev/null 2>&1; then launchctl bootout "system/$label"; fi
install -m 755 "$src/x1e-vt-encoderd" /usr/local/libexec/
install -m 644 "$src/$label.plist" "$plist"
launchctl bootstrap system "$plist"
for ((i=0;i<12;i++)); do
    if sysctl -n debug.x1e_vtpv_status | grep 'host=1 dec=1'; then exit 0; fi
    sleep 1
done
tail -n 5 /var/log/x1e-vt-encoderd.log >&2
exit 1
