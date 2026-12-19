#!/bin/bash
# Run as the logged-in user on the Acer. Only this user's session is affected.
set -eu
label=org.x1e.acer.restore-mode
domain="gui/$(id -u)"
bin="$HOME/Library/Application Support/AcerDisplay/restore-mode"
agent="$HOME/Library/LaunchAgents/$label.plist"
if [[ ${1:-} == remove ]]; then
    launchctl bootout "$domain/$label" 2>/dev/null || true
    rm -f "$bin" "$agent"
    exit
fi
src="$(dirname "$0")/restore-mode"
test -x "$src"
mkdir -p "$(dirname "$bin")" "$(dirname "$agent")"
launchctl bootout "$domain/$label" 2>/dev/null || true
install -m 755 "$src" "$bin"
plutil -create xml1 "$agent"
plutil -insert Label -string "$label" "$agent"
plutil -insert ProgramArguments -json '[]' "$agent"
plutil -insert ProgramArguments.0 -string "$bin" "$agent"
plutil -insert RunAtLoad -bool true "$agent"
launchctl bootstrap "$domain" "$agent"
