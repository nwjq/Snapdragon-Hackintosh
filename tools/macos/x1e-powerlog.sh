#!/bin/bash
# X1E bare-metal macOS PowerLog switch and bounded CPU guard.
# Run this on the macOS target, not on the Linux development host.
set -euo pipefail

MODE=${1:-status}
LABELS="com.apple.PerfPowerServices com.apple.PerfPowerServicesExtended"
DB=/var/db/powerlog/Library/BatteryLife/CurrentPowerlog.PLSQL
PLIST=/Library/Preferences/com.apple.powerlogd.plist

need_root() {
  if [ "$(id -u)" -ne 0 ]; then
    echo "run with sudo" >&2
    exit 1
  fi
}

powerlog_pid() {
  pgrep -x PerfPowerServices 2>/dev/null | head -n 1 ||
    pgrep -x powerlogd 2>/dev/null | head -n 1 || true
}

cpu_seconds() {
  ps -o time= -p "$1" | awk '
    {
      gsub(/^[[:space:]]+|[[:space:]]+$/, "")
      days=0
      if (index($0, "-")) { split($0, d, "-"); days=d[1]; value=d[2] } else value=$0
      n=split(value, t, ":")
      if (n == 3) print days*86400 + t[1]*3600 + t[2]*60 + t[3]
      else if (n == 2) print days*86400 + t[1]*60 + t[2]
      else print days*86400 + t[1]
    }'
}

case "$MODE" in
  enable|enable-now)
    need_root
    defaults write "$PLIST" SMCMonitorCadence -int 0
    for label in $LABELS; do
      launchctl enable "system/$label"
      if [ "$MODE" = enable-now ] && ! launchctl print "system/$label" >/dev/null 2>&1; then
        launchctl bootstrap system "/System/Library/LaunchDaemons/$label.plist" ||
          launchctl print "system/$label" >/dev/null
      fi
    done
    if [ "$MODE" = enable-now ]; then
      echo "PowerLog registered for this session and future boots (SMCMonitorCadence=0)."
    else
      echo "PowerLog enabled in launchd (SMCMonitorCadence=0); reboot once so it starts in the normal boot order."
    fi
    ;;
  disable)
    need_root
    defaults delete "$PLIST" SMCMonitorCadence 2>/dev/null || true
    for label in $LABELS; do
      launchctl disable "system/$label"
    done
    echo "PowerLog disabled in launchd (SMCMonitorCadence removed); reboot once to complete the rollback."
    ;;
  status)
    launchctl print-disabled system | grep -E 'PerfPowerServices' || true
    printf 'SMCMonitorCadence=%s\n' "$(defaults read "$PLIST" SMCMonitorCadence 2>/dev/null || echo unset)"
    pid=$(powerlog_pid)
    echo "pid=${pid:-none}"
    if [ -e "$DB" ]; then
      stat -f 'database=%N bytes=%z modified=%Sm' "$DB"
    else
      echo "database=missing"
    fi
    ;;
  guard)
    duration=${2:-600}
    interval=${3:-60}
    case "$duration:$interval" in
      *[!0-9:]*|:*|*:0) echo "duration and interval must be positive integers" >&2; exit 1 ;;
    esac
    pid=$(powerlog_pid)
    if [ -z "$pid" ]; then
      echo "PowerLog process is not running" >&2
      exit 1
    fi
    start_cpu=$(cpu_seconds "$pid")
    start_wall=$(date +%s)
    deadline=$((start_wall + duration))
    while [ "$(date +%s)" -lt "$deadline" ]; do
      sleep "$interval"
      kill -0 "$pid" 2>/dev/null || { echo "PowerLog process exited" >&2; exit 1; }
      now=$(date +%s)
      used=$(cpu_seconds "$pid")
      awk -v start="$start_cpu" -v used="$used" -v wall="$((now - start_wall))" \
        'BEGIN { cpu = used - start; printf "elapsed=%ds cpu=%.2fs average_cpu=%.2f%%\n", wall, cpu, wall ? cpu*100/wall : 0 }'
    done
    end_cpu=$(cpu_seconds "$pid")
    end_wall=$(date +%s)
    average=$(awk -v start="$start_cpu" -v end="$end_cpu" -v wall="$((end_wall - start_wall))" \
      'BEGIN { cpu = end - start; printf "%.3f", wall ? cpu*100/wall : 100 }')
    dasd_count=$(log show --last 5m --style compact --predicate 'process == "dasd"' 2>/dev/null |
      grep -c 'SUBMITTING' || true)
    if [ -e "$DB" ]; then db_size=$(stat -f '%z' "$DB"); else db_size=0; fi
    echo "result average_cpu=${average}% dasd_submitting_5m=$dasd_count database_bytes=$db_size"
    awk -v value="$average" 'BEGIN { exit(value < 2.0 ? 0 : 2) }'
    ;;
  *)
    echo "usage: $0 {status|enable|enable-now|disable|guard [seconds [interval]]}" >&2
    exit 2
    ;;
esac
