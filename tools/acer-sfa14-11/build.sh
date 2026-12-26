#!/bin/bash
# Rebuild the SFA14-11 payload from a prepared DEVELOPMENT kernel on macOS.
set -euo pipefail
umask 077
ROOT="$(cd "$(dirname "$0")/../.." && pwd -P)"
export ROOT
cd "$ROOT"
: "${DVM_DIR:?Set DVM_DIR to the prepared DroidVM tree}"
: "${X1E_QCOM_FW_DIR:?Set X1E_QCOM_FW_DIR to the Qualcomm firmware directory}"
: "${X1E_WIFI_FW_DIR:?Set X1E_WIFI_FW_DIR to the Wi-Fi firmware directory}"
export X1E_KC_PROFILE="${X1E_KC_PROFILE:-legacy}" X1E_MACOS_BUILD=custom KERNEL_CONFIG=DEVELOPMENT
export X1E_ADAPTIVE_PANEL="${X1E_ADAPTIVE_PANEL:-1}"
out=build/acer-sfa14-11
kernel=build/xnu-x1e
case "$X1E_KC_PROFILE" in
  legacy) ;;
  26C60) out="$out-26C60"; kernel="$kernel/26C60" ;;
  *) echo "Unsupported Acer kernel profile $X1E_KC_PROFILE" >&2; exit 1 ;;
esac
export IOSSDK="${IOSSDK:-$(xcrun --sdk iphoneos --show-sdk-path)}"
export MACOS_SDK="${MACOS_SDK:-$(xcrun --sdk macosx --show-sdk-path)}"
export KERNEL_SDKROOT="${KERNEL_SDKROOT:-$DVM_DIR/out/x12377/fakeroot}"

# DarwinBoot requires 64 free bytes in the 1024-byte command line for RTC data.
LC_ALL=C awk '/^args = ".*x1e-efi-clock=1/ && length($0) - 9 > 960 {
  print FILENAME ":" NR ": boot args leave insufficient space for EFI time" > "/dev/stderr"
  exit 1
}' config/acer-sfa14-11.toml

for path in "$kernel"/{kernel-x1e-kc.macho,segaddrs.json} build/efi/kc-x1e.macho.trustcache; do
  [[ -s "$path" ]] || { echo "Missing prerequisite $path" >&2; exit 1; }
done
efi="${ACER_DARWINBOOT:-build/efi/DarwinBoot.efi}"
for binary in "$efi" "$kernel/kernel-x1e-kc.macho"; do
  grep -aqF x1e-efi-secs "$binary" || { echo "Rebuild $binary with the RTC patches" >&2; exit 1; }
done
if [[ -n "${ACER_BT_FW_DIR:-}" ]]; then
  for fw in hmtbtfw20.tlv hmtnv20.b10f hmtnv20.bin; do
    [[ -s "$ACER_BT_FW_DIR/$fw" ]] || { echo "Missing Bluetooth firmware $fw" >&2; exit 1; }
  done
  export ACER_BT_FW_DIR
  bash tools/stage5-bt/build-bluetool-macos.sh
fi
mkdir -p "$out"
clang -arch arm64 -fobjc-arc -O2 -framework Cocoa -framework IOKit \
  tools/acer-sfa14-11/restore-mode.m -o "$out/restore-mode"
codesign -f -s - -i org.x1e.acer.restore-mode --entitlements tools/acer-sfa14-11/restore-mode.entitlements "$out/restore-mode"
clang -arch arm64 -fobjc-arc -O2 -framework Cocoa -framework IOKit \
  tools/acer-sfa14-11/check-hidpi.m -o "$out/check-hidpi"
