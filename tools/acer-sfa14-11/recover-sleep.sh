#!/bin/bash
# SFA14-11: clear a stuck login-time library request without disabling the agent.
set -euo pipefail
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
uid=$(id -u)
domain="gui/$uid"
label=org.x1e.acer.recover-sleep
script="$HOME/Library/Application Support/AcerSleep/recover-sleep.sh"
agent="$HOME/Library/LaunchAgents/$label.plist"
service="$domain/com.apple.AMPLibraryAgent"
plist=/System/Library/LaunchAgents/com.apple.AMPLibraryAgent.plist

if [[ ${1:-} == remove ]]; then
    launchctl bootout "$domain/$label" 2>/dev/null || true
    rm -f "$agent" "$script"
    exit 0
fi
[[ $uid != 0 && $(stat -f %u /dev/console) == "$uid" ]] || exit 1
sysctl -n kern.bootargs | grep -Eq '(^| )acer-panel=[12]( |$)' || exit 1
case ${1:-} in
    install)
        mkdir -p "$(dirname "$script")" "$(dirname "$agent")"
        launchctl bootout "$domain/$label" 2>/dev/null || true
        install -m 755 "$0" "$script"
        plutil -create xml1 "$agent"
        plutil -insert Label -string "$label" "$agent"
        plutil -insert ProgramArguments -json '[]' "$agent"
        plutil -insert ProgramArguments.0 -string "$script" "$agent"
        plutil -insert ProgramArguments.1 -string login "$agent"
        plutil -insert RunAtLoad -bool true "$agent"
        launchctl bootstrap "$domain" "$agent"
        exit 0 ;;
    login|'') ;;
    *) echo "Usage: bash $0 [install|remove]" >&2; exit 2 ;;
esac

library_pid() {
    launchctl print "$service" | awk '$1 == "pid" {print $3}'
}
idle() {
    [[ $(stat -f %u /dev/console) == "$uid" && $(library_pid) == "$pid" ]] &&
        ! pgrep -u "$uid" -x 'Music|TV|Podcasts|Books' >/dev/null
}
# Match two complete thread waits in the same sample. No stack files are kept.
stalled() {
    sample "$pid" 1 20 -file /dev/stdout 2>/dev/null | awk '
        /Total number in stack/ {done=1}
        done {next}
        $2 ~ /^Thread_/ {count=$1; main=($0 ~ /com.apple.main-thread/); core=0}
        main && /__psynch_rw_wrlock/ && $2 == count {locked=1}
        !main && /\(in CoreFP\)/ {core=1}
        core && /mach_msg2_trap/ && $2 == count {waiting=1}
        END {exit !(locked && waiting)}'
}
pid=$(library_pid || true)
# The library can already be waiting before login items run. Check it now,
# allowing up to 30 seconds for launchd to start a late instance.
if [[ ${1:-} == login ]]; then
    for attempt in {1..15}; do
        [[ -z $pid ]] || break
        sleep 2
        pid=$(library_pid || true)
    done
fi
[[ -n $pid && -f $plist ]] || exit 0
idle && stalled || exit 0
sleep 3
idle && stalled && idle || exit 0

# Drop the queued request as well as the blocked process. Restore Apple's
# original on-demand job immediately, even if this script is interrupted.
restore() {
    # bootout can return while print still sees the departing job. Only a
    # successful bootstrap confirms that we installed its replacement.
    local attempt
    for attempt in {1..20}; do
        launchctl bootstrap "$domain" "$plist" 2>/dev/null && return 0
        sleep 0.25
    done
    # A concurrent client may have re-registered the service.
    launchctl print "$service" >/dev/null 2>&1 || launchctl bootstrap "$domain" "$plist"
}
trap restore EXIT
launchctl bootout "$service"
restore
trap - EXIT
echo 'AMPLibraryAgent restored on demand'
