#!/bin/bash
# Start once after the Data volume is mounted. Leave the rescue entries alone.
set -eu
export PATH=/usr/bin:/bin:/usr/sbin:/sbin
[[ "$(sysctl -n hw.model)" == Mac16,8 ]] || exit 0
[[ " $(sysctl -n kern.bootargs) " == *" acer-panel=2 "* ]] || exit 0
audio() { sysctl -n debug.x1e_audio_status; }
pas() { sysctl -n debug.x1e_adsp_pas_status; }
wait_for() {
    local i state
    for i in {1..160}; do
        state=$("$1" 2>/dev/null) || state=unavailable
        [[ "$state" == *"$2"* ]] && return 0
        [[ "$state" != *"st=-"* ]] || break
        sleep .25
    done
    echo "$1 did not reach $2: $state" >&2
    return 1
}
# launchd can start before the display driver registers its audio sysctls.
[[ "$(audio 2>/dev/null || true)" != *" st=70 "* ]] || exit 0
wait_for audio "mode=1 st=1 "
if [[ "$(pas)" == "st=0 run=0 "* ]]; then
    sysctl -w debug.x1e_adsp_pas=1
fi
if [[ "$(pas)" == "st=1 run=0 err=0 class=NONE "* ]]; then
    sysctl -w debug.x1e_adsp_pas=2
fi
wait_for pas "st=12 run=0 err=0 class=OK "
# The full image opens its GLINK audio channel after firmware handoff.
sleep 2
sysctl -w debug.x1e_audio_ctrl=50
wait_for audio " st=70 "
audio