cp tools/acer-sfa14-11/install-mode.sh tools/macos/x1e-powerlog.sh "$out/"
cp tools/acer-sfa14-11/AcerPwm.h tools/acer-sfa14-11/AcerPanel.h tools/acer-sfa14-11/AcerUvc.h tools/acer-sfa14-11/AcerUvcMode.h tools/acer-sfa14-11/AcerUvcSession.h tools/acer-sfa14-11/AcerUsbIr.h tools/acer-sfa14-11/AcerUsbIdle.h "$out/"
display=tools/stage1-kc/native-display
clang++ -std=c++17 -pthread "$display/test_idle_refresh.cpp" -o "$out/test-idle-refresh"
"$out/test-idle-refresh"
clang++ -std=c++17 "$display/test_variable_refresh.cpp" -o "$out/test-variable-refresh"
"$out/test-variable-refresh"
clang++ -std=c++17 "$display/test_gl_surface.cpp" -o "$out/test-gl-surface"
"$out/test-gl-surface"
clang++ -std=c++17 "$display/test_power_meter.cpp" -o "$out/test-power-meter"
"$out/test-power-meter"
clang++ -std=c++17 "$display/test_power_policy.cpp" -o "$out/test-power-policy"
"$out/test-power-policy"
clang++ -std=c++17 tools/stage1-kc/native-gpu/test_gpu_route2.cpp -o "$out/test-gpu-dcvs"
"$out/test-gpu-dcvs"
clang++ -std=c++17 tools/stage1-kc/native-gpu/test_gpu_slumber.cpp -o "$out/test-gpu-slumber"
"$out/test-gpu-slumber"
clang++ -std=c++17 tools/stage1-kc/native-gpu/test_gpu_preempt.cpp -o "$out/test-gpu-preempt"
"$out/test-gpu-preempt"
clang++ -std=c++17 tools/stage1-kc/native-gpu/test_scanout_ubwc.cpp -o "$out/test-scanout-ubwc"
"$out/test-scanout-ubwc"
clang++ -std=c++17 tools/stage1-kc/native-gpu/test_frame_hold.cpp -o "$out/test-frame-hold"
"$out/test-frame-hold"
clang++ -std=c++17 tools/stage1-kc/native-gpu/test_surface_sync.cpp -o "$out/test-surface-sync"
"$out/test-surface-sync"
cp "$display/X1EDpuTiming.h" tools/acer-sfa14-11/{AcerDp,AcerBattery,AcerEc,AcerBlank,AcerEdpSleep,AcerVideoSleep,AcerDspSleep,AcerAdspStandby,AcerSplash,AcerRetimer}.h "$out/"
clang++ -std=c++17 tools/acer-sfa14-11/test-edp-sleep.cpp -o "$out/test-edp-sleep"
"$out/test-edp-sleep"
clang++ -std=c++17 tools/acer-sfa14-11/test-retimer.cpp -o "$out/test-retimer"
"$out/test-retimer"
clang++ -std=c++17 -I"$display" tools/acer-sfa14-11/test-ec.cpp -o "$out/test-ec"
"$out/test-ec"
clang++ -std=c++17 tools/stage1-kc/native-video/test_dec_slots.cpp -o "$out/test-dec-slots"
"$out/test-dec-slots"
clang++ -std=c++17 tools/stage1-kc/native-nvme/test_nvme_prp.cpp -o "$out/test-nvme-prp"
"$out/test-nvme-prp"
clang++ -std=c++17 "$display/test_dpu_video.cpp" -o "$out/test-dpu-video"
"$out/test-dpu-video"
clang -c tools/stage1-kc/native-video/X1EVpu33Hfi.c -o "$out/test-hfi.o"
clang++ -std=c++17 tools/acer-sfa14-11/test-video-sleep.cpp "$out/test-hfi.o" -o "$out/test-video-sleep"
"$out/test-video-sleep"
clang++ -std=c++17 tools/acer-sfa14-11/test-dsp-sleep.cpp -o "$out/test-dsp-sleep"
"$out/test-dsp-sleep"
clang -std=c11 -c "$display/QcomGlink.c" -o "$out/test-glink.o"
clang++ -std=c++17 -I"$display" tools/acer-sfa14-11/test-adsp-standby.cpp "$out/test-glink.o" -o "$out/test-adsp-standby"
"$out/test-adsp-standby"
audio=tools/stage1-kc/native-audio
clang++ -std=c++17 "$audio/test_audio_standby.cpp" -o "$out/test-audio-standby"
"$out/test-audio-standby"
clang++ -std=c++17 "$audio/test_audio_periods.cpp" -o "$out/test-audio-periods"
"$out/test-audio-periods"
clang -std=c11 -I"$audio" "$audio/test_audioreach_host.c" "$audio/X1EAudioReach.c" "$audio/X1EGpr.c" -o "$out/test-audioreach"
"$out/test-audioreach" | tail -1
clang++ -std=c++17 tools/acer-sfa14-11/test-blank.cpp -o "$out/test-blank"
"$out/test-blank"
clang++ -std=c++17 tools/acer-sfa14-11/test-battery.cpp -o "$out/test-battery"
"$out/test-battery"
clang++ -std=c++17 -I"$display" tools/acer-sfa14-11/test-dp.cpp -o "$out/test-dp"
"$out/test-dp"
clang -O2 -arch arm64 "$display/x1e-dp0d.c" -o "$out/x1e-dp0d"
cp "$display/org.x1e.dp0.plist" tools/acer-sfa14-11/install-dp.sh "$out/"
cp tools/stage1-kc/native-display/X1EGopDisplay.cpp "$out/AcerDisplay.cpp"
cp tools/stage1-kc/native-usb/X1EUsbXhci.cpp "$out/AcerUsb.cpp"
cp tools/acer-sfa14-11/AcerNvme.h "$out/"
clang++ -std=c++17 tools/acer-sfa14-11/test-nvme.cpp -o "$out/test-nvme"
"$out/test-nvme"
cp tools/stage1-kc/native-nvme/X1ENVMeBlock.cpp "$out/NVMeAcer.cpp"
cp tools/stage1-kc/build-kc-x1e.sh "$out/build.sh"
git apply --directory="$out" tools/acer-sfa14-11/board.patch
python3 tools/acer-sfa14-11/test-display.py "$out/AcerDisplay.cpp"
clang -std=c11 tools/acer-sfa14-11/test-ptp.c tools/stage1-kc/native-input/hid-ptp.c -o "$out/test-ptp"
"$out/test-ptp"
hid=tools/stage1-kc/native-input
clang -std=c11 -I"$hid" tools/acer-sfa14-11/test-hid-init.c "$hid/i2c-hid.c" "$hid/hid-rdesc.c" -o "$out/test-hid-init"
"$out/test-hid-init"
clang -std=c11 -I"$hid" tools/acer-sfa14-11/test-keyboard.c "$hid/hid-keyboard.c" -o "$out/test-keyboard"
"$out/test-keyboard"
# Run host regressions even when kernel-side synthetic input is disabled.
clang++ -std=c++17 -pthread "$hid/test_hid_lock_order.cpp" -o "$out/test-hid-lock-order"
"$out/test-hid-lock-order"
clang -std=c11 -c "$hid/hid-ptp.c" -o "$out/test-hid-ptp.o"
clang -std=c11 -c "$hid/hid-mt2.c" -o "$out/test-hid-mt2.o"
clang++ -std=c++17 "$hid/test_trackpad.cpp" "$out/test-hid-ptp.o" "$out/test-hid-mt2.o" -o "$out/test-trackpad"
"$out/test-trackpad"
clang++ -std=c++17 tools/acer-sfa14-11/test-usb-ir.cpp -o "$out/test-usb-ir"
"$out/test-usb-ir"
clang++ -std=c++17 tools/acer-sfa14-11/test-usb-idle.cpp -o "$out/test-usb-idle"
"$out/test-usb-idle"
clang++ -std=c++17 tools/acer-sfa14-11/test-pwm.cpp -o "$out/test-pwm"
"$out/test-pwm"
clang++ -std=c++17 tools/acer-sfa14-11/test-panel.cpp -o "$out/test-panel"
"$out/test-panel"
clang++ -std=c++17 -I"$out" tools/acer-sfa14-11/test-timing.cpp -o "$out/test-timing"
"$out/test-timing"

