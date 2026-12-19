#!/bin/bash
# Run on the SFA14-11 as root with the OEM firmware directory and built bundle.
set -euo pipefail
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
[[ $EUID == 0 && $# == 2 ]] || { echo "sudo bash $0 FIRMWARE_DIR X1EAudio.driver" >&2; exit 2; }
[[ "$(sysctl -n hw.model)" == Mac16,8 ]]
ioreg -p IODeviceTree -l -w0 | grep -F 'Acer SFA14-11 Keyboard' >/dev/null
sysctl -n debug.x1e_audio_status | grep '^mode=1 ' >/dev/null
src="$(cd "$(dirname "$0")" && pwd)"
base=/private/var/firmware/qcom/x1e80100
fw=$base/ACER/SFA14-11
hal=/Library/Audio/Plug-Ins/HAL/X1EAudio.driver
label=local.acer.sfa14-11.audio
plist=/Library/LaunchDaemons/$label.plist
helper=/usr/local/libexec/acer-start-audio
codesign --verify --strict "$2"
test -s "$2/Contents/MacOS/X1EAudio"
install -d "$fw" "$base/LENOVO" /usr/local/libexec
for f in adsp_dtbs.elf qcadsp8380.mbn; do
    test -s "$1/$f"
    if ! cmp -s "$1/$f" "$fw/$f"; then install -m 644 "$1/$f" "$fw/$f"; fi
done
# Existing kernels look here unless adsp-fw is set. Never replace another board's files.
if [[ ! -e "$base/LENOVO/83ED" ]]; then ln -s ../ACER/SFA14-11 "$base/LENOVO/83ED"; fi
[[ "$base/LENOVO/83ED" -ef "$fw" ]]
if [[ ! "$2" -ef "$hal" ]]; then
    ditto "$2" "$hal"
    chown -R root:wheel "$hal"
    chmod -R a+rX "$hal"
fi
codesign --verify --strict "$hal"
install -m 755 "$src/start-audio.sh" "$helper"
cat >"$plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
<key>Label</key><string>$label</string>
<key>RunAtLoad</key><true/>
<key>ProgramArguments</key><array><string>$helper</string></array>
<key>StandardOutPath</key><string>/var/log/acer-audio.log</string>
<key>StandardErrorPath</key><string>/var/log/acer-audio.log</string>
</dict></plist>
EOF
chown root:wheel "$plist"
chmod 644 "$plist"
plutil -lint "$plist"
# Even with the radio off, CoreAudio repeatedly looks up the Bluetooth HAL
# endpoint if the image disabled its provider. Register it before coreaudiod.
for svc in com.apple.bluetoothd com.apple.audio.coreaudiod com.apple.audiomxd; do
    launchctl enable "system/$svc"
    if ! launchctl print "system/$svc" >/dev/null 2>&1; then
        launchctl bootstrap system "/System/Library/LaunchDaemons/$svc.plist"
    fi
done
launchctl bootout "system/$label" 2>/dev/null || true
launchctl bootstrap system "$plist"
