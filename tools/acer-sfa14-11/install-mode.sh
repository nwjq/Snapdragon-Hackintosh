#!/bin/bash
# Run in the Acer user's session, or use sudo with --all-users.
set -eu
label=org.x1e.acer.restore-mode
library="$HOME/Library"
uid=$(id -u)
if [[ ${1:-} == --all-users ]]; then
    [[ $uid == 0 ]] || { echo '全机安装或移除需要 sudo' >&2; exit 1; }
    library=/Library
    uid=$(stat -f%u /dev/console)
    umask 022
    shift
elif [[ $uid == 0 ]]; then
    echo '单账户安装请用登录用户执行。全机安装请指定 --all-users' >&2
    exit 1
fi
domain="gui/$uid"
bin="$library/Application Support/AcerDisplay/restore-mode"
agent="$library/LaunchAgents/$label.plist"
unload() {
    # A per-user copy can have the same label. Only stop the requested copy.
    if [[ -f $agent ]] && launchctl print "$domain/$label" 2>/dev/null | grep -Fq "path = $agent"; then
        launchctl bootout "$domain" "$agent"
    fi
}
if [[ ${1:-} == remove ]]; then
    unload
    rm -f "$bin" "$agent"
    exit
fi
[[ $# == 0 ]] || { echo '用法：install-mode.sh [--all-users] [remove]' >&2; exit 2; }
sysctl -n debug.x1e_acer_confirm >/dev/null
src="$(dirname "$0")/restore-mode"
test -x "$src"
mkdir -p "$(dirname "$bin")" "$(dirname "$agent")"
unload
install -m 755 "$src" "$bin"
plutil -create xml1 "$agent"
plutil -insert Label -string "$label" "$agent"
plutil -insert LimitLoadToSessionType -string Aqua "$agent"
plutil -insert ProgramArguments -json '[]' "$agent"
plutil -insert ProgramArguments.0 -string "$bin" "$agent"
plutil -insert RunAtLoad -bool true "$agent"
if [[ $uid != 0 ]] && ! launchctl print "$domain/$label" >/dev/null 2>&1; then
    launchctl bootstrap "$domain" "$agent"
fi
