#!/bin/bash
# SPDX-License-Identifier: MIT
# Legacy builds only. In native mode powerd owns the limit.
set -euo pipefail
PATH=/usr/bin:/bin:/usr/sbin:/sbin
label=local.acer.charge-limit
plist=/Library/LaunchDaemons/$label.plist
helper=/usr/local/libexec/acer-charge-limit
key=debug.x1e_batt_limit
native() { [[ $(sysctl -n debug.x1e_smc 2>/dev/null || :) == 1 ]]; }
if [[ ${1:-} == --boot ]]; then
    for i in {1..90}; do
        sysctl -n "$key" >/dev/null 2>&1 && break
        sleep 1
    done
    native && exit 0
    exec sysctl -w "$key=$2"
fi
if [[ $# == 0 ]]; then
    value=$(sysctl -n "$key")
    echo "停充 $((value / 100))%，恢复 $((value % 100))%"
    exit
fi
[[ $# == 1 && $1 =~ ^(5[5-9]|[6-9][0-9]|100|remove)$ ]] || { echo '请输入 55 到 100 之间的整数，或用 remove 移除旧版启动项' >&2; exit 2; }
[[ $EUID == 0 ]] || { echo '请用 sudo 设置充电上限' >&2; exit 1; }
sysctl -n "$key" >/dev/null
ioreg -p IODeviceTree -l -w0 | grep -F 'Acer SFA14-11 Keyboard' >/dev/null
if [[ $1 != remove ]] && native; then
    echo '请在系统设置 → 电池 → 充电中设置上限。用 remove 可移除旧版启动项。' >&2
    exit 2
fi
if launchctl print "system/$label" >/dev/null 2>&1; then
    launchctl bootout "system/$label"
fi
if [[ $1 == remove || $1 == 100 ]]; then
    if [[ $1 == 100 ]]; then sysctl -w "$key=100"; fi
    rm -f "$plist" "$helper"
    exit
fi
mkdir -p /usr/local/libexec
if [[ ! $0 -ef $helper ]]; then
    install -o root -g wheel -m755 "$0" "$helper"
fi
tmp=$(mktemp)
trap 'rm -f "$tmp"' EXIT
cat >"$tmp" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
<key>Label</key><string>$label</string>
<key>ProgramArguments</key><array>
<string>$helper</string><string>--boot</string><string>$1</string>
</array>
<key>RunAtLoad</key><true/>
</dict></plist>
PLIST
plutil -lint "$tmp"
install -o root -g wheel -m644 "$tmp" "$plist"
launchctl bootstrap system "$plist"
for i in {1..10}; do
    value=$(sysctl -n "$key")
    if ((value / 100 == $1)); then exec "$helper"; fi
    sleep 1
done
exit 1