if [[ ! -s build/ath12k/obj/objects.json ]]; then
  (cd build/ath12k/src && python3 tools/fetch-sources.py --check && bash tools/prepare.sh)
fi
CLANG=clang NM=nm python3 -I tools/stage5-wifi/build-ath12k-objs.py --incremental
cp build/efi/kc-x1e.macho.trustcache "$out/"
python3 -I tools/acer-sfa14-11/trust.py "$out/kc-x1e.macho.trustcache" "$out/restore-mode"
bash "$out/build.sh"
bash tools/stage5-wifi/build-supplicant-macos.sh
bundle="$ROOT/build/stage5-wifi/bundle"
codesign --verify --strict "$bundle/x1e-wpa_supplicant"
python3 -I tools/stage5-wifi/make-wifi-addon.py --fw-dir "$X1E_WIFI_FW_DIR" \
  --bt-fw-dir "${ACER_BT_FW_DIR:-/nonexistent}" --join /nonexistent --bundle "$bundle" "$out/kc-x1e.macho.gpuaddon"
if [[ "$X1E_KC_PROFILE" == 26C60 ]]; then
  python3 -B tools/stage1-kc/verify_26c60.py --model Mac16,8 \
    --apple-kc build/26C60/kc-26C60-vma2.bin "$out/kc-x1e.macho"
fi
python3 - "$out/kc-x1e.macho" "${ACER_CDSP:-0}" <<'PY'
import os
import runpy
import sys
from pathlib import Path

v = runpy.run_path('tools/stage1-kc/verify_stage1_kc.py')
kc = sys.argv[1]
raw = Path(kc).read_bytes()
v['verify_kc'](raw)
v['verify_trustcache'](Path(kc + '.trustcache').read_bytes())
assert (b'com.x1e.driver.Bluetooth' in raw) == bool(os.environ.get('ACER_BT_FW_DIR'))
assert (b'com.x1e.driver.CdspNpu' in raw) == (sys.argv[2] == '1')
assert b'com.x1e.driver.Wifi' in raw and b'[acer-session]' in raw
adt = Path(kc + '.adt').read_bytes()
root, end = v['parse_adt_node'](adt)
assert end == len(adt) and root['props']['model'].rstrip(b'\0') == b'Mac16,8'
assert root['props']['target-sub-type'].rstrip(b'\0') == b'J614sAP'
nodes = root['children']
ane = nodes['arm-io']['children'].get('ane')
assert (ane is not None) == (sys.argv[2] == '1')
if ane:
    assert ane['props']['compatible'].rstrip(b'\0') == b'ane,t8132'
    assert int.from_bytes(ane['props']['ane-type'], 'little') == 0xd0
assert nodes['chosen']['children']['memory-map']['props']['GpuAddon'] == bytes(16)
assert not {'partially-occluded-display', 'front-cam-offset-from-center', 'oled-display',
            'has-round-cornered-mac-display', 'supports-burnin-mitigation'} & nodes['product']['props'].keys()
assert nodes['product']['props']['artwork-display-gamut'].rstrip(b'\0') == b'sRGB'
PY
mkdir -p "$out/Payloads" "$out/Drivers"
cp "$efi" "$out/Drivers/DarwinBoot-rtc.efi"
payload=acer-m4
if [[ -n "${ACER_BT_FW_DIR:-}" ]]; then payload=acer-bt; fi
if [[ ${ACER_CDSP:-0} == 1 ]]; then payload=acer-dsp; fi
for ext in '' .adt .trustcache .gpuaddon; do
  cp "$out/kc-x1e.macho$ext" "$out/Payloads/$payload.macho$ext"
done
echo "Verified $out/Payloads/$payload.macho and sidecars"
